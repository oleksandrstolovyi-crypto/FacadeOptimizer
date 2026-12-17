// fo_cli — консольний прототип Facade Optimizer.
// fo_cli --faces faces.json --catalog catalog.json --params params.json [--inventory inv.json] --out OUTDIR
#include "fo/FacadeOptimizer.hpp"

#include <cstring>
#include <iostream>
#include <string>

int main (int argc, char** argv)
{
	std::string faces, catalog, params, inventory, out = "fo_out";
	for (int i = 1; i < argc; ++i) {
		std::string a = argv[i];
		auto next = [&] () -> std::string { return i + 1 < argc ? argv[++i] : ""; };
		if (a == "--faces") faces = next ();
		else if (a == "--catalog") catalog = next ();
		else if (a == "--params") params = next ();
		else if (a == "--inventory") inventory = next ();
		else if (a == "--out") out = next ();
		else { std::cerr << "Невідомий аргумент: " << a << "\n"; return 2; }
	}
	if (faces.empty () || catalog.empty () || params.empty ()) {
		std::cerr << "Використання: fo_cli --faces faces.json --catalog catalog.json --params params.json [--inventory inv.json] --out DIR\n";
		return 2;
	}
	try {
		std::vector<std::string> warn;
		auto F = fo::LoadFaces (faces, &warn);
		std::vector<std::string> catWarn;
		auto C = fo::LoadCatalog (catalog, &catWarn);
		auto P = fo::LoadParams (params);
		auto I = fo::LoadInventory (inventory);
		for (const auto& w : catWarn)                  // лише попередження щодо вибраних SKU
			for (const auto& sku : P.skus)
				if (w.find ("SKU " + sku + ":") == 0) warn.push_back (w);
		int last = -1;
		auto R = fo::Optimize (F, C, I, P, [&] (int d, int t) {
			int pct = t ? d * 100 / t : 100;
			if (pct / 10 != last / 10) { std::cerr << "… " << pct << "%\n"; last = pct; }
			return true;
		});
		R.warnings.insert (R.warnings.begin (), warn.begin (), warn.end ());
		fo::WriteReports (R, F, C, P, out);
		fo::WriteResultJson (R, F, P, out + "/result.json");
		for (const auto& w : R.warnings) std::cerr << "⚠ " << w << "\n";
		for (const auto& v : R.variants) {
			const auto& m = v.m;
			std::cout << v.name << ": " << v.sku << " " << fo::OrientationName (v.orientation)
					  << " | плит " << m.sheetsNew
					  << " | A_new " << fo::Fmt (m.A_new, 2) << " м² (нижня межа " << fo::Fmt (m.lowerBoundArea, 2) << ") | змонтовано " << fo::Fmt (m.A_installed, 2)
					  << " | придатні залишки " << fo::Fmt (m.A_reusable, 2) << " | відходи " << fo::Fmt (m.A_scrap, 2)
					  << " | невикористано " << fo::Fmt (m.unusedPct (), 2) << " %"
					  << " | різів " << m.cuts << (v.feasible ? "" : " | ⚠ недопустимий") << "\n";
		}
		std::cout << "Оцінено варіантів: " << R.evaluated << ", " << fo::Fmt (R.seconds, 1) << " с. Звіти: " << out << "\n";
		return R.variants.empty () ? 1 : 0;
	} catch (const std::exception& e) {
		std::cerr << "Помилка: " << e.what () << "\n";
		return 1;
	}
}
