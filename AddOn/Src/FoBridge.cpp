// Міст Archicad 25 ⇄ ядро: вилучення граней із 3D-тіл і створення Morph-панелей.
#include "FoBridge.hpp"

#include "API_Guid.hpp"
#include "FileSystem.hpp"
#include "Location.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <set>
#include <sstream>

namespace FoAC {

// ---------------------------------------------------------------- утиліти

std::string ToUtf8 (const GS::UniString& s)
{
	return std::string (s.ToCStr (CC_UTF8).Get ());
}

GS::UniString FromUtf8 (const std::string& s)
{
	return GS::UniString (s.c_str (), CC_UTF8);
}

std::string GuidStr (const API_Guid& g)
{
	return ToUtf8 (APIGuidToString (g));
}

std::string DocumentsFolder ()
{
	API_SpecFolderID specId = API_UserDocumentsFolderID;
	IO::Location loc;
	if (ACAPI_Environment (APIEnv_GetSpecFolderID, &specId, &loc) != NoError)
		return std::string ();
	loc.AppendToLocal (IO::Name ("FacadeOptimizer"));
	IO::fileSystem.CreateFolderTree (loc);
	GS::UniString path;
	loc.ToPath (&path);
	return ToUtf8 (path);
}

namespace {

struct V3 { double x, y, z; };
V3 Sub (const V3& a, const V3& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
double Dot (const V3& a, const V3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 Cross (const V3& a, const V3& b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
V3 Norm (const V3& a) { const double l = std::sqrt (Dot (a, a)); return l > 1e-12 ? V3 { a.x / l, a.y / l, a.z / l } : V3 { 0, 0, 0 }; }

V3 Xform (const API_Tranmat& tm, double x, double y, double z)
{
	return { tm.tmx[0] * x + tm.tmx[1] * y + tm.tmx[2] * z + tm.tmx[3],
			 tm.tmx[4] * x + tm.tmx[5] * y + tm.tmx[6] * z + tm.tmx[7],
			 tm.tmx[8] * x + tm.tmx[9] * y + tm.tmx[10] * z + tm.tmx[11] };
}
V3 XformVec (const API_Tranmat& tm, double x, double y, double z)
{
	return { tm.tmx[0] * x + tm.tmx[1] * y + tm.tmx[2] * z,
			 tm.tmx[4] * x + tm.tmx[5] * y + tm.tmx[6] * z,
			 tm.tmx[8] * x + tm.tmx[9] * y + tm.tmx[10] * z };
}

// Полігон 3D-тіла: контури (перший — зовнішній, далі отвори) у світових мм і нормаль.
struct Pgon3D { V3 n; std::vector<std::vector<V3>> rings; };

GSErrCode ReadBodyPolygons (Int32 ibody, const V3& locOrigoMM, std::vector<Pgon3D>& out)
{
	API_Component3D c = {};
	c.header.typeID = API_BodyID;
	c.header.index = ibody;
	GSErrCode err = ACAPI_3D_GetComponent (&c);
	if (err != NoError)
		return err;
	const API_Tranmat tm = c.body.tranmat;
	const Int32 nPgon = c.body.nPgon;
	for (Int32 j = 1; j <= nPgon; ++j) {
		c.header.typeID = API_PgonID;
		c.header.index = j;
		if (ACAPI_3D_GetComponent (&c) != NoError)
			continue;
		const Int32 ivect = c.pgon.ivect, fpedg = c.pgon.fpedg, lpedg = c.pgon.lpedg;
		Pgon3D pg;
		c.header.typeID = API_VectID;
		c.header.index = std::abs (ivect);
		if (ACAPI_3D_GetComponent (&c) != NoError)
			continue;
		double sx = c.vect.x, sy = c.vect.y, sz = c.vect.z;
		if (ivect < 0) { sx = -sx; sy = -sy; sz = -sz; }
		pg.n = Norm (XformVec (tm, sx, sy, sz));
		pg.rings.emplace_back ();
		for (Int32 k = fpedg; k <= lpedg; ++k) {
			c.header.typeID = API_PedgID;
			c.header.index = k;
			if (ACAPI_3D_GetComponent (&c) != NoError)
				continue;
			const Int32 pedg = c.pedg.pedg;
			if (pedg == 0) {                        // роздільник контурів: далі отвір
				pg.rings.emplace_back ();
				continue;
			}
			c.header.typeID = API_EdgeID;
			c.header.index = std::abs (pedg);
			if (ACAPI_3D_GetComponent (&c) != NoError)
				continue;
			const Int32 iv = pedg > 0 ? c.edge.vert1 : c.edge.vert2;
			c.header.typeID = API_VertID;
			c.header.index = iv;
			if (ACAPI_3D_GetComponent (&c) != NoError)
				continue;
			V3 w = Xform (tm, c.vert.x, c.vert.y, c.vert.z);
			pg.rings.back ().push_back ({ (w.x + locOrigoMM.x / 1000.0) * 1000.0, (w.y + locOrigoMM.y / 1000.0) * 1000.0,
										  (w.z + locOrigoMM.z / 1000.0) * 1000.0 });
		}
		pg.rings.erase (std::remove_if (pg.rings.begin (), pg.rings.end (), [] (const std::vector<V3>& r) { return r.size () < 3; }), pg.rings.end ());
		if (!pg.rings.empty ())
			out.push_back (std::move (pg));
	}
	return NoError;
}

const char* TypeName (API_ElemTypeID t)
{
	switch (t) {
		case API_WallID: return "Стіна";
		case API_ColumnID: return "Колона";
		case API_SlabID: return "Перекриття";
		case API_BeamID: return "Балка";
		default: return "Елемент";
	}
}

bool StoryLevels (std::map<short, double>& levelsMM, std::map<short, std::string>& names)
{
	API_StoryInfo si;
	BNZeroMemory (&si, sizeof (si));
	if (ACAPI_Environment (APIEnv_GetStorySettingsID, &si, nullptr) != NoError || si.data == nullptr)
		return false;
	for (short i = si.firstStory; i <= si.lastStory; ++i) {
		const API_StoryType& st = (*si.data)[i - si.firstStory];
		levelsMM[st.index] = st.level * 1000.0;
		names[st.index] = ToUtf8 (GS::UniString (st.uName));
	}
	BMKillHandle ((GSHandle*) &si.data);
	return true;
}

} // namespace

// ---------------------------------------------------------------- вилучення граней

GSErrCode ExtractSelectedFaces (const ExtractOptions& opt, std::vector<FaceCandidate>& out, std::vector<std::string>& warnings)
{
	out.clear ();
	API_SelectionInfo selInfo;
	BNZeroMemory (&selInfo, sizeof (selInfo));
	GS::Array<API_Neig> neigs;
	GSErrCode err = ACAPI_Selection_Get (&selInfo, &neigs, false);
	BMKillHandle ((GSHandle*) &selInfo.marquee.coords);
	if (err != NoError && err != APIERR_NOSEL)
		return err;
	if (neigs.IsEmpty ()) {
		warnings.push_back ("Нічого не виділено. Виділіть стіни (колони, перекриття) фасаду й запустіть знову.");
		return NoError;
	}

	API_Coord3D locOrigo = {};
	ACAPI_Database (APIDb_GetLocOrigoID, &locOrigo);
	const V3 lo { locOrigo.x * 1000.0, locOrigo.y * 1000.0, locOrigo.z * 1000.0 };

	std::map<short, double> levels;
	std::map<short, std::string> storyNames;
	StoryLevels (levels, storyNames);

	struct Item { API_Guid guid; short floorInd; API_ElemTypeID type; Pgon3D pg; };
	std::vector<Item> items;
	std::set<std::string> seen;
	double cx = 0, cy = 0; int cn = 0;

	for (const API_Neig& ng : neigs) {
		const std::string gs = GuidStr (ng.guid);
		if (!seen.insert (gs).second)
			continue;
		API_Element el;
		BNZeroMemory (&el, sizeof (el));
		el.header.guid = ng.guid;
		if (ACAPI_Element_Get (&el) != NoError)
			continue;
		const API_ElemTypeID t = el.header.typeID;
		if (t != API_WallID && t != API_ColumnID && t != API_SlabID && t != API_BeamID) {
			continue;
		}
		API_ElemInfo3D info;
		BNZeroMemory (&info, sizeof (info));
		if (ACAPI_Element_Get3DInfo (el.header, &info) != NoError) {
			warnings.push_back ("Елемент " + gs + ": немає 3D-даних — пропущено");
			continue;
		}
		std::vector<Pgon3D> pgs;
		for (Int32 b = info.fbody; b <= info.lbody && b > 0; ++b)
			ReadBodyPolygons (b, lo, pgs);
		for (Pgon3D& p : pgs) {
			for (const V3& q : p.rings.front ()) { cx += q.x; cy += q.y; ++cn; }
			items.push_back ({ ng.guid, el.header.floorInd, t, std::move (p) });
		}
	}
	if (items.empty ()) {
		warnings.push_back ("Серед виділеного немає стін, колон, перекриттів чи балок із 3D-геометрією.");
		return NoError;
	}
	if (cn) { cx /= cn; cy /= cn; }

	// кластеризація копланарних вертикальних полігонів (допуск площини 2 мм, нормалі 0,01)
	struct Cluster { V3 n; double d; std::vector<size_t> idx; };
	std::vector<Cluster> clusters;
	for (size_t i = 0; i < items.size (); ++i) {
		const Pgon3D& p = items[i].pg;
		if (std::fabs (p.n.z) > 0.02)
			continue;                                // MVP: лише вертикальні площини
		const double d = Dot (p.n, p.rings.front ().front ());
		bool placed = false;
		for (Cluster& c : clusters) {
			if (std::fabs (c.n.x - p.n.x) < 0.01 && std::fabs (c.n.y - p.n.y) < 0.01 && std::fabs (c.d - d) < 2.0) {
				c.idx.push_back (i); placed = true; break;
			}
		}
		if (!placed)
			clusters.push_back ({ p.n, d, { i } });
	}

	int faceNo = 0;
	for (const Cluster& c : clusters) {
		const V3 N = Norm ({ c.n.x, c.n.y, 0 });
		const V3 Vv { 0, 0, 1 };
		const V3 U = Norm (Cross (Vv, N));
		const V3 o = items[c.idx.front ()].pg.rings.front ().front ();
		std::vector<fo::PolygonWithHoles> polys;
		for (size_t i : c.idx) {
			fo::PolygonWithHoles ph;
			for (size_t r = 0; r < items[i].pg.rings.size (); ++r) {
				fo::Ring ring;
				for (const V3& q : items[i].pg.rings[r])
					ring.push_back ({ Dot (Sub (q, o), U), Dot (Sub (q, o), Vv) });
				if (r == 0) ph.outer = ring; else ph.holes.push_back (ring);
			}
			polys.push_back (ph);
		}
		std::vector<fo::PolygonWithHoles> merged = fo::UnionRegions (polys);
		for (fo::PolygonWithHoles& region : merged) {
			const double area = fo::PolyArea (region);
			if (area * 1e-6 < opt.minAreaM2)
				continue;
			double minU, minV, maxU, maxV;
			fo::Bounds (region, minU, minV, maxU, maxV);
			for (fo::Vec2& q : region.outer) { q.x -= minU; q.y -= minV; }
			for (fo::Ring& h : region.holes) for (fo::Vec2& q : h) { q.x -= minU; q.y -= minV; }

			FaceCandidate fc;
			char id[16];
			std::snprintf (id, sizeof (id), "F%03d", ++faceNo);
			fc.face.id = id;
			fc.face.origin = { o.x + U.x * minU, o.y + U.y * minU, o.z + minV };
			fc.face.U = { U.x, U.y, U.z };
			fc.face.V = { 0, 0, 1 };
			fc.face.N = { N.x, N.y, 0 };
			fc.face.regions = { region };
			fc.areaM2 = area * 1e-6;
			fc.holes = (int) region.holes.size ();
			const double mx = fc.face.origin.x + U.x * (maxU - minU) / 2, my = fc.face.origin.y + U.y * (maxU - minU) / 2;
			fc.outwardHint = (mx - cx) * N.x + (my - cy) * N.y > 0;

			std::map<std::string, int> typeCount;
			std::set<std::string> guids;
			short lowestFloor = 32767;
			for (size_t i : c.idx) {
				const std::string g = GuidStr (items[i].guid);
				if (guids.insert (g).second) {
					fc.elemGuids.push_back (items[i].guid);
					typeCount[TypeName (items[i].type)]++;
					lowestFloor = std::min (lowestFloor, items[i].floorInd);
				}
			}
			fc.face.sourceGuids.assign (guids.begin (), guids.end ());
			fc.floorInd = lowestFloor == 32767 ? 0 : lowestFloor;
			fc.storyLevelMM = levels.count (fc.floorInd) ? levels[fc.floorInd] : 0;
			std::ostringstream sum;
			for (const auto& [name, n] : typeCount) sum << (sum.tellp () > 0 ? ", " : "") << name << " ×" << n;
			fc.elemSummary = sum.str ();
			std::string st;
			for (size_t i : c.idx) {
				const std::string sn = storyNames.count (items[i].floorInd) ? storyNames[items[i].floorInd] : std::to_string (items[i].floorInd);
				if (st.find (sn) == std::string::npos) st += (st.empty () ? "" : ",") + sn;
			}
			fc.face.storey = st;
			if (opt.lockStoreySeams) {
				for (const auto& [ind, lvl] : levels) {
					const double v = lvl - fc.face.origin.z;
					if (v > 1 && v < (maxV - minV) - 1)
						fc.face.lockedSeamsV.push_back (v);
				}
			}
			std::ostringstream h;
			h << std::hash<std::string> {} (fc.face.id + std::to_string (std::llround (area)) + std::to_string (std::llround (fc.face.origin.x)) + std::to_string (std::llround (fc.face.origin.y)));
			fc.face.geomHash = h.str ();
			out.push_back (std::move (fc));
		}
	}
	std::sort (out.begin (), out.end (), [] (const FaceCandidate& a, const FaceCandidate& b) { return a.areaM2 > b.areaM2; });
	for (size_t i = 0; i < out.size (); ++i) {
		char id[16];
		std::snprintf (id, sizeof (id), "F%03d", (int) i + 1);
		out[i].face.id = id;
	}
	if (out.empty ())
		warnings.push_back ("Не знайдено вертикальних граней більших за " + fo::Fmt (opt.minAreaM2, 1) + " м². Похилі та криволінійні поверхні в MVP не підтримуються.");
	return NoError;
}

// ---------------------------------------------------------------- шар і властивості

namespace {

API_AttributeIndex EnsureLayer (const std::string& name)
{
	GS::UniString uname = FromUtf8 (name);
	API_Attribute attr;
	BNZeroMemory (&attr, sizeof (attr));
	attr.header.typeID = API_LayerID;
	attr.header.uniStringNamePtr = &uname;
	if (ACAPI_Attribute_Search (&attr.header) == NoError)
		return attr.header.index;
	BNZeroMemory (&attr, sizeof (attr));
	attr.header.typeID = API_LayerID;
	attr.header.uniStringNamePtr = &uname;
	GSErrCode err = ACAPI_Attribute_Create (&attr, nullptr);
	if (err == NoError || err == APIERR_ATTREXIST)
		return attr.header.index;
	return 1;   // шар Archicad за замовчуванням
}

const char* kPropNames[] = { "Panel_ID", "Source_GUID", "Face_ID", "Zone_ID", "Revision", "Supplier", "SKU", "Color", "Finish",
							 "Thickness_mm", "Net_W_mm", "Net_H_mm", "Net_area_m2", "Shape", "Rotation", "Sheet_ID",
							 "Offcut_parent_ID", "Cut_count", "Batch", "Cut_status", "Install_location" };

bool EnsureProperties (const API_Guid& sampleElem, std::map<std::string, API_PropertyDefinition>& defs)
{
	GS::Array<GS::Pair<API_Guid, API_Guid>> cls;
	if (ACAPI_Element_GetClassificationItems (sampleElem, cls) != NoError || cls.IsEmpty ())
		return false;                                   // елемент не класифіковано — властивості недоступні
	API_PropertyGroup group;
	group.guid = APINULLGuid;
	group.name = "Facade Optimizer";
	group.description = "Дані розкладки та розкрою панелей вентфасаду";
	GS::Array<API_PropertyGroup> groups;
	ACAPI_Property_GetPropertyGroups (groups);
	bool found = false;
	for (const API_PropertyGroup& g : groups)
		if (g.name == group.name) { group = g; found = true; break; }
	if (!found && ACAPI_Property_CreatePropertyGroup (group) != NoError)
		return false;
	GS::Array<API_PropertyDefinition> existing;
	ACAPI_Property_GetPropertyDefinitions (group.guid, existing);
	for (const char* pn : kPropNames) {
		API_PropertyDefinition def;
		bool have = false;
		for (const API_PropertyDefinition& d : existing)
			if (d.name == GS::UniString (pn)) { def = d; have = true; break; }
		if (!have) {
			def.guid = APINULLGuid;
			def.groupGuid = group.guid;
			def.name = pn;
			def.description = "Facade Optimizer";
			def.collectionType = API_PropertySingleCollectionType;
			def.valueType = API_PropertyStringValueType;
			def.measureType = API_PropertyDefaultMeasureType;
			def.canValueBeEditable = true;
			def.defaultValue.basicValue.singleVariant.variant.type = API_PropertyStringValueType;
			for (const auto& p : cls) def.availability.Push (p.second);
			if (ACAPI_Property_CreatePropertyDefinition (def) != NoError)
				continue;
		} else {
			bool changed = false;
			for (const auto& p : cls)
				if (!def.availability.Contains (p.second)) { def.availability.Push (p.second); changed = true; }
			if (changed) ACAPI_Property_ChangePropertyDefinition (def);
		}
		defs[pn] = def;
	}
	return !defs.empty ();
}

void SetProp (const API_Guid& elem, std::map<std::string, API_PropertyDefinition>& defs, const char* name, const std::string& value)
{
	auto it = defs.find (name);
	if (it == defs.end ())
		return;
	API_Property p;
	p.definition = it->second;
	p.isDefault = false;
	p.status = API_Property_HasValue;
	p.value.singleVariant.variant.type = API_PropertyStringValueType;
	p.value.singleVariant.variant.uniStringValue = FromUtf8 (value);
	ACAPI_Element_SetProperty (elem, p);
}

// Тіло Morph: призма з полігона (з отворами) між площинами off0 і off1 уздовж нормалі грані.
GSErrCode BuildPrismBody (const fo::Face& f, const fo::PolygonWithHoles& poly, double off0, double off1,
						  double storyLevelMM, API_Coord3D& base, API_ElementMemo& memo)
{
	std::vector<fo::Ring> rings { poly.outer };
	for (const fo::Ring& h : poly.holes) rings.push_back (h);
	// базова точка: перша вершина задньої площини (у метрах, відносно поверху)
	fo::Vec3 b0 = fo::ToXYZ (f, poly.outer[0].x, poly.outer[0].y, off0);
	base = { b0.x / 1000.0, b0.y / 1000.0, (b0.z - storyLevelMM) / 1000.0 };

	void* body = nullptr;
	ACAPI_Body_Create (nullptr, nullptr, &body);
	if (body == nullptr)
		return APIERR_MEMFULL;

	std::vector<std::vector<UInt32>> vBack (rings.size ()), vFront (rings.size ());
	for (size_t r = 0; r < rings.size (); ++r) {
		for (const fo::Vec2& q : rings[r]) {
			fo::Vec3 a = fo::ToXYZ (f, q.x, q.y, off0), c = fo::ToXYZ (f, q.x, q.y, off1);
			API_Coord3D pa = { a.x / 1000.0 - base.x, a.y / 1000.0 - base.y, (a.z - storyLevelMM) / 1000.0 - base.z };
			API_Coord3D pc = { c.x / 1000.0 - base.x, c.y / 1000.0 - base.y, (c.z - storyLevelMM) / 1000.0 - base.z };
			UInt32 ia, ic;
			ACAPI_Body_AddVertex (body, pa, ia);
			ACAPI_Body_AddVertex (body, pc, ic);
			vBack[r].push_back (ia);
			vFront[r].push_back (ic);
		}
	}
	std::map<std::pair<UInt32, UInt32>, Int32> edges;
	auto edge = [&] (UInt32 a, UInt32 b) -> Int32 {           // знакова ребро a→b
		auto it = edges.find ({ a, b });
		if (it != edges.end ()) return it->second;
		it = edges.find ({ b, a });
		if (it != edges.end ()) return -it->second;
		Int32 idx;
		ACAPI_Body_AddEdge (body, a, b, idx);
		edges[{ a, b }] = idx;
		return idx;
	};
	API_OverriddenAttribute mat;
	mat.overridden = false;
	mat.attributeIndex = 0;
	UInt32 pidx;
	// лицьова (front) площина: контури в порядку, як у полігоні (зовнішній CCW у u,v → нормаль +N)
	GS::Array<Int32> front, back;
	for (size_t r = 0; r < rings.size (); ++r) {
		if (r > 0) { front.Push (0); back.Push (0); }
		const size_t n = rings[r].size ();
		for (size_t i = 0; i < n; ++i)
			front.Push (edge (vFront[r][i], vFront[r][(i + 1) % n]));
		for (size_t i = n; i > 0; --i)
			back.Push (edge (vBack[r][i % n], vBack[r][i - 1]));
	}
	ACAPI_Body_AddPolygon (body, front, 0, mat, pidx);
	ACAPI_Body_AddPolygon (body, back, 0, mat, pidx);
	// бічні грані
	for (size_t r = 0; r < rings.size (); ++r) {
		const size_t n = rings[r].size ();
		for (size_t i = 0; i < n; ++i) {
			const size_t j = (i + 1) % n;
			GS::Array<Int32> side;
			side.Push (edge (vBack[r][i], vBack[r][j]));
			side.Push (edge (vBack[r][j], vFront[r][j]));
			side.Push (edge (vFront[r][j], vFront[r][i]));
			side.Push (edge (vFront[r][i], vBack[r][i]));
			ACAPI_Body_AddPolygon (body, side, 0, mat, pidx);
		}
	}
	ACAPI_Body_Finish (body, &memo.morphBody, &memo.morphMaterialMapTable);
	ACAPI_Body_Dispose (&body);
	return NoError;
}

} // namespace

// ---------------------------------------------------------------- записи в проєкті

static const char* kModulName = "FacadeOptimizer.Panels";

std::vector<PanelRecord> LoadRecords ()
{
	std::vector<PanelRecord> recs;
	API_ModulData md;
	BNZeroMemory (&md, sizeof (md));
	if (ACAPI_ModulData_Get (&md, GS::UniString (kModulName)) != NoError || md.dataHdl == nullptr)
		return recs;
	const GSSize sz = BMGetHandleSize (md.dataHdl);
	std::string text (*md.dataHdl, *md.dataHdl + sz);
	BMKillHandle (&md.dataHdl);
	std::istringstream in (text);
	std::string line;
	while (std::getline (in, line)) {
		std::istringstream ls (line);
		std::string g, pid, fid, hash;
		if (!std::getline (ls, g, '\t') || !std::getline (ls, pid, '\t') || !std::getline (ls, fid, '\t'))
			continue;
		std::getline (ls, hash, '\t');
		recs.push_back ({ APIGuidFromString (g.c_str ()), pid, fid, hash });
	}
	return recs;
}

GSErrCode SaveRecords (const std::vector<PanelRecord>& recs)
{
	std::ostringstream out;
	for (const PanelRecord& r : recs)
		out << GuidStr (r.guid) << '\t' << r.panelId << '\t' << r.faceId << '\t' << r.geomHash << '\n';
	const std::string s = out.str ();
	API_ModulData md;
	BNZeroMemory (&md, sizeof (md));
	md.dataVersion = 1;
	md.platformSign = GS::Act_Platform_Sign;
	md.dataHdl = BMAllocateHandle ((GSSize) s.size (), ALLOCATE_CLEAR, 0);
	if (md.dataHdl == nullptr)
		return APIERR_MEMFULL;
	if (!s.empty ())
		std::memcpy (*md.dataHdl, s.data (), s.size ());
	GSErrCode err = ACAPI_ModulData_Store (&md, GS::UniString (kModulName));
	BMKillHandle (&md.dataHdl);
	return err;
}

GSErrCode DeletePreviousPanels (const std::vector<std::string>& faceIds, int& deleted)
{
	deleted = 0;
	std::vector<PanelRecord> recs = LoadRecords (), keep;
	GS::Array<API_Guid> del;
	for (const PanelRecord& r : recs) {
		if (std::find (faceIds.begin (), faceIds.end (), r.faceId) != faceIds.end ()) {
			API_Elem_Head h;
			BNZeroMemory (&h, sizeof (h));
			h.guid = r.guid;
			if (ACAPI_Element_GetHeader (&h) == NoError)    // елемент ще існує
				del.Push (r.guid);
		} else {
			keep.push_back (r);
		}
	}
	GSErrCode err = NoError;
	if (!del.IsEmpty ()) {
		err = ACAPI_Element_Delete (del);
		if (err == NoError)
			deleted = (int) del.GetSize ();
	}
	if (err == NoError)
		SaveRecords (keep);
	return err;
}

// ---------------------------------------------------------------- створення панелей

GSErrCode CreatePanels (const fo::Variant& v, const std::vector<FaceCandidate>& faces,
						const std::vector<fo::StockItem>& catalog, const CreateOptions& opt,
						std::vector<API_Guid>& created, std::vector<std::string>& warnings)
{
	created.clear ();
	std::map<std::string, const FaceCandidate*> fmap;
	for (const FaceCandidate& fc : faces) fmap[fc.face.id] = &fc;

	const API_AttributeIndex layer = EnsureLayer (opt.layerName);
	std::map<std::string, API_PropertyDefinition> defs;
	bool propsReady = false, propsTried = false;
	std::vector<PanelRecord> recs = LoadRecords ();

	for (const fo::Piece& pc : v.pieces) {
		auto fit = fmap.find (pc.faceId);
		if (fit == fmap.end () || pc.sheetId.empty ())
			continue;
		const FaceCandidate& fc = *fit->second;
		const fo::StockItem* st = fo::FindSku (catalog, pc.sku);
		const double T = (st && st->T > 0) ? st->T : opt.panelThicknessMM;

		API_Element el;
		BNZeroMemory (&el, sizeof (el));
		el.header.typeID = API_MorphID;
		GSErrCode err = ACAPI_Element_GetDefaults (&el, nullptr);
		if (err != NoError) { warnings.push_back ("Не вдалося отримати параметри Morph за замовчуванням"); return err; }
		el.header.floorInd = fc.floorInd;
		el.header.layer = layer;
		el.morph.level = 0.0;

		API_ElementMemo memo;
		BNZeroMemory (&memo, sizeof (memo));
		API_Coord3D base = {};
		err = BuildPrismBody (fc.face, pc.poly, fc.face.facadeOffset + opt.facadeOffsetMM, fc.face.facadeOffset + opt.facadeOffsetMM + T,
							  fc.storyLevelMM, base, memo);
		if (err != NoError) { ACAPI_DisposeElemMemoHdls (&memo); continue; }
		double* tmx = el.morph.tranmat.tmx;
		tmx[0] = 1.0; tmx[1] = 0.0; tmx[2] = 0.0;  tmx[3] = base.x;
		tmx[4] = 0.0; tmx[5] = 1.0; tmx[6] = 0.0;  tmx[7] = base.y;
		tmx[8] = 0.0; tmx[9] = 0.0; tmx[10] = 1.0; tmx[11] = base.z;

		err = ACAPI_Element_Create (&el, &memo);
		ACAPI_DisposeElemMemoHdls (&memo);
		if (err != NoError) {
			warnings.push_back ("Панель " + pc.panelId + ": помилка створення Morph (" + std::to_string (err) + ")");
			continue;
		}
		created.push_back (el.header.guid);
		recs.push_back ({ el.header.guid, pc.panelId, pc.faceId, fc.face.geomHash });

		GS::UniString infoStr = FromUtf8 (pc.panelId);
		ACAPI_Database (APIDb_ChangeElementInfoStringID, &el.header.guid, &infoStr);

		if (!propsTried) {
			propsTried = true;
			propsReady = EnsureProperties (el.header.guid, defs);
			if (!propsReady)
				warnings.push_back ("Morph не класифіковано — властивості Facade Optimizer не записано (ID панелі збережено в полі ID).");
		}
		if (propsReady) {
			std::string guids;
			for (size_t k = 0; k < fc.face.sourceGuids.size (); ++k) guids += (k ? "," : "") + fc.face.sourceGuids[k];
			SetProp (el.header.guid, defs, "Panel_ID", pc.panelId);
			SetProp (el.header.guid, defs, "Source_GUID", guids);
			SetProp (el.header.guid, defs, "Face_ID", pc.faceId);
			SetProp (el.header.guid, defs, "Zone_ID", fc.face.zoneId);
			SetProp (el.header.guid, defs, "Revision", opt.revision);
			SetProp (el.header.guid, defs, "Supplier", st ? st->manufacturer : "");
			SetProp (el.header.guid, defs, "SKU", pc.sku);
			SetProp (el.header.guid, defs, "Color", st ? st->color : "");
			SetProp (el.header.guid, defs, "Finish", st ? st->finish : "");
			SetProp (el.header.guid, defs, "Thickness_mm", fo::Fmt (T, 1));
			SetProp (el.header.guid, defs, "Net_W_mm", fo::Fmt (pc.w, 1));
			SetProp (el.header.guid, defs, "Net_H_mm", fo::Fmt (pc.h, 1));
			SetProp (el.header.guid, defs, "Net_area_m2", fo::Fmt (pc.netArea * 1e-6, 4));
			SetProp (el.header.guid, defs, "Shape", pc.rect ? "rect" : "polygon");
			SetProp (el.header.guid, defs, "Rotation", pc.rotated ? "90" : "0");
			SetProp (el.header.guid, defs, "Sheet_ID", pc.sheetId);
			SetProp (el.header.guid, defs, "Offcut_parent_ID", pc.offcutParent);
			SetProp (el.header.guid, defs, "Cut_count", std::to_string (pc.cutCount));
			SetProp (el.header.guid, defs, "Batch", "");
			SetProp (el.header.guid, defs, "Cut_status", pc.whole && pc.cutCount == 0 ? "ціла плита" : "різ");
			SetProp (el.header.guid, defs, "Install_location", fc.face.storey + " / " + pc.faceId + " R" + std::to_string (pc.row) + "C" + std::to_string (pc.col));
		}
	}
	SaveRecords (recs);
	return NoError;
}

} // namespace FoAC
