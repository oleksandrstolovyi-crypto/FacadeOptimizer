// Етап 2: розкрій деталей із заводських плит (гільйотинний, з пропилом і торцюванням).
#include "fo/FacadeOptimizer.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <sstream>

namespace fo {

namespace {

const double EPS = 1e-6;

// Ключ сумісності: одна серія/колір/фактура/товщина — можна різати з різних форматів.
std::string CompatKey (const StockItem& s)
{
	std::ostringstream k;
	k << s.manufacturer << "|" << s.collection << "|" << s.color << "|" << s.finish << "|" << s.T << "|" << s.materialGroup;
	return k.str ();
}

bool CanRotate (const StockItem& s)
{
	if (s.directionalPattern)
		return false;
	return std::find (s.allowedRotations.begin (), s.allowedRotations.end (), 90) != s.allowedRotations.end ();
}

// Розміри деталі у системі плити: вісь y плити — довга сторона.
void PieceInSheetAxes (const Piece& p, double& w, double& h)
{
	if (p.orientation == Orientation::Vertical) { w = p.w; h = p.h; }
	else                                        { w = p.h; h = p.w; }
}

struct OpenSheet {
	Sheet s;
	const StockItem* stock = nullptr;
};

// Спроба розмістити прямокутник w×h у вільних прямокутниках плити (best short side fit).
bool FindSpot (const Sheet& s, double w, double h, bool allowRot, int& bestIdx, bool& rot, double& score)
{
	bestIdx = -1; score = 1e300; rot = false;
	for (size_t i = 0; i < s.free.size (); ++i) {
		const FreeRect& f = s.free[i];
		for (int r = 0; r < (allowRot ? 2 : 1); ++r) {
			const double pw = r ? h : w, ph = r ? w : h;
			if (pw <= f.w + EPS && ph <= f.h + EPS) {
				const double sc = std::min (f.w - pw, f.h - ph) * 1e6 + std::max (f.w - pw, f.h - ph);
				if (sc < score) { score = sc; bestIdx = (int) i; rot = r != 0; }
			}
		}
	}
	return bestIdx >= 0;
}

// Розмістити й розрізати (гільйотина, правило коротшого залишку).
void Place (Sheet& s, int fi, double pw, double ph, double kerf, double& px, double& py, int& cuts)
{
	const FreeRect f = s.free[fi];
	s.free.erase (s.free.begin () + fi);
	px = f.x; py = f.y;
	const double rw = f.w - pw, rh = f.h - ph;
	cuts = (rw > EPS ? 1 : 0) + (rh > EPS ? 1 : 0);
	auto push = [&] (double x, double y, double w, double h) {
		if (w > EPS && h > EPS)
			s.free.push_back ({ x, y, w, h });
	};
	if (rw < rh) {   // різ уздовж x на всю ширину, потім залишок праворуч від деталі
		push (f.x, f.y + ph + kerf, f.w, rh - kerf);
		push (f.x + pw + kerf, f.y, rw - kerf, ph);
	} else {         // різ уздовж y на всю висоту
		push (f.x + pw + kerf, f.y, rw - kerf, f.h);
		push (f.x, f.y + ph + kerf, pw, rh - kerf);
	}
	s.cuts += cuts;
}

Sheet NewSheet (const StockItem& st, const LayoutParams& P, int n, bool inv, const std::string& invId)
{
	Sheet s;
	s.sku = st.sku;
	s.W = std::min (st.W, st.H);
	s.H = std::max (st.W, st.H);
	s.fromInventory = inv;
	s.inventoryId = invId;
	std::ostringstream id;
	id << (inv ? "INV-" : "S-") << st.sku << "-" << n;
	s.sheetId = id.str ();
	const double t = st.trimAllowance.value_or (P.edgeTrim);
	s.free.push_back ({ t, t, s.W - 2 * t, s.H - 2 * t });
	return s;
}

} // namespace

void Cut (const CutInput& in, Variant& out)
{
	std::vector<Piece>& pieces = *in.pieces;
	const LayoutParams& P = *in.params;
	const std::vector<StockItem>& cat = *in.catalog;

	// групи: сумісність матеріалу (+ грань, якщо спільний пул вимкнено)
	std::map<std::string, std::vector<int>> groups;
	std::map<std::string, std::vector<const StockItem*>> groupStock;
	for (size_t i = 0; i < pieces.size (); ++i) {
		const StockItem* st = FindSku (cat, pieces[i].sku);
		if (!st) {
			out.warnings.push_back ("SKU " + pieces[i].sku + " відсутній у каталозі");
			continue;
		}
		std::string key = CompatKey (*st);
		if (!P.sharedPool)
			key += "#" + pieces[i].faceId;
		groups[key].push_back ((int) i);
		auto& gs = groupStock[key];
		if (gs.empty ()) {
			for (const std::string& sku : P.skus) {
				const StockItem* c = FindSku (cat, sku);
				if (c && CompatKey (*c) == CompatKey (*st))
					gs.push_back (c);
			}
			if (std::find (gs.begin (), gs.end (), st) == gs.end ())
				gs.push_back (st);
		}
	}

	std::map<std::string, int> usedNew;      // sku → кількість нових плит
	std::map<std::string, int> invLeft;      // inventory id → залишок шт.
	if (in.inventory)
		for (const InventoryItem& it : *in.inventory)
			invLeft[it.id] = it.qty;
	int sheetCounter = 0;

	for (auto& [key, idx] : groups) {
		const auto& stocks = groupStock[key];
		// сортування: спершу високі/великі деталі; однакові розміри разом
		std::stable_sort (idx.begin (), idx.end (), [&] (int a, int b) {
			double aw, ah, bw, bh;
			PieceInSheetAxes (pieces[a], aw, ah);
			PieceInSheetAxes (pieces[b], bw, bh);
			if (std::fabs (ah - bh) > 0.5) return ah > bh;
			if (std::fabs (aw - bw) > 0.5) return aw > bw;
			return pieces[a].panelId < pieces[b].panelId;
		});

		std::vector<Sheet> open;
		std::vector<const StockItem*> openStock;

		auto availableNew = [&] (const StockItem* st) {
			if (!st->availableQty)
				return true;
			return usedNew[st->sku] < *st->availableQty;
		};

		std::vector<bool> placed (idx.size (), false);
		for (size_t k = 0; k < idx.size (); ++k) {
			Piece& pc = pieces[idx[k]];
			double w, h;
			PieceInSheetAxes (pc, w, h);

			// 1) ціла заводська плита без різу
			if (pc.whole) {
				const StockItem* st = FindSku (cat, pc.sku);
				if (st && availableNew (st)) {
					Sheet s = NewSheet (*st, P, ++sheetCounter, false, "");
					s.free.clear ();
					pc.sheetId = s.sheetId; pc.sx = 0; pc.sy = 0; pc.cutCount = 0;
					s.pieceIdx.push_back (idx[k]);
					usedNew[st->sku]++;
					out.sheets.push_back (s);
					placed[k] = true;
					continue;
				}
			}

			// 2) у вже відкриту плиту / залишок
			int bestSheet = -1, bestFree = -1; bool bestRot = false; double bestScore = 1e300;
			for (size_t si = 0; si < open.size (); ++si) {
				int fi; bool rot; double sc;
				if (FindSpot (open[si], w, h, CanRotate (*openStock[si]), fi, rot, sc) && sc < bestScore) {
					bestSheet = (int) si; bestFree = fi; bestRot = rot; bestScore = sc;
				}
			}

			// 3) наявна заготовка на складі
			if (bestSheet < 0 && in.inventory) {
				for (const InventoryItem& it : *in.inventory) {
					if (invLeft[it.id] <= 0)
						continue;
					const StockItem* st = FindSku (cat, it.sku);
					if (!st || CompatKey (*st) != CompatKey (*stocks.front ()))
						continue;
					StockItem tmp = *st;
					tmp.W = it.W; tmp.H = it.H;
					Sheet s = NewSheet (tmp, P, ++sheetCounter, true, it.id);
					int fi; bool rot; double sc;
					if (FindSpot (s, w, h, CanRotate (*st), fi, rot, sc)) {
						invLeft[it.id]--;
						open.push_back (s);
						openStock.push_back (st);
						bestSheet = (int) open.size () - 1; bestFree = fi; bestRot = rot;
						break;
					}
				}
			}

			// 4) нова плита: формат, що найкраще заповнюється рештою деталей
			if (bestSheet < 0) {
				const StockItem* bestSt = nullptr;
				double bestFill = -1;
				for (const StockItem* st : stocks) {
					if (!availableNew (st))
						continue;
					Sheet trial = NewSheet (*st, P, 0, false, "");
					int fi; bool rot; double sc;
					if (!FindSpot (trial, w, h, CanRotate (*st), fi, rot, sc))
						continue;
					double area = 0;
					for (size_t j = k; j < idx.size (); ++j) {
						if (placed[j] || (j != k && pieces[idx[j]].whole))
							continue;
						double ww, hh;
						PieceInSheetAxes (pieces[idx[j]], ww, hh);
						int f2; bool r2; double s2;
						if (FindSpot (trial, ww, hh, CanRotate (*st), f2, r2, s2)) {
							double px, py; int c;
							Place (trial, f2, r2 ? hh : ww, r2 ? ww : hh, P.kerf, px, py, c);
							area += ww * hh;
						}
					}
					const double fill = area / (trial.W * trial.H);
					if (fill > bestFill + 1e-9 || (std::fabs (fill - bestFill) <= 1e-9 && bestSt && st->W * st->H < bestSt->W * bestSt->H)) {
						bestFill = fill; bestSt = st;
					}
				}
				if (!bestSt) {
					out.warnings.push_back ("Деталь " + pc.panelId + " (" + Fmt (pc.w, 0) + "×" + Fmt (pc.h, 0) +
											" мм) не вміщується в жоден доступний формат або вичерпано кількість");
					out.feasible = false;
					continue;
				}
				open.push_back (NewSheet (*bestSt, P, ++sheetCounter, false, ""));
				openStock.push_back (bestSt);
				usedNew[bestSt->sku]++;
				bestSheet = (int) open.size () - 1;
				int fi; bool rot; double sc;
				FindSpot (open[bestSheet], w, h, CanRotate (*bestSt), fi, rot, sc);
				bestFree = fi; bestRot = rot;
			}

			Sheet& s = open[bestSheet];
			double px, py; int c;
			Place (s, bestFree, bestRot ? h : w, bestRot ? w : h, P.kerf, px, py, c);
			pc.sheetId = s.sheetId; pc.sx = px; pc.sy = py; pc.rotated = bestRot; pc.cutCount = c;
			if (!s.pieceIdx.empty ())
				pc.offcutParent = s.sheetId;          // деталь із залишку вже розпочатої плити
			s.pieceIdx.push_back (idx[k]);
			placed[k] = true;
		}
		for (Sheet& s : open)
			out.sheets.push_back (std::move (s));
	}

	// залишки
	int oc = 0;
	for (Sheet& s : out.sheets) {
		for (const FreeRect& f : s.free) {
			Offcut o;
			o.id = "OC-" + std::to_string (++oc);
			o.sheetId = s.sheetId; o.sku = s.sku;
			o.x = f.x; o.y = f.y; o.w = f.w; o.h = f.h;
			const double a = std::min (f.w, f.h), b = std::max (f.w, f.h);
			o.reusable = a >= std::min (P.minOffcutW, P.minOffcutH) - EPS && b >= std::max (P.minOffcutW, P.minOffcutH) - EPS;
			out.offcuts.push_back (o);
		}
	}
	// кількість плит за SKU
	for (const auto& [sku, n] : usedNew) {
		const StockItem* st = FindSku (cat, sku);
		if (st && st->availableQty && n > *st->availableQty) {
			out.feasible = false;
			out.warnings.push_back ("SKU " + sku + ": потрібно " + std::to_string (n) + " шт., доступно " + std::to_string (*st->availableQty));
		}
	}
}

} // namespace fo
