// Облік площ, порівняння варіантів і пошук розкладки.
#include "fo/FacadeOptimizer.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <sstream>

namespace fo {

static const double MM2_TO_M2 = 1e-6;

double Metrics::unusedPct () const
{
	const double d = A_new + A_inventory;
	return d > 0 ? 100.0 * (A_reusable + A_scrap) / d : std::numeric_limits<double>::quiet_NaN ();
}
double Metrics::scrapPct () const
{
	const double d = A_new + A_inventory;
	return d > 0 ? 100.0 * A_scrap / d : std::numeric_limits<double>::quiet_NaN ();
}
double Metrics::utilization () const
{
	const double d = A_new + A_inventory;
	return d > 0 ? A_installed / d : std::numeric_limits<double>::quiet_NaN ();
}
double Metrics::balanceError () const
{
	return std::fabs (A_new + A_inventory - A_installed - A_reusable - A_scrap);
}

void ComputeMetrics (Variant& v, const std::vector<StockItem>& catalog, const LayoutParams& p)
{
	Metrics m;
	std::map<std::string, const Sheet*> byId;
	std::map<std::string, double> blankAreaBySku, maxSheetBySku;
	std::set<std::pair<long long, long long>> sizes;
	bool allPrices = true;
	double cost = 0;
	std::map<std::string, double> newAreaBySku;

	for (const Sheet& s : v.sheets) {
		byId[s.sheetId] = &s;
		const double a = s.W * s.H * MM2_TO_M2;
		if (s.fromInventory) { m.A_inventory += a; m.sheetsInventory++; }
		else { m.A_new += a; m.sheetsNew++; m.sheetsBySku[s.sku]++; newAreaBySku[s.sku] += a; }
		m.cuts += s.cuts;
		maxSheetBySku[s.sku] = std::max (maxSheetBySku[s.sku], s.W * s.H);
	}
	double scrapDirect = 0;   // незалежний підрахунок для контролю балансу
	for (const Piece& pc : v.pieces) {
		if (pc.sheetId.empty ()) { m.unplaced++; continue; }
		m.pieces++;
		m.A_installed += pc.netArea * MM2_TO_M2;
		m.A_rectBlanks += pc.w * pc.h * MM2_TO_M2;
		scrapDirect += (pc.w * pc.h - pc.netArea) * MM2_TO_M2;
		if (pc.whole && pc.cutCount == 0) m.wholeSheets++;
		if (pc.narrow) m.narrowPieces++;
		if (!pc.rect) m.nonRectPieces++;
		sizes.insert ({ std::llround (std::min (pc.w, pc.h)), std::llround (std::max (pc.w, pc.h)) });
		blankAreaBySku[pc.sku] += pc.w * pc.h;
	}
	for (const Sheet& s : v.sheets) {
		double used = 0;
		for (int i : s.pieceIdx) used += v.pieces[i].w * v.pieces[i].h;
		double free = 0;
		for (const FreeRect& f : s.free) free += f.w * f.h;
		scrapDirect += (s.W * s.H - used - free) * MM2_TO_M2;   // пропили, торцювання
	}
	for (const Offcut& o : v.offcuts) {
		const double a = o.w * o.h * MM2_TO_M2;
		if (o.reusable) { m.A_reusable += a; m.reusablePieces++; }
		else { scrapDirect += a; if (o.w * o.h > 100.0) m.scrapPieces++; }
	}
	m.A_scrap = scrapDirect;
	m.lowerBoundArea = m.A_rectBlanks;
	m.uniqueSizes = (int) sizes.size ();

	// нижня межа: площа заготовок / найбільша плита групи
	for (const auto& [sku, area] : blankAreaBySku) {
		const double big = maxSheetBySku.count (sku) ? maxSheetBySku[sku] : 0;
		double best = big;
		for (const std::string& s2 : p.skus)
			if (const StockItem* st = FindSku (catalog, s2))
				best = std::max (best, st->W * st->H);
		if (best > 0)
			m.lowerBoundSheets += (int) std::ceil (area / best - 1e-9);
	}

	for (const auto& [sku, n] : m.sheetsBySku) {
		const StockItem* st = FindSku (catalog, sku);
		if (!st || !st->unitPrice) { allPrices = false; continue; }
		if (st->priceUnit == "м²" || st->priceUnit == "m2")
			cost += *st->unitPrice * newAreaBySku[sku];
		else if (st->priceUnit == "шт." || st->priceUnit == "pcs" || st->priceUnit.empty ())
			cost += *st->unitPrice * n;
		else
			allPrices = false;   // упаковки — потрібна кратність пакування
	}
	if (allPrices && !m.sheetsBySku.empty ())
		m.cost = cost;
	v.m = m;
	if (m.balanceError () > 1e-6)
		v.warnings.push_back ("Баланс площ не зійшовся: " + Fmt (m.balanceError (), 6) + " м²");
	if (m.narrowPieces > 0 && !p.allowNarrowPieces) {
		v.feasible = false;
		v.warnings.push_back (std::to_string (m.narrowPieces) + " деталей вужчі за мінімум (" + Fmt (p.minPieceW, 0) + "×" + Fmt (p.minPieceH, 0) + " мм)");
	}
	if (m.nonRectPieces > 0 && !p.allowNonRect) {
		v.feasible = false;
		v.warnings.push_back (std::to_string (m.nonRectPieces) + " непрямокутних деталей (заборонено параметрами)");
	}
}

static int Cmp (double a, double b, double tol)
{
	if (a < b - tol) return -1;
	if (a > b + tol) return 1;
	return 0;
}

bool Better (const Variant& a, const Variant& b, const std::string& objective)
{
	if (a.feasible != b.feasible) return a.feasible;
	if (a.m.unplaced != b.m.unplaced) return a.m.unplaced < b.m.unplaced;
	const Metrics& x = a.m;
	const Metrics& y = b.m;
	const double ux = x.A_reusable + x.A_scrap, uy = y.A_reusable + y.A_scrap;
	auto costCmp = [&] () {
		if (x.cost && y.cost) return Cmp (*x.cost, *y.cost, 0.005);
		return 0;
	};
	std::vector<int> keys;
	if (objective == "min_cost")
		keys = { costCmp (), Cmp (ux, uy, 1e-4), Cmp (x.A_scrap, y.A_scrap, 1e-4) };
	else if (objective == "min_cuts")
		keys = { Cmp (x.cuts, y.cuts, 0.5), Cmp (ux, uy, 1e-4), Cmp (x.uniqueSizes, y.uniqueSizes, 0.5) };
	else if (objective == "max_whole")
		keys = { -Cmp (x.wholeSheets, y.wholeSheets, 0.5), Cmp (ux, uy, 1e-4), Cmp (x.cuts, y.cuts, 0.5) };
	else  // min_unused
		keys = { Cmp (ux, uy, 1e-4), Cmp (x.A_scrap, y.A_scrap, 1e-4), costCmp (),
				 Cmp (x.scrapPieces, y.scrapPieces, 0.5), Cmp (x.cuts, y.cuts, 0.5), Cmp (x.uniqueSizes, y.uniqueSizes, 0.5) };
	for (int k : keys)
		if (k != 0) return k < 0;
	if (a.offV != b.offV) return a.offV < b.offV;      // детермінований tie-break
	return a.offU < b.offU;
}

static void ModuleSize (const StockItem& s, Orientation o, double& pw, double& ph)
{
	const double sh = std::min (s.W, s.H), lg = std::max (s.W, s.H);
	if (o == Orientation::Vertical) { pw = sh; ph = lg; } else { pw = lg; ph = sh; }
}

Result Optimize (const std::vector<Face>& faces, const std::vector<StockItem>& catalog,
				 const std::vector<InventoryItem>& inventory, const LayoutParams& params, ProgressFn progress)
{
	using Clock = std::chrono::steady_clock;
	const auto t0 = Clock::now ();
	Result res;
	std::vector<Variant> pool;

	if (faces.empty ()) { res.warnings.push_back ("Не вибрано жодної грані"); return res; }
	if (params.skus.empty ()) { res.warnings.push_back ("Не вибрано жодного формату каталогу"); return res; }

	struct Job { const StockItem* st; Orientation o; };
	std::vector<Job> jobs;
	for (const std::string& sku : params.skus) {
		const StockItem* st = FindSku (catalog, sku);
		if (!st) { res.warnings.push_back ("SKU " + sku + " відсутній у каталозі"); continue; }
		if (!st->confirmed ())
			res.warnings.push_back ("SKU " + sku + ": наявність/придатність не підтверджено — результат попередній");
		for (Orientation o : params.orientations)
			jobs.push_back ({ st, o });
	}

	auto timeUp = [&] () {
		return std::chrono::duration<double> (Clock::now () - t0).count () > params.timeLimitSec;
	};

	std::map<std::tuple<std::string, int, long long, long long>, size_t> seen;
	auto evaluate = [&] (const Job& j, double offU, double offV) -> size_t {
		auto key = std::make_tuple (j.st->sku, (int) j.o, std::llround (offU), std::llround (offV));
		auto it = seen.find (key);
		if (it != seen.end ()) return it->second;
		Variant v;
		v.sku = j.st->sku; v.orientation = j.o; v.offU = offU; v.offV = offV;
		PanelizeInput pin { &faces, j.st, j.o, offU, offV, &params };
		v.pieces = Panelize (pin, v.warnings);
		CutInput cin { &v.pieces, &catalog, &inventory, &params, {} };
		Cut (cin, v);
		ComputeMetrics (v, catalog, params);
		res.evaluated++;
		pool.push_back (std::move (v));
		seen[key] = pool.size () - 1;
		return pool.size () - 1;
	};

	int done = 0, total = 0;
	std::vector<std::pair<std::vector<double>, std::vector<double>>> cands;
	for (const Job& j : jobs) {
		double pw, ph;
		ModuleSize (*j.st, j.o, pw, ph);
		auto cu = OffsetCandidates (faces, true, pw + params.seamU, params);
		auto cv = OffsetCandidates (faces, false, ph + params.seamV, params);
		total += (int) (cu.size () + cv.size ()) * 2;
		cands.push_back ({ cu, cv });
	}

	// координатний спуск по стартах сітки (2 проходи) для кожного формату/орієнтації
	for (size_t ji = 0; ji < jobs.size () && !res.timedOut; ++ji) {
		const Job& j = jobs[ji];
		double bu = 0, bv = 0;
		size_t best = evaluate (j, bu, bv);
		for (int pass = 0; pass < 2 && !res.timedOut; ++pass) {
			for (int axis = 0; axis < 2 && !res.timedOut; ++axis) {
				const auto& cs = axis == 0 ? cands[ji].first : cands[ji].second;
				for (double c : cs) {
					const size_t v = axis == 0 ? evaluate (j, c, bv) : evaluate (j, bu, c);
					if (Better (pool[v], pool[best], params.objective)) { best = v; bu = pool[best].offU; bv = pool[best].offV; }
					++done;
					if (progress && !progress (done, total)) { res.timedOut = true; res.warnings.push_back ("Розрахунок скасовано користувачем — показано найкращий знайдений варіант"); break; }
					if (timeUp ()) { res.timedOut = true; res.warnings.push_back ("Ліміт часу — показано найкращий знайдений варіант"); break; }
				}
			}
		}
	}

	// ранжування; альтернативи — по можливості інший формат/орієнтація
	std::vector<size_t> order (pool.size ());
	for (size_t i = 0; i < order.size (); ++i) order[i] = i;
	std::sort (order.begin (), order.end (), [&] (size_t a, size_t b) { return Better (pool[a], pool[b], params.objective); });
	std::set<std::pair<std::string, int>> usedKinds;
	std::vector<size_t> pick;
	for (size_t i : order) {
		if ((int) pick.size () >= params.maxVariants) break;
		auto kind = std::make_pair (pool[i].sku, (int) pool[i].orientation);
		if (usedKinds.insert (kind).second) pick.push_back (i);
	}
	for (size_t i : order) {
		if ((int) pick.size () >= params.maxVariants) break;
		if (std::find (pick.begin (), pick.end (), i) == pick.end ()) {
			// інша прив'язка того ж формату, але з іншими показниками
			bool dup = false;
			for (size_t q : pick)
				if (std::fabs ((pool[q].m.A_reusable + pool[q].m.A_scrap) - (pool[i].m.A_reusable + pool[i].m.A_scrap)) < 1e-4 &&
					pool[q].m.sheetsNew == pool[i].m.sheetsNew)
					dup = true;
			if (!dup) pick.push_back (i);
		}
	}
	const char* names[] = { "Найкращий знайдений", "Альтернатива A", "Альтернатива B", "Альтернатива C", "Альтернатива D" };
	for (size_t k = 0; k < pick.size (); ++k) {
		Variant v = pool[pick[k]];
		v.name = names[std::min<size_t> (k, 4)];
		res.variants.push_back (std::move (v));
	}
	res.seconds = std::chrono::duration<double> (Clock::now () - t0).count ();
	return res;
}

} // namespace fo
