// Читання/запис JSON: грані, параметри, каталог, склад, результат.
#include "fo/FacadeOptimizer.hpp"

#include "nlohmann/json.hpp"

#include <cmath>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace fo {

using json = nlohmann::json;

static json ReadJson (const std::string& path)
{
	std::ifstream f (path, std::ios::binary);
	if (!f)
		throw std::runtime_error ("Не вдається відкрити файл: " + path);
	try {
		return json::parse (f);
	} catch (const std::exception& e) {
		throw std::runtime_error ("Пошкоджений JSON " + path + ": " + e.what ());
	}
}

std::string Fmt (double v, int dec)
{
	if (std::isnan (v)) return "N/A";
	std::ostringstream s;
	s << std::fixed << std::setprecision (dec) << v;
	return s.str ();
}

template <class T> static std::optional<T> Opt (const json& j, const char* key)
{
	if (!j.contains (key) || j[key].is_null ()) return std::nullopt;
	try { return j[key].get<T> (); } catch (...) { return std::nullopt; }
}
static std::string Str (const json& j, const char* key)
{
	if (!j.contains (key) || j[key].is_null ()) return "";
	if (j[key].is_string ()) return j[key].get<std::string> ();
	return j[key].dump ();
}
static Vec3 V3 (const json& j)
{
	if (!j.is_array () || j.size () < 3) throw std::runtime_error ("Очікувався вектор [x,y,z]");
	return { j[0].get<double> (), j[1].get<double> (), j[2].get<double> () };
}
static Ring R2 (const json& j)
{
	Ring r;
	for (const json& p : j) r.push_back ({ p[0].get<double> (), p[1].get<double> () });
	return r;
}

bool StockItem::confirmed () const
{
	return (availability == "in_stock" || availability == "order") && facadeUseVerified.value_or (false);
}

const StockItem* FindSku (const std::vector<StockItem>& cat, const std::string& sku)
{
	for (const StockItem& s : cat)
		if (s.sku == sku) return &s;
	return nullptr;
}

std::vector<StockItem> LoadCatalog (const std::string& path, std::vector<std::string>* warnings)
{
	json j = ReadJson (path);
	const json& items = j.is_array () ? j : j.at ("items");
	std::vector<StockItem> out;
	for (const json& it : items) {
		StockItem s;
		s.sku = Str (it, "sku");
		if (s.sku.empty ()) { if (warnings) warnings->push_back ("Позицію каталогу без sku пропущено"); continue; }
		s.manufacturer = Str (it, "manufacturer");
		s.collection = Str (it, "collection");
		s.color = Str (it, "color");
		s.finish = Str (it, "finish");
		s.materialGroup = Str (it, "material_group");
		s.nominalW = Opt<double> (it, "nominal_W").value_or (0);
		s.nominalH = Opt<double> (it, "nominal_H").value_or (0);
		auto aw = Opt<double> (it, "actual_W"), ah = Opt<double> (it, "actual_H");
		s.W = aw.value_or (s.nominalW);
		s.H = ah.value_or (s.nominalH);
		if ((!aw || !ah) && warnings)
			warnings->push_back ("SKU " + s.sku + ": фактичний калібр невідомий — використано номінал " + Fmt (s.W, 0) + "×" + Fmt (s.H, 0));
		s.T = Opt<double> (it, "thickness").value_or (0);
		s.directionalPattern = Opt<bool> (it, "directional_pattern").value_or (false);
		if (auto r = Opt<std::vector<int>> (it, "allowed_rotations")) s.allowedRotations = *r;
		s.unitPrice = Opt<double> (it, "unit_price");
		s.currency = Str (it, "currency");
		s.priceUnit = Str (it, "price_unit");
		s.availability = it.contains ("availability") && it["availability"].is_string () ? it["availability"].get<std::string> () : "unknown";
		s.availableQty = Opt<int> (it, "available_quantity");
		s.packMultiple = Opt<int> (it, "pack_multiple");
		s.facadeUseVerified = Opt<bool> (it, "facade_use_verified");
		s.minPieceW = Opt<double> (it, "min_piece_width");
		s.minPieceH = Opt<double> (it, "min_piece_height");
		s.trimAllowance = Opt<double> (it, "trim_allowance");
		s.kerf = Opt<double> (it, "kerf");
		s.status = Str (it, "status");
		if (s.W <= 0 || s.H <= 0) {
			if (warnings) warnings->push_back ("SKU " + s.sku + ": формат не наведено — позиція недоступна для розкладки");
		}
		out.push_back (s);
	}
	return out;
}

std::vector<Face> LoadFaces (const std::string& path, std::vector<std::string>* warnings)
{
	json j = ReadJson (path);
	const json& arr = j.is_array () ? j : j.at ("faces");
	const double scale = (j.is_object () && j.value ("units", "mm") == "m") ? 1000.0 : 1.0;
	std::vector<Face> out;
	for (const json& fj : arr) {
		Face f;
		f.id = Str (fj, "face_id");
		if (fj.contains ("source_guids")) for (const json& g : fj["source_guids"]) f.sourceGuids.push_back (g.get<std::string> ());
		f.building = Str (fj, "building"); f.section = Str (fj, "section"); f.storey = Str (fj, "storey");
		f.zoneId = Str (fj, "zone_id"); f.materialGroup = Str (fj, "material_group"); f.geomHash = Str (fj, "geom_hash");
		f.origin = V3 (fj.at ("origin"));
		f.origin.x *= scale; f.origin.y *= scale; f.origin.z *= scale;
		f.U = V3 (fj.at ("u")); f.V = V3 (fj.at ("v")); f.N = V3 (fj.at ("n"));
		f.facadeOffset = fj.value ("facade_offset", 0.0) * scale;
		for (const json& r : fj.at ("regions")) {
			PolygonWithHoles p;
			p.outer = R2 (r.at ("outer"));
			if (r.contains ("holes")) for (const json& h : r["holes"]) p.holes.push_back (R2 (h));
			for (Vec2& q : p.outer) { q.x *= scale; q.y *= scale; }
			for (Ring& h : p.holes) for (Vec2& q : h) { q.x *= scale; q.y *= scale; }
			f.regions.push_back (p);
		}
		f.regions = UnionRegions (f.regions);   // нормалізація орієнтації та злиття
		if (fj.contains ("locked_seams_u")) for (const json& x : fj["locked_seams_u"]) f.lockedSeamsU.push_back (x.get<double> () * scale);
		if (fj.contains ("locked_seams_v")) for (const json& x : fj["locked_seams_v"]) f.lockedSeamsV.push_back (x.get<double> () * scale);
		if (f.regions.empty () && warnings) warnings->push_back ("Грань " + f.id + " порожня — пропущено");
		if (!f.regions.empty ()) out.push_back (f);
	}
	return out;
}

LayoutParams LoadParams (const std::string& path)
{
	json j = ReadJson (path);
	LayoutParams p;
	p.seamU = j.value ("seam_vertical_mm", p.seamU);
	p.seamV = j.value ("seam_horizontal_mm", p.seamV);
	p.kerf = j.value ("kerf_mm", p.kerf);
	p.edgeTrim = j.value ("edge_trim_mm", p.edgeTrim);
	p.minPieceW = j.value ("min_piece_width_mm", p.minPieceW);
	p.minPieceH = j.value ("min_piece_height_mm", p.minPieceH);
	p.minOffcutW = j.value ("min_offcut_width_mm", p.minOffcutW);
	p.minOffcutH = j.value ("min_offcut_height_mm", p.minOffcutH);
	p.offsetStep = j.value ("offset_step_mm", p.offsetStep);
	p.alignToFaceEdges = j.value ("align_to_face_edges", p.alignToFaceEdges);
	p.allowNarrowPieces = j.value ("allow_narrow_pieces", p.allowNarrowPieces);
	p.allowNonRect = j.value ("allow_non_rect", p.allowNonRect);
	p.guillotine = j.value ("guillotine", p.guillotine);
	p.sharedPool = j.value ("shared_pool", p.sharedPool);
	p.maxVariants = j.value ("max_variants", p.maxVariants);
	p.timeLimitSec = j.value ("time_limit_s", p.timeLimitSec);
	p.seed = j.value ("seed", p.seed);
	p.objective = j.value ("objective", p.objective);
	if (j.contains ("skus")) p.skus = j["skus"].get<std::vector<std::string>> ();
	if (j.contains ("orientations")) {
		p.orientations.clear ();
		for (const json& o : j["orientations"])
			p.orientations.push_back (o.get<std::string> () == "horizontal" ? Orientation::Horizontal : Orientation::Vertical);
	}
	return p;
}

std::vector<InventoryItem> LoadInventory (const std::string& path)
{
	std::vector<InventoryItem> out;
	if (path.empty ()) return out;
	json j = ReadJson (path);
	const json& arr = j.is_array () ? j : j.at ("items");
	for (const json& it : arr) {
		InventoryItem i;
		i.id = Str (it, "id"); i.sku = Str (it, "sku"); i.batch = Str (it, "batch_id");
		i.W = it.at ("W").get<double> (); i.H = it.at ("H").get<double> ();
		i.qty = it.value ("qty", 1);
		out.push_back (i);
	}
	return out;
}

static json Num (double v) { return std::isnan (v) ? json (nullptr) : json (std::round (v * 10000.0) / 10000.0); }

void WriteResultJson (const Result& r, const std::vector<Face>& faces, const LayoutParams& p, const std::string& path)
{
	json out;
	out["schema"] = "fo.result/1";
	out["units"] = { { "length", "mm" }, { "area", "m2" } };
	out["evaluated_variants"] = r.evaluated;
	out["seconds"] = Num (r.seconds);
	out["timed_out"] = r.timedOut;
	out["warnings"] = r.warnings;
	out["note"] = "Найкращий знайдений варіант (евристика), глобальна оптимальність не доведена. Нижня межа — за площею.";
	json params;
	params["seam_vertical_mm"] = p.seamU; params["seam_horizontal_mm"] = p.seamV; params["kerf_mm"] = p.kerf;
	params["edge_trim_mm"] = p.edgeTrim; params["min_piece_mm"] = { p.minPieceW, p.minPieceH };
	params["min_offcut_mm"] = { p.minOffcutW, p.minOffcutH }; params["shared_pool"] = p.sharedPool;
	params["objective"] = p.objective; params["skus"] = p.skus;
	out["params"] = params;
	std::map<std::string, const Face*> fmap;
	for (const Face& f : faces) fmap[f.id] = &f;
	for (const Variant& v : r.variants) {
		json jv;
		jv["name"] = v.name; jv["layout_sku"] = v.sku; jv["orientation"] = OrientationName (v.orientation);
		jv["grid_offset_mm"] = { Num (v.offU), Num (v.offV) }; jv["feasible"] = v.feasible; jv["warnings"] = v.warnings;
		const Metrics& m = v.m;
		jv["metrics"] = {
			{ "A_new_m2", Num (m.A_new) }, { "A_inventory_m2", Num (m.A_inventory) }, { "A_installed_m2", Num (m.A_installed) },
			{ "A_reusable_m2", Num (m.A_reusable) }, { "A_scrap_m2", Num (m.A_scrap) },
			{ "unused_m2", Num (m.A_reusable + m.A_scrap) }, { "unused_pct", Num (m.unusedPct ()) },
			{ "scrap_pct", Num (m.scrapPct ()) }, { "utilization", Num (m.utilization ()) },
			{ "balance_error_m2", Num (m.balanceError ()) }, { "sheets_new", m.sheetsNew }, { "sheets_inventory", m.sheetsInventory },
			{ "sheets_by_sku", m.sheetsBySku }, { "lower_bound_sheets_largest_format", m.lowerBoundSheets }, { "lower_bound_purchase_m2", Num (m.lowerBoundArea) },
			{ "pieces", m.pieces }, { "whole_sheets", m.wholeSheets }, { "cuts", m.cuts }, { "unique_sizes", m.uniqueSizes },
			{ "scrap_offcuts_count", m.scrapPieces }, { "reusable_offcuts_count", m.reusablePieces },
			{ "narrow_pieces", m.narrowPieces }, { "non_rect_pieces", m.nonRectPieces }, { "unplaced", m.unplaced },
			{ "cost", m.cost ? json (*m.cost) : json (nullptr) } };
		json pcs = json::array ();
		for (const Piece& pc : v.pieces) {
			json jp;
			jp["panel_id"] = pc.panelId; jp["face_id"] = pc.faceId; jp["sku"] = pc.sku;
			jp["net_W_mm"] = Num (pc.w); jp["net_H_mm"] = Num (pc.h); jp["net_area_m2"] = Num (pc.netArea * 1e-6);
			jp["shape"] = pc.rect ? "rect" : "polygon"; jp["whole"] = pc.whole; jp["narrow"] = pc.narrow;
			jp["uv_min_mm"] = { Num (pc.minU), Num (pc.minV) };
			json outer = json::array ();
			for (const Vec2& q : pc.poly.outer) outer.push_back ({ Num (q.x), Num (q.y) });
			jp["uv_outer_mm"] = outer;
			if (auto it = fmap.find (pc.faceId); it != fmap.end ()) {
				json xyz = json::array ();
				for (const Vec2& q : pc.poly.outer) {
					Vec3 w = ToXYZ (*it->second, q.x, q.y, it->second->facadeOffset);
					xyz.push_back ({ Num (w.x), Num (w.y), Num (w.z) });
				}
				jp["xyz_outer_mm"] = xyz;
				jp["source_guids"] = it->second->sourceGuids;
				jp["zone_id"] = it->second->zoneId;
			}
			jp["sheet_id"] = pc.sheetId.empty () ? json (nullptr) : json (pc.sheetId);
			jp["sheet_pos_mm"] = { Num (pc.sx), Num (pc.sy) }; jp["rotated"] = pc.rotated;
			jp["cut_count"] = pc.cutCount;
			jp["offcut_parent_id"] = pc.offcutParent.empty () ? json (nullptr) : json (pc.offcutParent);
			pcs.push_back (jp);
		}
		jv["panels"] = pcs;
		json shs = json::array ();
		for (const Sheet& s : v.sheets) {
			json js;
			js["sheet_id"] = s.sheetId; js["sku"] = s.sku; js["W_mm"] = s.W; js["H_mm"] = s.H;
			js["from_inventory"] = s.fromInventory; js["cuts"] = s.cuts;
			json ids = json::array ();
			for (int i : s.pieceIdx) ids.push_back (v.pieces[i].panelId);
			js["panels"] = ids;
			shs.push_back (js);
		}
		jv["sheets"] = shs;
		json ocs = json::array ();
		for (const Offcut& o : v.offcuts)
			ocs.push_back ({ { "offcut_id", o.id }, { "sheet_id", o.sheetId }, { "sku", o.sku }, { "x_mm", Num (o.x) }, { "y_mm", Num (o.y) },
							 { "W_mm", Num (o.w) }, { "H_mm", Num (o.h) }, { "reusable", o.reusable } });
		jv["offcuts"] = ocs;
		out["variants"].push_back (jv);
	}
	std::ofstream f (path, std::ios::binary);
	f << out.dump (1);
}

} // namespace fo
