// Етап 1: розкладка сітки панелей на гранях з отворами.
#include "fo/FacadeOptimizer.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <sstream>

namespace fo {

static void FaceBounds (const Face& f, double& minU, double& minV, double& maxU, double& maxV)
{
	minU = minV = 1e300; maxU = maxV = -1e300;
	for (const PolygonWithHoles& r : f.regions) {
		double a, b, c, d;
		Bounds (r, a, b, c, d);
		minU = std::min (minU, a); minV = std::min (minV, b);
		maxU = std::max (maxU, c); maxV = std::max (maxV, d);
	}
}

static void ModuleSize (const StockItem& s, Orientation o, double& pw, double& ph)
{
	const double shortSide = std::min (s.W, s.H), longSide = std::max (s.W, s.H);
	if (o == Orientation::Vertical) { pw = shortSide; ph = longSide; }
	else                            { pw = longSide;  ph = shortSide; }
}

// Смуги між заблокованими швами: [start, end] для кожної смуги.
struct Band { double a, b; };
static std::vector<Band> MakeBands (double lo, double hi, std::vector<double> locked, double seam)
{
	std::sort (locked.begin (), locked.end ());
	std::vector<Band> bands;
	double start = lo;
	for (double L : locked) {
		if (L <= lo + 1 || L >= hi - 1)
			continue;
		bands.push_back ({ start, L - seam / 2 });
		start = L + seam / 2;
	}
	bands.push_back ({ start, hi });
	return bands;
}

// Позиції клітинок уздовж осі у смузі: [x, x+size], крок size+seam, старт зміщено на off.
static std::vector<std::pair<double, double>> Cells (const Band& b, double size, double seam, double off)
{
	std::vector<std::pair<double, double>> out;
	const double pitch = size + seam;
	double x = b.a + std::fmod (off, pitch);
	if (x > b.a + 1e-6)
		x -= pitch;                     // часткова перша клітинка
	for (; x < b.b - 1e-6; x += pitch) {
		const double c0 = std::max (x, b.a), c1 = std::min (x + size, b.b);
		if (c1 - c0 > 1e-3)
			out.push_back ({ c0, c1 });
	}
	return out;
}

// Розбиття ортогонального полігона на прямокутники смугами вздовж осі (alongU: вертикальні різи).
// Між сусідніми прямокутниками додається шов seam (по seam/2 з кожного боку).
struct RectPart { double x0, y0, x1, y1; };
static bool Decompose (const PolygonWithHoles& poly, bool verticalCuts, double seam, std::vector<RectPart>& out)
{
	std::vector<double> cs;
	auto addRing = [&] (const Ring& r) {
		for (size_t i = 0; i < r.size (); ++i) {
			const Vec2& a = r[i];
			const Vec2& b = r[(i + 1) % r.size ()];
			if (std::fabs (a.x - b.x) > 0.01 && std::fabs (a.y - b.y) > 0.01)
				return false;                       // похиле ребро — не ортогональний
			cs.push_back (verticalCuts ? a.x : a.y);
		}
		return true;
	};
	if (!addRing (poly.outer)) return false;
	for (const Ring& h : poly.holes) if (!addRing (h)) return false;
	std::sort (cs.begin (), cs.end ());
	cs.erase (std::unique (cs.begin (), cs.end (), [] (double a, double b) { return std::fabs (a - b) < 0.01; }), cs.end ());
	// смуги та їхні інтервали по іншій осі
	struct Strip { double a, b; std::vector<std::pair<double, double>> iv; };
	std::vector<Strip> strips;
	double minU, minV, maxU, maxV;
	Bounds (poly, minU, minV, maxU, maxV);
	for (size_t i = 0; i + 1 < cs.size (); ++i) {
		Strip s { cs[i], cs[i + 1], {} };
		auto parts = verticalCuts ? ClipRect ({ poly }, s.a, minV - 1, s.b, maxV + 1)
								  : ClipRect ({ poly }, minU - 1, s.a, maxU + 1, s.b);
		for (const PolygonWithHoles& p : parts) {
			double a, b, c, d;
			Bounds (p, a, b, c, d);
			if (verticalCuts) s.iv.push_back ({ b, d }); else s.iv.push_back ({ a, c });
		}
		std::sort (s.iv.begin (), s.iv.end ());
		strips.push_back (s);
	}
	// злиття сусідніх смуг з однаковими інтервалами
	std::vector<RectPart> rects;
	for (size_t i = 0; i < strips.size ();) {
		size_t j = i + 1;
		while (j < strips.size () && strips[j].iv.size () == strips[i].iv.size () &&
			   std::equal (strips[j].iv.begin (), strips[j].iv.end (), strips[i].iv.begin (),
						   [] (auto& p, auto& q) { return std::fabs (p.first - q.first) < 0.01 && std::fabs (p.second - q.second) < 0.01; }))
			++j;
		for (const auto& iv : strips[i].iv) {
			if (verticalCuts) rects.push_back ({ strips[i].a, iv.first, strips[j - 1].b, iv.second });
			else              rects.push_back ({ iv.first, strips[i].a, iv.second, strips[j - 1].b });
		}
		i = j;
	}
	// шов на внутрішніх лініях розрізу
	for (RectPart& r : rects) {
		for (const RectPart& o : rects) {
			if (&r == &o) continue;
			const bool overlapV = std::min (r.y1, o.y1) - std::max (r.y0, o.y0) > 0.01;
			const bool overlapU = std::min (r.x1, o.x1) - std::max (r.x0, o.x0) > 0.01;
			if (overlapV && std::fabs (r.x1 - o.x0) < 0.01) r.x1 -= seam / 2;
			if (overlapV && std::fabs (r.x0 - o.x1) < 0.01) r.x0 += seam / 2;
			if (overlapU && std::fabs (r.y1 - o.y0) < 0.01) r.y1 -= seam / 2;
			if (overlapU && std::fabs (r.y0 - o.y1) < 0.01) r.y0 += seam / 2;
		}
	}
	out.clear ();
	for (const RectPart& r : rects)
		if (r.x1 - r.x0 > 0.5 && r.y1 - r.y0 > 0.5)
			out.push_back (r);
	return true;
}

// Вибір кращого з двох розбиттів: менше вузьких деталей, потім менше деталей, потім більша мін. сторона.
static bool SplitToRects (const PolygonWithHoles& poly, const LayoutParams& P, std::vector<RectPart>& best)
{
	std::vector<RectPart> a, b;
	const bool okA = Decompose (poly, true, P.seamU, a);
	const bool okB = Decompose (poly, false, P.seamV, b);
	if (!okA && !okB) return false;
	auto score = [&] (const std::vector<RectPart>& v) {
		int narrow = 0; double minSide = 1e300;
		for (const RectPart& r : v) {
			const double w = r.x1 - r.x0, h = r.y1 - r.y0;
			if (w < P.minPieceW || h < P.minPieceH) ++narrow;
			minSide = std::min (minSide, std::min (w, h));
		}
		return std::make_tuple (narrow, (int) v.size (), -minSide);
	};
	if (!okB || (okA && score (a) <= score (b))) best = a; else best = b;
	return true;
}

std::vector<Piece> Panelize (const PanelizeInput& in, std::vector<std::string>& warnings)
{
	std::vector<Piece> pieces;
	const LayoutParams& P = *in.params;
	double pw, ph;
	ModuleSize (*in.stock, in.orientation, pw, ph);
	if (pw <= 0 || ph <= 0) {
		warnings.push_back ("Формат " + in.stock->sku + " має нульовий розмір — пропущено");
		return pieces;
	}
	for (const Face& f : *in.faces) {
		if (f.regions.empty ())
			continue;
		double minU, minV, maxU, maxV;
		FaceBounds (f, minU, minV, maxU, maxV);
		std::vector<double> lu, lv;
		for (double x : f.lockedSeamsU) lu.push_back (x);
		for (double y : f.lockedSeamsV) lv.push_back (y);
		const auto bandsU = MakeBands (minU, maxU, lu, P.seamU);
		const auto bandsV = MakeBands (minV, maxV, lv, P.seamV);
		int col = 0;
		for (const Band& bu : bandsU) {
			const auto cols = Cells (bu, pw, P.seamU, in.offU);
			for (const auto& cu : cols) {
				++col;
				int row = 0;
				for (const Band& bv : bandsV) {
					const auto rows = Cells (bv, ph, P.seamV, in.offV);
					for (const auto& cv : rows) {
						++row;
						auto raw = ClipRect (f.regions, cu.first, cv.first, cu.second, cv.second);
						std::vector<PolygonWithHoles> parts;
						for (PolygonWithHoles& poly : raw) {
							double a, b, c, d;
							Bounds (poly, a, b, c, d);
							const bool isRect = poly.holes.empty () && std::fabs (PolyArea (poly) - (c - a) * (d - b)) <= 1e-4 * (c - a) * (d - b) + 1.0;
							std::vector<RectPart> rs;
							if (!isRect && !P.allowNonRect && SplitToRects (poly, P, rs)) {
								for (const RectPart& r : rs) {
									PolygonWithHoles q;
									q.outer = { { r.x0, r.y0 }, { r.x1, r.y0 }, { r.x1, r.y1 }, { r.x0, r.y1 } };
									parts.push_back (q);
								}
							} else {
								parts.push_back (std::move (poly));
							}
						}
						int k = 0;
						for (PolygonWithHoles& poly : parts) {
							Piece pc;
							pc.faceId = f.id;
							pc.sku = in.stock->sku;
							pc.orientation = in.orientation;
							pc.row = row; pc.col = col;
							double a, b, c, d;
							Bounds (poly, a, b, c, d);
							pc.minU = a; pc.minV = b; pc.w = c - a; pc.h = d - b;
							pc.netArea = PolyArea (poly);
							pc.rect = poly.holes.empty () && std::fabs (pc.netArea - pc.w * pc.h) <= 1e-4 * pc.w * pc.h + 1.0;
							pc.whole = pc.rect && std::fabs (pc.w - pw) < 0.01 && std::fabs (pc.h - ph) < 0.01;
							pc.narrow = pc.w < P.minPieceW - 1e-6 || pc.h < P.minPieceH - 1e-6;
							pc.poly = std::move (poly);
							std::ostringstream id;
							id << f.id << "-R" << row << "C" << col;
							if (parts.size () > 1)
								id << "-" << (++k);
							pc.panelId = id.str ();
							pieces.push_back (std::move (pc));
						}
					}
				}
			}
		}
	}
	return pieces;
}

std::vector<double> OffsetCandidates (const std::vector<Face>& faces, bool alongU, double pitch, const LayoutParams& p)
{
	std::set<long long> keys;
	std::vector<double> out;
	auto add = [&] (double v) {
		double m = std::fmod (v, pitch);
		if (m < 0) m += pitch;
		const long long k = std::llround (m);   // з точністю до 1 мм
		if (keys.insert (k % std::llround (pitch)).second)
			out.push_back ((double) (k % std::llround (pitch)));
	};
	add (0);
	const double step = std::max (1.0, p.offsetStep);
	for (double x = step; x < pitch - 1e-6; x += step)
		add (x);
	if (p.alignToFaceEdges) {
		for (const Face& f : faces) {
			double minU, minV, maxU, maxV;
			FaceBounds (f, minU, minV, maxU, maxV);
			const double base = alongU ? minU : minV;
			auto edge = [&] (const Ring& r) {
				for (const Vec2& q : r) {
					const double c = alongU ? q.x : q.y;
					add (c - base);                                   // клітинка починається від ребра
					add (c - base + (alongU ? p.seamU : p.seamV));    // шов на ребрі
					add (c - base - (pitch - (alongU ? p.seamU : p.seamV)));
				}
			};
			for (const PolygonWithHoles& r : f.regions) {
				for (const Ring& h : r.holes)
					edge (h);
				edge (r.outer);
			}
			add ((alongU ? (maxU - minU) : (maxV - minV)));            // симетрія до протилежного краю
		}
	}
	std::sort (out.begin (), out.end ());
	return out;
}

const char* OrientationName (Orientation o)
{
	return o == Orientation::Vertical ? "vertical" : "horizontal";
}

} // namespace fo
