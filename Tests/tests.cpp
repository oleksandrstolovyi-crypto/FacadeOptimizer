// Тести ядра Facade Optimizer (без зовнішніх фреймворків).
#include "fo/FacadeOptimizer.hpp"

#include <cmath>
#include <cstdio>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <set>
#include <string>

using namespace fo;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond) do { if (cond) ++g_pass; else { ++g_fail; std::cerr << "  FAIL " << __LINE__ << ": " #cond "\n"; } } while (0)
#define NEAR(a, b, tol) do { double _a = (a), _b = (b); if (std::fabs (_a - _b) <= (tol)) ++g_pass; else { ++g_fail; std::cerr << "  FAIL " << __LINE__ << ": " #a " = " << _a << ", очікувалось " << _b << "\n"; } } while (0)

static StockItem Stock (const std::string& sku, double W, double H, bool rot = false)
{
	StockItem s;
	s.sku = sku; s.manufacturer = "TEST"; s.collection = "SYNTH"; s.color = "Grey"; s.T = 6;
	s.W = W; s.H = H; s.materialGroup = "porcelain";
	if (rot) s.allowedRotations = { 0, 90 };
	return s;
}

static Face RectFace (const std::string& id, double w, double h, std::vector<Ring> holes = {})
{
	Face f;
	f.id = id; f.origin = { 0, 0, 0 }; f.U = { 1, 0, 0 }; f.V = { 0, 0, 1 }; f.N = { 0, -1, 0 };
	PolygonWithHoles p;
	p.outer = { { 0, 0 }, { w, 0 }, { w, h }, { 0, h } };
	p.holes = holes;
	f.regions = UnionRegions ({ p });
	return f;
}

static Piece MkPiece (const std::string& id, const std::string& face, const std::string& sku, double w, double h)
{
	Piece p;
	p.panelId = id; p.faceId = face; p.sku = sku; p.w = w; p.h = h; p.netArea = w * h;
	p.poly.outer = { { 0, 0 }, { w, 0 }, { w, h }, { 0, h } };
	return p;
}

// Перевірка розкрою: деталь у межах плити, без накладань, кожна використана рівно один раз.
static void CheckPacking (const Variant& v)
{
	std::map<std::string, const Sheet*> sheets;
	for (const Sheet& s : v.sheets) sheets[s.sheetId] = &s;
	std::set<int> used;
	for (const Sheet& s : v.sheets) {
		struct R { double x, y, w, h; };
		std::vector<R> rs;
		for (int i : s.pieceIdx) {
			CHECK (used.insert (i).second);
			const Piece& p = v.pieces[i];
			double w = p.orientation == Orientation::Vertical ? p.w : p.h, h = p.orientation == Orientation::Vertical ? p.h : p.w;
			if (p.rotated) std::swap (w, h);
			CHECK (p.sx >= -1e-6 && p.sy >= -1e-6 && p.sx + w <= s.W + 1e-6 && p.sy + h <= s.H + 1e-6);
			for (const R& q : rs)
				CHECK (p.sx + w <= q.x + 1e-6 || q.x + q.w <= p.sx + 1e-6 || p.sy + h <= q.y + 1e-6 || q.y + q.h <= p.sy + 1e-6);
			rs.push_back ({ p.sx, p.sy, w, h });
		}
	}
	for (size_t i = 0; i < v.pieces.size (); ++i)
		if (!v.pieces[i].sheetId.empty ()) CHECK (used.count ((int) i) == 1);
	CHECK (v.m.balanceError () < 1e-6);
}

static void TestSyntheticCut ()
{
	std::cerr << "Синтетичний розкрій 1000×3000 → 2300 + 600, пропил 5\n";
	std::vector<StockItem> cat { Stock ("P3000", 1000, 3000) };
	LayoutParams P; P.kerf = 5; P.edgeTrim = 0; P.minOffcutW = 100; P.minOffcutH = 100; P.skus = { "P3000" };
	{
		std::vector<Piece> pcs { MkPiece ("A", "F1", "P3000", 1000, 2300), MkPiece ("B", "F2", "P3000", 1000, 600) };
		Variant v; v.pieces = pcs;
		CutInput in { &v.pieces, &cat, nullptr, &P, {} };
		Cut (in, v);
		ComputeMetrics (v, cat, P);
		CHECK (v.m.sheetsNew == 1);
		NEAR (v.m.A_new, 3.0, 1e-9);
		NEAR (v.m.A_installed, 2.9, 1e-9);
		NEAR (v.m.A_reusable, 0.0, 1e-9);
		NEAR (v.m.A_scrap, 0.10, 1e-9);           // пропили 0,01 + залишок 1000×90 = 0,09
		NEAR (v.m.unusedPct (), 3.3333, 1e-3);
		CHECK (v.m.cuts == 2);
		CheckPacking (v);
	}
	{
		P.sharedPool = false;                     // окрема закупівля для кожної грані
		std::vector<Piece> pcs { MkPiece ("A", "F1", "P3000", 1000, 2300), MkPiece ("B", "F2", "P3000", 1000, 600) };
		Variant v; v.pieces = pcs;
		CutInput in { &v.pieces, &cat, nullptr, &P, {} };
		Cut (in, v);
		ComputeMetrics (v, cat, P);
		CHECK (v.m.sheetsNew == 2);
		NEAR (v.m.A_reusable + v.m.A_scrap, 3.10, 1e-9);
		NEAR (v.m.unusedPct (), 51.6667, 1e-3);
		CheckPacking (v);
	}
}

static void TestWholeWall ()
{
	std::cerr << "Прямокутна стіна без отворів: цілі плити, шви 8 мм\n";
	std::vector<StockItem> cat { Stock ("P3000", 1000, 3000) };
	LayoutParams P; P.seamU = 8; P.seamV = 8; P.kerf = 4; P.skus = { "P3000" };
	std::vector<Face> faces { RectFace ("W1", 3016, 3000) };
	auto R = Optimize (faces, cat, {}, P);
	CHECK (!R.variants.empty ());
	const Variant& v = R.variants[0];
	CHECK (v.m.sheetsNew == 3);
	CHECK (v.m.wholeSheets == 3);
	CHECK (v.m.cuts == 0);
	NEAR (v.m.A_reusable + v.m.A_scrap, 0.0, 1e-9);
	NEAR (v.m.A_installed + 2 * 8 * 3000 * 1e-6, 3.016 * 3.0, 1e-6);   // панелі + шви = грань
	CheckPacking (v);
}

static void TestOpenings ()
{
	std::cerr << "Стіна з вікном і дверима: жодної деталі в прорізах\n";
	std::vector<StockItem> cat { Stock ("P3000", 1000, 3000), Stock ("P1000", 1000, 1000) };
	LayoutParams P; P.seamU = 8; P.seamV = 8; P.kerf = 4; P.skus = { "P3000", "P1000" }; P.allowNarrowPieces = true;
	Ring win { { 1200, 900 }, { 1200, 2400 }, { 2700, 2400 }, { 2700, 900 } };
	Ring door { { 4300, 0 }, { 4300, 2200 }, { 5200, 2200 }, { 5200, 0 } };
	std::vector<Face> faces { RectFace ("W2", 6000, 3000, { win, door }) };
	auto R = Optimize (faces, cat, {}, P);
	CHECK (!R.variants.empty ());
	for (const Variant& v : R.variants) {
		double holeOverlap = 0;
		for (const Piece& p : v.pieces) {
			for (const Ring& h : { win, door }) {
				double a, b, c, d;
				PolygonWithHoles hp; hp.outer = h;
				Bounds (hp, a, b, c, d);
				for (const auto& q : ClipRect ({ p.poly }, a + 0.01, b + 0.01, c - 0.01, d - 0.01))
					holeOverlap += PolyArea (q);
			}
		}
		NEAR (holeOverlap, 0.0, 1.0);
		const double faceNet = (6000.0 * 3000 - 1500.0 * 1500 - 900.0 * 2200) * 1e-6;
		CHECK (v.m.A_installed <= faceNet + 1e-6);
		CHECK (v.m.A_installed > faceNet * 0.97);   // шви займають < 3 %
		CheckPacking (v);
	}
}

static void TestNoLShapes ()
{
	std::cerr << "Г-подібні деталі розбиваються на прямокутні зі швом\n";
	std::vector<StockItem> cat { Stock ("P3000", 1000, 3000) };
	LayoutParams P; P.seamU = 8; P.seamV = 8; P.skus = { "P3000" }; P.allowNarrowPieces = true; P.allowNonRect = false;
	P.orientations = { Orientation::Horizontal };
	Ring win { { 500, 600 }, { 500, 2100 }, { 2000, 2100 }, { 2000, 600 } };
	auto R = Optimize ({ RectFace ("W5", 4000, 3000, { win }) }, cat, {}, P);
	CHECK (!R.variants.empty ());
	for (const Piece& p : R.variants[0].pieces) CHECK (p.rect);
	CHECK (R.variants[0].m.nonRectPieces == 0);
	P.allowNonRect = true;
	auto R2 = Optimize ({ RectFace ("W5", 4000, 3000, { win }) }, cat, {}, P);
	int nonRect = 0;
	for (const Variant& v : R2.variants) nonRect += v.m.nonRectPieces;
	CHECK (nonRect > 0);                           // з дозволом — Г-подібні з'являються
}

static void TestLockedSeams ()
{
	std::cerr << "Заблокований горизонтальний шов на рівні поверху\n";
	std::vector<StockItem> cat { Stock ("P3000", 1000, 3000) };
	LayoutParams P; P.seamU = 8; P.seamV = 10; P.skus = { "P3000" }; P.allowNarrowPieces = true;
	Face f = RectFace ("W3", 2008, 6200);
	f.lockedSeamsV = { 3100 };
	auto R = Optimize ({ f }, cat, {}, P);
	CHECK (!R.variants.empty ());
	for (const Piece& p : R.variants[0].pieces)
		CHECK (p.minV + p.h <= 3095 + 1e-6 || p.minV >= 3105 - 1e-6);
}

static void TestRotationAndAvailability ()
{
	std::cerr << "Заборона повороту, вичерпана кількість\n";
	std::vector<StockItem> cat { Stock ("P1200", 600, 1200) };
	LayoutParams P; P.kerf = 4; P.skus = { "P1200" };
	{   // деталь 1100×500 у плиті 600×1200 без повороту вміщується лише вертикально
		std::vector<Piece> pcs { MkPiece ("A", "F", "P1200", 500, 1100) };
		Variant v; v.pieces = pcs;
		CutInput in { &v.pieces, &cat, nullptr, &P, {} };
		Cut (in, v);
		CHECK (v.pieces[0].sheetId != "" && !v.pieces[0].rotated);
	}
	{   // деталь 1100×500 (повернута) не вміщується без дозволу повороту
		std::vector<Piece> pcs { MkPiece ("A", "F", "P1200", 1100, 500) };
		Variant v; v.pieces = pcs;
		CutInput in { &v.pieces, &cat, nullptr, &P, {} };
		Cut (in, v);
		CHECK (v.pieces[0].sheetId.empty ());
		CHECK (!v.feasible);
	}
	{   // з дозволом повороту — вміщується
		cat[0].allowedRotations = { 0, 90 };
		std::vector<Piece> pcs { MkPiece ("A", "F", "P1200", 1100, 500) };
		Variant v; v.pieces = pcs;
		CutInput in { &v.pieces, &cat, nullptr, &P, {} };
		Cut (in, v);
		CHECK (!v.pieces[0].sheetId.empty () && v.pieces[0].rotated);
	}
	{   // доступно лише 1 плиту, потрібно 2
		cat[0].allowedRotations = { 0 };
		cat[0].availableQty = 1;
		std::vector<Piece> pcs { MkPiece ("A", "F", "P1200", 600, 1200), MkPiece ("B", "F", "P1200", 600, 1200) };
		pcs[0].whole = pcs[1].whole = true;
		Variant v; v.pieces = pcs;
		CutInput in { &v.pieces, &cat, nullptr, &P, {} };
		Cut (in, v);
		CHECK (!v.feasible);
	}
}

static void TestInventoryAndMixed ()
{
	std::cerr << "Склад заготовок і змішані формати однієї серії\n";
	std::vector<StockItem> cat { Stock ("P3000", 1000, 3000), Stock ("P1000", 1000, 1000) };
	LayoutParams P; P.kerf = 4; P.skus = { "P3000", "P1000" };
	std::vector<InventoryItem> inv { { "INV1", "P3000", "B1", 1000, 1500, 1 } };
	std::vector<Piece> pcs { MkPiece ("A", "F", "P3000", 1000, 1400), MkPiece ("B", "F", "P3000", 1000, 900) };
	Variant v; v.pieces = pcs;
	CutInput in { &v.pieces, &cat, &inv, &P, {} };
	Cut (in, v);
	ComputeMetrics (v, cat, P);
	CHECK (v.m.sheetsInventory == 1);
	CHECK (v.m.sheetsBySku.count ("P1000") == 1);      // 900 мм — з плити 1000×1000, не з 3000
	CHECK (v.m.sheetsBySku.count ("P3000") == 0);
	CheckPacking (v);
}

static void TestCatalogNulls ()
{
	std::cerr << "Каталог із невідомими полями\n";
	const char* path = "test_catalog.json";
	std::ofstream (path) << R"({"items":[{"sku":"X1","nominal_W":1000,"nominal_H":3000,"actual_W":null,"actual_H":null,
		"unit_price":null,"availability":"unknown","available_quantity":null,"facade_use_verified":null},
		{"sku":"X2","nominal_W":null,"nominal_H":null}]})";
	std::vector<std::string> w;
	auto cat = LoadCatalog (path, &w);
	CHECK (cat.size () == 2);
	CHECK (!cat[0].unitPrice.has_value ());
	CHECK (!cat[0].availableQty.has_value ());
	CHECK (!cat[0].confirmed ());
	CHECK (cat[0].W == 1000 && cat[0].H == 3000);
	CHECK (w.size () >= 2);
	std::remove (path);
}

static void TestEmpty ()
{
	std::cerr << "Порожні дані\n";
	LayoutParams P;
	auto R = Optimize ({}, {}, {}, P);
	CHECK (R.variants.empty () && !R.warnings.empty ());
	Metrics m;
	CHECK (std::isnan (m.unusedPct ()));                  // N/A, а не ділення на нуль
}

int main ()
{
	TestSyntheticCut ();
	TestWholeWall ();
	TestOpenings ();
	TestNoLShapes ();
	TestLockedSeams ();
	TestRotationAndAvailability ();
	TestInventoryAndMixed ();
	TestCatalogNulls ();
	TestEmpty ();
	std::cerr << "Пройдено перевірок: " << g_pass << ", помилок: " << g_fail << "\n";
	return g_fail ? 1 : 0;
}
