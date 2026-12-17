// Звіти: фасад і карти розкрою (SVG, DXF), відомості (CSV), зведення (HTML).
#include "fo/FacadeOptimizer.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

namespace fo {

namespace fs = std::filesystem;

namespace {

std::string Esc (const std::string& s)
{
	std::string o;
	for (char c : s) {
		switch (c) {
			case '&': o += "&amp;"; break;
			case '<': o += "&lt;"; break;
			case '>': o += "&gt;"; break;
			case '"': o += "&quot;"; break;
			default: o += c;
		}
	}
	return o;
}

std::string Dec (double v, int d = 2)   // десяткова кома для CSV (Excel, укр. локаль)
{
	std::string s = Fmt (v, d);
	std::replace (s.begin (), s.end (), '.', ',');
	return s;
}

const char* PieceColor (const Piece& p)
{
	if (p.sheetId.empty ()) return "#e53935";      // не розміщено
	if (p.narrow) return "#ff7043";
	if (!p.rect) return "#ab47bc";
	if (p.whole && p.cutCount == 0) return "#66bb6a";
	if (!p.offcutParent.empty ()) return "#42a5f5";
	if (p.cutCount <= 1) return "#d4e157";
	return "#ffca28";
}

std::string PathD (const Ring& r, double ox, double oy, double sc, double hgt)
{
	std::ostringstream s;
	for (size_t i = 0; i < r.size (); ++i)
		s << (i ? "L" : "M") << Fmt ((r[i].x - ox) * sc, 2) << " " << Fmt (hgt - (r[i].y - oy) * sc, 2);
	s << "Z";
	return s.str ();
}

std::string FaceSvg (const Face& f, const Variant& v)
{
	double minU = 1e300, minV = 1e300, maxU = -1e300, maxV = -1e300;
	for (const PolygonWithHoles& r : f.regions) {
		double a, b, c, d; Bounds (r, a, b, c, d);
		minU = std::min (minU, a); minV = std::min (minV, b); maxU = std::max (maxU, c); maxV = std::max (maxV, d);
	}
	const double sc = std::min (1.0, 1400.0 / std::max (1.0, maxU - minU)) * 0.5;
	const double W = (maxU - minU) * sc + 40, H = (maxV - minV) * sc + 40;
	std::ostringstream s;
	s << "<svg xmlns='http://www.w3.org/2000/svg' viewBox='-20 -20 " << Fmt (W, 0) << " " << Fmt (H, 0) << "' width='" << Fmt (W, 0) << "' height='" << Fmt (H, 0) << "' font-family='Arial'>\n";
	for (const PolygonWithHoles& r : f.regions) {
		std::string d = PathD (r.outer, minU, minV, sc, H - 40);
		for (const Ring& h : r.holes) d += PathD (h, minU, minV, sc, H - 40);
		s << "<path d='" << d << "' fill='#f5f5f5' fill-rule='evenodd' stroke='#333' stroke-width='1.2'/>\n";
	}
	for (const Piece& p : v.pieces) {
		if (p.faceId != f.id) continue;
		std::string d = PathD (p.poly.outer, minU, minV, sc, H - 40);
		for (const Ring& h : p.poly.holes) d += PathD (h, minU, minV, sc, H - 40);
		s << "<path d='" << d << "' fill='" << PieceColor (p) << "' fill-rule='evenodd' stroke='#555' stroke-width='0.5'><title>"
		  << Esc (p.panelId) << " " << Fmt (p.w, 0) << "×" << Fmt (p.h, 0) << " мм; " << Esc (p.sheetId) << "</title></path>\n";
		if (p.w * sc > 28 && p.h * sc > 10) {
			const double cx = (p.minU + p.w / 2 - minU) * sc, cy = H - 40 - (p.minV + p.h / 2 - minV) * sc;
			std::string lbl = "R" + std::to_string (p.row) + "C" + std::to_string (p.col);
			s << "<text x='" << Fmt (cx, 1) << "' y='" << Fmt (cy, 1) << "' font-size='" << Fmt (std::min (9.0, p.w * sc / 4), 1) << "' text-anchor='middle'>" << lbl << "</text>\n";
		}
	}
	s << "</svg>\n";
	return s.str ();
}

std::string SheetsSvg (const Variant& v, double maxWidth = 1400)
{
	if (v.sheets.empty ()) return "<p>Немає плит</p>";
	double maxH = 0;
	for (const Sheet& s : v.sheets) maxH = std::max (maxH, s.H);
	const double sc = 160.0 / maxH;           // висота плити на схемі ≈ 160 px
	const double gap = 18;
	std::ostringstream body;
	double x = 0, y = 0, rowH = 0, totalW = 0;
	int sheetNo = 0;
	std::map<std::string, std::vector<const Offcut*>> ocBySheet;
	for (const Offcut& o : v.offcuts) ocBySheet[o.sheetId].push_back (&o);
	for (const Sheet& sh : v.sheets) {
		const double w = sh.W * sc, h = sh.H * sc;
		if (x + w > maxWidth) { x = 0; y += rowH + gap + 14; rowH = 0; }
		body << "<g transform='translate(" << Fmt (x, 1) << "," << Fmt (y + 12, 1) << ")'>\n";
		body << "<text x='0' y='-3' font-size='8'>" << (++sheetNo) << (sh.fromInventory ? " (склад)" : "") << "</text>\n";
		body << "<rect x='0' y='0' width='" << Fmt (w, 1) << "' height='" << Fmt (h, 1) << "' fill='#bdbdbd' stroke='#333' stroke-width='0.8'/>\n";
		for (const Offcut* o : ocBySheet[sh.sheetId])
			body << "<rect x='" << Fmt (o->x * sc, 2) << "' y='" << Fmt (h - (o->y + o->h) * sc, 2) << "' width='" << Fmt (o->w * sc, 2)
				 << "' height='" << Fmt (o->h * sc, 2) << "' fill='" << (o->reusable ? "#a5d6a7" : "#e0e0e0") << "' stroke='#777' stroke-width='0.3'><title>"
				 << Esc (o->id) << (o->reusable ? " придатний" : " відходи") << " " << Fmt (o->w, 0) << "×" << Fmt (o->h, 0) << "</title></rect>\n";
		for (int i : sh.pieceIdx) {
			const Piece& p = v.pieces[i];
			double pw = p.orientation == Orientation::Vertical ? p.w : p.h;
			double ph = p.orientation == Orientation::Vertical ? p.h : p.w;
			if (p.rotated) std::swap (pw, ph);
			body << "<rect x='" << Fmt (p.sx * sc, 2) << "' y='" << Fmt (h - (p.sy + ph) * sc, 2) << "' width='" << Fmt (pw * sc, 2)
				 << "' height='" << Fmt (ph * sc, 2) << "' fill='" << PieceColor (p) << "' stroke='#333' stroke-width='0.4'><title>"
				 << Esc (p.panelId) << " " << Fmt (pw, 0) << "×" << Fmt (ph, 0) << "</title></rect>\n";
		}
		body << "</g>\n";
		x += w + gap;
		rowH = std::max (rowH, h);
		totalW = std::max (totalW, x);
	}
	std::ostringstream s;
	s << "<svg xmlns='http://www.w3.org/2000/svg' width='" << Fmt (totalW, 0) << "' height='" << Fmt (y + rowH + 30, 0) << "' font-family='Arial'>\n"
	  << body.str () << "</svg>\n";
	return s.str ();
}

// --- мінімальний DXF (R12): LWPOLYLINE не підтримується в R12, тому POLYLINE/VERTEX ---
struct Dxf {
	std::ostringstream o;
	Dxf () { o << "0\nSECTION\n2\nENTITIES\n"; }
	void Poly (const std::string& layer, const std::vector<Vec2>& pts)
	{
		o << "0\nPOLYLINE\n8\n" << layer << "\n66\n1\n70\n1\n";
		for (const Vec2& p : pts) o << "0\nVERTEX\n8\n" << layer << "\n10\n" << Fmt (p.x, 3) << "\n20\n" << Fmt (p.y, 3) << "\n";
		o << "0\nSEQEND\n";
	}
	void Rect (const std::string& layer, double x, double y, double w, double h)
	{
		Poly (layer, { { x, y }, { x + w, y }, { x + w, y + h }, { x, y + h } });
	}
	void Text (const std::string& layer, double x, double y, double ht, const std::string& t)
	{
		o << "0\nTEXT\n8\n" << layer << "\n10\n" << Fmt (x, 3) << "\n20\n" << Fmt (y, 3) << "\n40\n" << Fmt (ht, 2) << "\n1\n" << t << "\n";
	}
	std::string Str () { return o.str () + "0\nENDSEC\n0\nEOF\n"; }
};

void WriteFile (const fs::path& p, const std::string& s, bool bom = false)
{
	std::ofstream f (p, std::ios::binary);
	if (bom) f << "\xEF\xBB\xBF";
	f << s;
}

std::string Safe (std::string s)
{
	for (char& c : s)
		if (!(isalnum ((unsigned char) c) || c == '-' || c == '_' || c == '.')) c = '_';
	return s;
}

} // namespace

void WriteReports (const Result& r, const std::vector<Face>& faces, const std::vector<StockItem>& catalog,
				   const LayoutParams& p, const std::string& outDir)
{
	fs::create_directories (outDir);
	const fs::path dir (outDir);

	// порівняння варіантів
	std::ostringstream cmp;
	cmp << "Варіант;Формат;Орієнтація;Старт u, мм;Старт v, мм;Допустимий;Нові плити, шт.;Нижня межа закупівлі, м²;A_new, м²;A_installed, м²;A_reusable, м²;A_scrap, м²;"
		   "Невикористано, м²;Невикористано, %;Незворотні відходи, %;Деталей;Цілих плит;Різів;Унікальних розмірів;Непридатних обрізків, шт.;Вартість\n";
	for (const Variant& v : r.variants) {
		const Metrics& m = v.m;
		cmp << v.name << ";" << v.sku << ";" << OrientationName (v.orientation) << ";" << Dec (v.offU, 0) << ";" << Dec (v.offV, 0) << ";"
			<< (v.feasible ? "так" : "ні") << ";" << m.sheetsNew << ";" << Dec (m.lowerBoundArea, 3) << ";" << Dec (m.A_new, 3) << ";" << Dec (m.A_installed, 3) << ";"
			<< Dec (m.A_reusable, 3) << ";" << Dec (m.A_scrap, 3) << ";" << Dec (m.A_reusable + m.A_scrap, 3) << ";" << Dec (m.unusedPct (), 2) << ";"
			<< Dec (m.scrapPct (), 2) << ";" << m.pieces << ";" << m.wholeSheets << ";" << m.cuts << ";" << m.uniqueSizes << ";" << m.scrapPieces << ";"
			<< (m.cost ? Dec (*m.cost, 2) : std::string ("N/A")) << "\n";
	}
	WriteFile (dir / "variants.csv", cmp.str (), true);

	std::ostringstream html;
	html << "<!DOCTYPE html><html lang='uk'><head><meta charset='utf-8'><title>Facade Optimizer — звіт</title>"
			"<style>body{font-family:Arial,sans-serif;margin:24px;color:#222}table{border-collapse:collapse;font-size:13px;margin:8px 0 18px}"
			"td,th{border:1px solid #ccc;padding:4px 8px;text-align:right}th{background:#f0f0f0}td:first-child,th:first-child{text-align:left}"
			".warn{color:#b26a00}.leg span{display:inline-block;width:14px;height:10px;margin:0 4px 0 12px;border:1px solid #555}</style></head><body>";
	html << "<h1>Facade Optimizer — результат розрахунку</h1>";
	html << "<p>Оцінено варіантів: " << r.evaluated << ", час " << Fmt (r.seconds, 1) << " с. Результат — найкращий знайдений евристикою; глобальна оптимальність не доведена.</p>";
	for (const std::string& w : r.warnings) html << "<p class='warn'>⚠ " << Esc (w) << "</p>";
	html << "<table><tr><th>Варіант</th><th>Формат</th><th>Орієнтація</th><th>Плит нових</th><th>Нижня межа закупівлі, м²</th><th>A_new, м²</th><th>Змонтовано, м²</th>"
			"<th>Придатні залишки, м²</th><th>Відходи, м²</th><th>Невикористано, %</th><th>Відходи, %</th><th>Різів</th><th>Цілих плит</th><th>Вартість</th></tr>";
	for (const Variant& v : r.variants) {
		const Metrics& m = v.m;
		html << "<tr><td>" << Esc (v.name) << (v.feasible ? "" : " ⚠") << "</td><td>" << Esc (v.sku) << "</td><td>" << OrientationName (v.orientation) << "</td><td>"
			 << m.sheetsNew << "</td><td>" << Fmt (m.lowerBoundArea, 2) << "</td><td>" << Fmt (m.A_new, 2) << "</td><td>" << Fmt (m.A_installed, 2) << "</td><td>"
			 << Fmt (m.A_reusable, 2) << "</td><td>" << Fmt (m.A_scrap, 2) << "</td><td>" << Fmt (m.unusedPct (), 1) << "</td><td>" << Fmt (m.scrapPct (), 1)
			 << "</td><td>" << m.cuts << "</td><td>" << m.wholeSheets << "</td><td>" << (m.cost ? Fmt (*m.cost, 2) : "N/A") << "</td></tr>";
	}
	html << "</table><p class='leg'>Легенда:<span style='background:#66bb6a'></span>ціла плита<span style='background:#d4e157'></span>1 різ"
			"<span style='background:#ffca28'></span>кілька різів<span style='background:#42a5f5'></span>із залишку плити<span style='background:#ab47bc'></span>непрямокутна"
			"<span style='background:#ff7043'></span>вузька<span style='background:#a5d6a7'></span>придатний залишок<span style='background:#e0e0e0'></span>відходи</p>";

	for (size_t vi = 0; vi < r.variants.size (); ++vi) {
		const Variant& v = r.variants[vi];
		const std::string tag = "V" + std::to_string (vi + 1);
		html << "<h2>" << Esc (v.name) << " — " << Esc (v.sku) << ", " << OrientationName (v.orientation) << "</h2>";
		for (const std::string& w : v.warnings) html << "<p class='warn'>⚠ " << Esc (w) << "</p>";

		Dxf facade, cutmap;
		double fx = 0;
		for (const Face& f : faces) {
			const std::string svg = FaceSvg (f, v);
			WriteFile (dir / (tag + "_facade_" + Safe (f.id) + ".svg"), svg);
			html << "<h3>Грань " << Esc (f.id) << "</h3>" << svg;
			double minU = 1e300, minV = 1e300, maxU = -1e300;
			for (const PolygonWithHoles& rg : f.regions) {
				double a, b, c, d; Bounds (rg, a, b, c, d);
				minU = std::min (minU, a); minV = std::min (minV, b); maxU = std::max (maxU, c);
			}
			auto shift = [&] (Ring rg) { for (Vec2& q : rg) { q.x += fx - minU; q.y -= minV; } return rg; };
			for (const PolygonWithHoles& rg : f.regions) {
				facade.Poly ("FO_FACE", shift (rg.outer));
				for (const Ring& h : rg.holes) facade.Poly ("FO_OPENING", shift (h));
			}
			for (const Piece& pc : v.pieces) {
				if (pc.faceId != f.id) continue;
				facade.Poly ("FO_PANEL", shift (pc.poly.outer));
				facade.Text ("FO_MARK", pc.minU + fx - minU + 20, pc.minV - minV + 20, 40, pc.panelId);
			}
			facade.Text ("FO_MARK", fx, -300, 120, "Face " + f.id);
			fx += (maxU - minU) + 2000;
		}
		WriteFile (dir / (tag + "_facade.dxf"), facade.Str ());

		const std::string ss = SheetsSvg (v);
		WriteFile (dir / (tag + "_cutmaps.svg"), ss);
		html << "<h3>Карти розкрою (" << v.sheets.size () << " плит)</h3>" << ss;

		std::map<std::string, std::vector<const Offcut*>> ocBySheet;
		for (const Offcut& o : v.offcuts) ocBySheet[o.sheetId].push_back (&o);
		double cx = 0;
		for (const Sheet& sh : v.sheets) {
			cutmap.Rect ("FO_SHEET", cx, 0, sh.W, sh.H);
			cutmap.Text ("FO_MARK", cx, sh.H + 60, 60, sh.sheetId + " " + sh.sku);
			for (int i : sh.pieceIdx) {
				const Piece& pc = v.pieces[i];
				double pw = pc.orientation == Orientation::Vertical ? pc.w : pc.h;
				double ph = pc.orientation == Orientation::Vertical ? pc.h : pc.w;
				if (pc.rotated) std::swap (pw, ph);
				cutmap.Rect ("FO_PIECE", cx + pc.sx, pc.sy, pw, ph);
				cutmap.Text ("FO_MARK", cx + pc.sx + 20, pc.sy + 20, 40, pc.panelId);
			}
			for (const Offcut* o : ocBySheet[sh.sheetId])
				cutmap.Rect (o->reusable ? "FO_OFFCUT_REUSE" : "FO_SCRAP", cx + o->x, o->y, o->w, o->h);
			cx += sh.W + 300;
		}
		WriteFile (dir / (tag + "_cutmaps.dxf"), cutmap.Str ());

		// відомість закупівлі
		std::ostringstream pur;
		pur << "SKU;Виробник;Колекція;Колір;Формат, мм;Статус наявності;Підтверджено;Плит, шт.;Площа, м²;Ціна за од.;Од.;Сума;Примітка\n";
		for (const auto& [sku, n] : v.m.sheetsBySku) {
			const StockItem* st = FindSku (catalog, sku);
			double area = 0;
			for (const Sheet& sh : v.sheets) if (sh.sku == sku && !sh.fromInventory) area += sh.W * sh.H * 1e-6;
			std::string price = "N/A", sum = "N/A";
			if (st && st->unitPrice) {
				price = Dec (*st->unitPrice, 2);
				if (st->priceUnit == "м²") sum = Dec (*st->unitPrice * area, 2);
				else if (st->priceUnit == "шт." || st->priceUnit.empty ()) sum = Dec (*st->unitPrice * n, 2);
			}
			pur << sku << ";" << (st ? st->manufacturer : "") << ";" << (st ? st->collection : "") << ";" << (st ? st->color : "") << ";"
				<< (st ? Fmt (st->W, 0) + "×" + Fmt (st->H, 0) + "×" + Dec (st->T, 1) : "") << ";" << (st ? st->availability : "unknown") << ";"
				<< (st && st->confirmed () ? "так" : "НІ — попередній сценарій") << ";" << n << ";" << Dec (area, 3) << ";" << price << ";"
				<< (st ? st->priceUnit : "") << ";" << sum << ";" << (st && st->packMultiple ? "кратність " + std::to_string (*st->packMultiple) + "; округлення упаковками рахувати окремо" : "") << "\n";
		}
		WriteFile (dir / (tag + "_purchase.csv"), pur.str (), true);

		std::ostringstream pan;
		pan << "Panel_ID;Face_ID;Zone_ID;Source_GUID;SKU;net_W_mm;net_H_mm;net_area_m2;shape;whole;cut_count;sheet_ID;sheet_x_mm;sheet_y_mm;rotated;offcut_parent_ID;row;col\n";
		std::map<std::string, const Face*> fmap;
		for (const Face& f : faces) fmap[f.id] = &f;
		for (const Piece& pc : v.pieces) {
			const Face* f = fmap.count (pc.faceId) ? fmap[pc.faceId] : nullptr;
			std::string guids;
			if (f) for (size_t k = 0; k < f->sourceGuids.size (); ++k) guids += (k ? "," : "") + f->sourceGuids[k];
			pan << pc.panelId << ";" << pc.faceId << ";" << (f ? f->zoneId : "") << ";" << guids << ";" << pc.sku << ";" << Dec (pc.w, 1) << ";" << Dec (pc.h, 1) << ";"
				<< Dec (pc.netArea * 1e-6, 4) << ";" << (pc.rect ? "rect" : "polygon") << ";" << (pc.whole ? "так" : "ні") << ";" << pc.cutCount << ";" << pc.sheetId << ";"
				<< Dec (pc.sx, 1) << ";" << Dec (pc.sy, 1) << ";" << (pc.rotated ? "так" : "ні") << ";" << pc.offcutParent << ";" << pc.row << ";" << pc.col << "\n";
		}
		WriteFile (dir / (tag + "_panels.csv"), pan.str (), true);

		std::ostringstream oc;
		oc << "Offcut_ID;Sheet_ID;SKU;W_mm;H_mm;Площа, м²;Статус\n";
		for (const Offcut& o : v.offcuts)
			oc << o.id << ";" << o.sheetId << ";" << o.sku << ";" << Dec (o.w, 1) << ";" << Dec (o.h, 1) << ";" << Dec (o.w * o.h * 1e-6, 4) << ";"
			   << (o.reusable ? "придатний до повторного використання" : "відходи") << "\n";
		WriteFile (dir / (tag + "_offcuts.csv"), oc.str (), true);
	}
	html << "<p style='color:#666;font-size:12px'>Розрахунок не замінює розрахунок підсистеми, вітрових навантажень, вузлів і погодження виробника/монтажника. "
			"Позиції каталогу без підтвердження наявності — попередній сценарій.</p></body></html>";
	WriteFile (dir / "report.html", html.str ());
	(void) p;
}

} // namespace fo
