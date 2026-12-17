#include "FoDialog.hpp"

#include "nlohmann/json.hpp"

#include <algorithm>
#include <chrono>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace FoAC {

using json = nlohmann::json;

static GS::UniString U (const std::string& s) { return FromUtf8 (s); }

// ---------------------------------------------------------------- налаштування

static std::string SettingsPath () { return DocumentsFolder () + "\\settings.json"; }

void LoadSettings (DialogState& st)
{
	st.catalogPath = DocumentsFolder () + "\\catalog.json";
	std::ifstream f (SettingsPath ());
	if (!f) return;
	try {
		json j = json::parse (f);
		fo::LayoutParams& p = st.params;
		st.catalogPath = j.value ("catalog_path", st.catalogPath);
		p.seamU = j.value ("seam_u", p.seamU);
		p.seamV = j.value ("seam_v", p.seamV);
		p.kerf = j.value ("kerf", p.kerf);
		p.edgeTrim = j.value ("edge_trim", p.edgeTrim);
		p.minPieceW = p.minPieceH = j.value ("min_piece", p.minPieceW);
		p.minOffcutW = p.minOffcutH = j.value ("min_offcut", p.minOffcutW);
		p.timeLimitSec = j.value ("time_limit", p.timeLimitSec);
		p.sharedPool = j.value ("shared_pool", p.sharedPool);
		p.allowNonRect = j.value ("allow_non_rect", p.allowNonRect);
		p.allowNarrowPieces = j.value ("allow_narrow", p.allowNarrowPieces);
		p.objective = j.value ("objective", p.objective);
		if (j.contains ("skus")) p.skus = j["skus"].get<std::vector<std::string>> ();
		st.create.facadeOffsetMM = j.value ("facade_offset", st.create.facadeOffsetMM);
		st.create.panelThicknessMM = j.value ("thickness", st.create.panelThicknessMM);
		st.lockStoreys = j.value ("lock_storeys", st.lockStoreys);
		st.replacePrevious = j.value ("replace_previous", st.replacePrevious);
		const std::string o = j.value ("orientation", std::string ("vertical"));
		p.orientations.clear ();
		if (o == "vertical" || o == "both") p.orientations.push_back (fo::Orientation::Vertical);
		if (o == "horizontal" || o == "both") p.orientations.push_back (fo::Orientation::Horizontal);
	} catch (...) {}
}

void SaveSettings (const DialogState& st)
{
	const fo::LayoutParams& p = st.params;
	json j;
	j["catalog_path"] = st.catalogPath;
	j["seam_u"] = p.seamU; j["seam_v"] = p.seamV; j["kerf"] = p.kerf; j["edge_trim"] = p.edgeTrim;
	j["min_piece"] = p.minPieceW; j["min_offcut"] = p.minOffcutW; j["time_limit"] = p.timeLimitSec;
	j["shared_pool"] = p.sharedPool; j["allow_non_rect"] = p.allowNonRect; j["allow_narrow"] = p.allowNarrowPieces;
	j["objective"] = p.objective; j["skus"] = p.skus;
	j["facade_offset"] = st.create.facadeOffsetMM; j["thickness"] = st.create.panelThicknessMM;
	j["lock_storeys"] = st.lockStoreys; j["replace_previous"] = st.replacePrevious;
	const bool v = std::find (p.orientations.begin (), p.orientations.end (), fo::Orientation::Vertical) != p.orientations.end ();
	const bool h = std::find (p.orientations.begin (), p.orientations.end (), fo::Orientation::Horizontal) != p.orientations.end ();
	j["orientation"] = v && h ? "both" : (h ? "horizontal" : "vertical");
	std::ofstream (SettingsPath ()) << j.dump (1);
}

// ---------------------------------------------------------------- діалог

FacadeDialog::FacadeDialog (DialogState& state) :
	DG::ModalDialog (ACAPI_GetOwnResModule (), ID_ADDON_DLG, ACAPI_GetOwnResModule ()),
	st (state),
	createButton (GetReference (), CreateButtonId), closeButton (GetReference (), CloseButtonId),
	facesLabel (GetReference (), FacesLabelId), facesList (GetReference (), FacesListId),
	catalogLabel (GetReference (), CatalogLabelId), catalogPath (GetReference (), CatalogPathId), catalogLoad (GetReference (), CatalogLoadId),
	skuLabel (GetReference (), SkuLabelId), skuList (GetReference (), SkuListId),
	orientLabel (GetReference (), OrientLabelId), orientPopup (GetReference (), OrientPopupId),
	objLabel (GetReference (), ObjLabelId), objPopup (GetReference (), ObjPopupId),
	seamULabel (GetReference (), SeamULabelId), seamU (GetReference (), SeamUId),
	seamVLabel (GetReference (), SeamVLabelId), seamV (GetReference (), SeamVId),
	kerfLabel (GetReference (), KerfLabelId), kerf (GetReference (), KerfId),
	trimLabel (GetReference (), TrimLabelId), trim (GetReference (), TrimId),
	minPieceLabel (GetReference (), MinPieceLabelId), minPiece (GetReference (), MinPieceId),
	minOffcutLabel (GetReference (), MinOffcutLabelId), minOffcut (GetReference (), MinOffcutId),
	offsetLabel (GetReference (), OffsetLabelId), offset (GetReference (), OffsetId),
	thickLabel (GetReference (), ThickLabelId), thick (GetReference (), ThickId),
	timeLabel (GetReference (), TimeLabelId), timeLimit (GetReference (), TimeId),
	sharedPool (GetReference (), SharedPoolId), allowNonRect (GetReference (), AllowNonRectId),
	allowNarrow (GetReference (), AllowNarrowId), lockStoreys (GetReference (), LockStoreysId),
	calcButton (GetReference (), CalcButtonId), variantsList (GetReference (), VariantsListId),
	statusText (GetReference (), StatusTextId), reportsButton (GetReference (), ReportsButtonId),
	separator (GetReference (), SeparatorId), replacePrev (GetReference (), ReplaceId)
{
	SetTitle (U (std::string ("Facade Optimizer ") + ADDON_VERSION + " — розкладка та розкрій панелей"));
	AttachToAllItems (*this);
	Attach (*this);

	// грані
	facesList.SetTabFieldCount (7);
	const short fw[] = { 60, 220, 170, 80, 60, 80, 120 };
	const char* fh[] = { "Грань", "Елементи", "Поверхи", "Площа, м²", "Отвори", "Назовні", "Ширина×висота, м" };
	short x = 0;
	facesList.SetHeaderSynchronState (true);
	for (short i = 0; i < 7; ++i) {
		facesList.SetTabFieldProperties (i + 1, x, x + fw[i], DG::ListBox::Left, DG::ListBox::EndTruncate, true);
		facesList.SetHeaderItemText (i + 1, U (fh[i]));
		x += fw[i];
	}
	FillFaces ();

	// формати
	skuList.SetTabFieldCount (4);
	const short sw[] = { 170, 110, 60, 60 };
	const char* sh[] = { "Колекція / колір", "Формат, мм", "Товщ.", "Статус" };
	x = 0;
	skuList.SetHeaderSynchronState (true);
	for (short i = 0; i < 4; ++i) {
		skuList.SetTabFieldProperties (i + 1, x, x + sw[i], DG::ListBox::Left, DG::ListBox::EndTruncate, true);
		skuList.SetHeaderItemText (i + 1, U (sh[i]));
		x += sw[i];
	}

	// варіанти
	variantsList.SetTabFieldCount (9);
	const short vw[] = { 150, 190, 80, 60, 80, 80, 80, 60, 60 };
	const char* vh[] = { "Варіант", "Формат", "Орієнт.", "Плит", "Закуп., м²", "Невикор., %", "Відходи, %", "Різів", "Цілих" };
	x = 0;
	variantsList.SetHeaderSynchronState (true);
	for (short i = 0; i < 9; ++i) {
		variantsList.SetTabFieldProperties (i + 1, x, x + vw[i], DG::ListBox::Left, DG::ListBox::EndTruncate, true);
		variantsList.SetHeaderItemText (i + 1, U (vh[i]));
		x += vw[i];
	}

	orientPopup.AppendItem (); orientPopup.SetItemText (DG::PopUp::BottomItem, U ("Вертикальна (довга сторона вгору)"));
	orientPopup.AppendItem (); orientPopup.SetItemText (DG::PopUp::BottomItem, U ("Горизонтальна"));
	orientPopup.AppendItem (); orientPopup.SetItemText (DG::PopUp::BottomItem, U ("Обидві (перебір)"));
	const fo::LayoutParams& p = st.params;
	const bool hv = std::find (p.orientations.begin (), p.orientations.end (), fo::Orientation::Vertical) != p.orientations.end ();
	const bool hh = std::find (p.orientations.begin (), p.orientations.end (), fo::Orientation::Horizontal) != p.orientations.end ();
	orientPopup.SelectItem (hv && hh ? 3 : (hh ? 2 : 1));

	const char* objs[] = { "Мін. невикористаної площі", "Мін. вартості", "Мін. різів", "Макс. цілих плит" };
	const char* objKeys[] = { "min_unused", "min_cost", "min_cuts", "max_whole" };
	for (short i = 0; i < 4; ++i) {
		objPopup.AppendItem ();
		objPopup.SetItemText (DG::PopUp::BottomItem, U (objs[i]));
		if (p.objective == objKeys[i]) objPopup.SelectItem (i + 1);
	}

	seamU.SetValue (p.seamU); seamV.SetValue (p.seamV); kerf.SetValue (p.kerf); trim.SetValue (p.edgeTrim);
	minPiece.SetValue (p.minPieceW); minOffcut.SetValue (p.minOffcutW);
	offset.SetValue (st.create.facadeOffsetMM); thick.SetValue (st.create.panelThicknessMM);
	timeLimit.SetValue (p.timeLimitSec);
	sharedPool.SetState (p.sharedPool); allowNonRect.SetState (p.allowNonRect);
	allowNarrow.SetState (p.allowNarrowPieces); lockStoreys.SetState (st.lockStoreys);
	replacePrev.SetState (st.replacePrevious);
	catalogPath.SetText (U (st.catalogPath));

	LoadCatalog ();
	SetStatus ("Оберіть грані та 1–3 формати однієї серії, потім «Розрахувати варіанти». Результат — попередній, до підтвердження матеріалів.");
	UpdateButtons ();
}

FacadeDialog::~FacadeDialog ()
{
	Detach (*this);
	DetachFromAllItems (*this);
}

void FacadeDialog::SetStatus (const std::string& s)
{
	statusText.SetText (U (s));
}

void FacadeDialog::FillFaces ()
{
	facesList.DisableDraw ();
	facesList.DeleteItem (DG::ListBox::AllItems);
	for (const FaceCandidate& fc : st.faces) {
		facesList.InsertItem (DG::ListBox::BottomItem);
		const short r = facesList.GetItemCount ();
		double minU, minV, maxU, maxV;
		fo::Bounds (fc.face.regions.front (), minU, minV, maxU, maxV);
		facesList.SetTabItemText (r, 1, U (fc.face.id));
		facesList.SetTabItemText (r, 2, U (fc.elemSummary));
		facesList.SetTabItemText (r, 3, U (fc.face.storey));
		facesList.SetTabItemText (r, 4, U (fo::Fmt (fc.areaM2, 2)));
		facesList.SetTabItemText (r, 5, U (std::to_string (fc.holes)));
		facesList.SetTabItemText (r, 6, U (fc.outwardHint ? "так (підказка)" : "ні"));
		facesList.SetTabItemText (r, 7, U (fo::Fmt ((maxU - minU) / 1000, 2) + " × " + fo::Fmt ((maxV - minV) / 1000, 2)));
		if (fc.outwardHint)
			facesList.SelectItem (r);            // попередній вибір; архітектор підтверджує
	}
	facesList.EnableDraw ();
	facesList.Redraw ();
}

void FacadeDialog::LoadCatalog ()
{
	st.catalogPath = ToUtf8 (catalogPath.GetText ());
	std::vector<std::string> warn;
	try {
		st.catalog = fo::LoadCatalog (st.catalogPath, &warn);
	} catch (const std::exception& e) {
		st.catalog.clear ();
		SetStatus (std::string ("Каталог не завантажено: ") + e.what () + ". Скопіюйте catalog.json у Documents\\FacadeOptimizer або вкажіть шлях.");
	}
	FillSkus ();
}

void FacadeDialog::FillSkus ()
{
	skuList.DisableDraw ();
	skuList.DeleteItem (DG::ListBox::AllItems);
	skuIndex.clear ();
	for (size_t i = 0; i < st.catalog.size (); ++i) {
		const fo::StockItem& s = st.catalog[i];
		if (s.W <= 0 || s.H <= 0)
			continue;                              // формат невідомий — недоступний для розкладки
		skuList.InsertItem (DG::ListBox::BottomItem);
		const short r = skuList.GetItemCount ();
		skuList.SetTabItemText (r, 1, U (s.manufacturer + " " + s.collection + (s.color.empty () ? "" : " " + s.color)));
		skuList.SetTabItemText (r, 2, U (fo::Fmt (s.W, 0) + "×" + fo::Fmt (s.H, 0)));
		skuList.SetTabItemText (r, 3, U (s.T > 0 ? fo::Fmt (s.T, 1) : "?"));
		skuList.SetTabItemText (r, 4, U (s.confirmed () ? "підтв." : "не підтв."));
		skuIndex.push_back ((int) i);
		if (std::find (st.params.skus.begin (), st.params.skus.end (), s.sku) != st.params.skus.end ())
			skuList.SelectItem (r);
	}
	skuList.EnableDraw ();
	skuList.Redraw ();
}

void FacadeDialog::ReadParams ()
{
	fo::LayoutParams& p = st.params;
	p.seamU = seamU.GetValue (); p.seamV = seamV.GetValue (); p.kerf = kerf.GetValue (); p.edgeTrim = trim.GetValue ();
	p.minPieceW = p.minPieceH = minPiece.GetValue ();
	p.minOffcutW = p.minOffcutH = minOffcut.GetValue ();
	p.timeLimitSec = timeLimit.GetValue ();
	p.sharedPool = sharedPool.IsChecked ();
	p.allowNonRect = allowNonRect.IsChecked ();
	p.allowNarrowPieces = allowNarrow.IsChecked ();
	st.lockStoreys = lockStoreys.IsChecked ();
	st.replacePrevious = replacePrev.IsChecked ();
	st.create.facadeOffsetMM = offset.GetValue ();
	st.create.panelThicknessMM = thick.GetValue ();
	const short o = orientPopup.GetSelectedItem ();
	p.orientations.clear ();
	if (o == 1 || o == 3) p.orientations.push_back (fo::Orientation::Vertical);
	if (o == 2 || o == 3) p.orientations.push_back (fo::Orientation::Horizontal);
	const char* objKeys[] = { "min_unused", "min_cost", "min_cuts", "max_whole" };
	const short ob = objPopup.GetSelectedItem ();
	p.objective = objKeys[(ob >= 1 && ob <= 4) ? ob - 1 : 0];
	p.skus.clear ();
	for (short r : skuList.GetSelectedItems ())
		if (r >= 1 && r <= (short) skuIndex.size ())
			p.skus.push_back (st.catalog[skuIndex[r - 1]].sku);
	st.selectedFaceIds.clear ();
	for (short r : facesList.GetSelectedItems ())
		if (r >= 1 && r <= (short) st.faces.size ())
			st.selectedFaceIds.push_back (st.faces[r - 1].face.id);
}

void FacadeDialog::Calculate ()
{
	ReadParams ();
	if (st.selectedFaceIds.empty ()) { SetStatus ("Не вибрано жодної грані."); return; }
	if (st.params.skus.empty ()) { SetStatus ("Не вибрано жодного формату каталогу."); return; }
	if (st.params.skus.size () > 3) { SetStatus ("Оберіть не більше 3 форматів."); return; }

	std::vector<fo::Face> faces;
	for (FaceCandidate& fc : st.faces) {
		if (std::find (st.selectedFaceIds.begin (), st.selectedFaceIds.end (), fc.face.id) == st.selectedFaceIds.end ())
			continue;
		fo::Face f = fc.face;
		f.lockedSeamsV.clear ();
		if (st.lockStoreys) {
			// рівні поверхів відносно низу грані
			API_StoryInfo si;
			BNZeroMemory (&si, sizeof (si));
			if (ACAPI_Environment (APIEnv_GetStorySettingsID, &si, nullptr) == NoError && si.data != nullptr) {
				double minU, minV, maxU, maxV;
				fo::Bounds (f.regions.front (), minU, minV, maxU, maxV);
				for (short i = si.firstStory; i <= si.lastStory; ++i) {
					const double v = (*si.data)[i - si.firstStory].level * 1000.0 - f.origin.z;
					if (v > 1 && v < maxV - 1) f.lockedSeamsV.push_back (v);
				}
				BMKillHandle ((GSHandle*) &si.data);
			}
		}
		faces.push_back (f);
	}
	SetStatus ("Розрахунок… (ліміт " + fo::Fmt (st.params.timeLimitSec, 0) + " с)");
	st.result = fo::Optimize (faces, st.catalog, {}, st.params);
	st.hasResult = !st.result.variants.empty ();
	st.chosenVariant = st.hasResult ? 0 : -1;
	FillVariants ();
	std::ostringstream s;
	s << "Оцінено варіантів: " << st.result.evaluated << " за " << fo::Fmt (st.result.seconds, 1) << " с. ";
	if (st.hasResult) {
		const fo::Variant& b = st.result.variants[0];
		s << "Найкращий знайдений: " << b.m.sheetsNew << " плит, невикористано " << fo::Fmt (b.m.unusedPct (), 1) << " %"
		  << " (закуплено " << fo::Fmt (b.m.A_new, 2) << " м², нижня межа " << fo::Fmt (b.m.lowerBoundArea, 2) << " м²). ";
		for (const std::string& w : b.warnings) s << "⚠ " << w << " ";
	}
	for (const std::string& w : st.result.warnings) s << "⚠ " << w << " ";
	SetStatus (s.str ());
	UpdateButtons ();
}

void FacadeDialog::FillVariants ()
{
	variantsList.DisableDraw ();
	variantsList.DeleteItem (DG::ListBox::AllItems);
	for (const fo::Variant& v : st.result.variants) {
		variantsList.InsertItem (DG::ListBox::BottomItem);
		const short r = variantsList.GetItemCount ();
		const fo::StockItem* s = fo::FindSku (st.catalog, v.sku);
		variantsList.SetTabItemText (r, 1, U (v.name + (v.feasible ? "" : " ⚠")));
		variantsList.SetTabItemText (r, 2, U (s ? s->collection + " " + fo::Fmt (s->W, 0) + "×" + fo::Fmt (s->H, 0) : v.sku));
		variantsList.SetTabItemText (r, 3, U (v.orientation == fo::Orientation::Vertical ? "верт." : "гориз."));
		variantsList.SetTabItemText (r, 4, U (std::to_string (v.m.sheetsNew)));
		variantsList.SetTabItemText (r, 5, U (fo::Fmt (v.m.A_new, 2)));
		variantsList.SetTabItemText (r, 6, U (fo::Fmt (v.m.unusedPct (), 1)));
		variantsList.SetTabItemText (r, 7, U (fo::Fmt (v.m.scrapPct (), 1)));
		variantsList.SetTabItemText (r, 8, U (std::to_string (v.m.cuts)));
		variantsList.SetTabItemText (r, 9, U (std::to_string (v.m.wholeSheets)));
	}
	if (variantsList.GetItemCount () > 0)
		variantsList.SelectItem (1);
	variantsList.EnableDraw ();
	variantsList.Redraw ();
}

void FacadeDialog::SaveReports ()
{
	if (!st.hasResult) return;
	const std::time_t t = std::time (nullptr);
	std::tm tmv {};
	localtime_s (&tmv, &t);
	std::ostringstream name;
	name << std::put_time (&tmv, "%Y-%m-%d_%H%M%S");
	const std::string dir = DocumentsFolder () + "\\Reports\\" + name.str ();
	std::vector<fo::Face> faces;
	for (const FaceCandidate& fc : st.faces) faces.push_back (fc.face);
	try {
		fo::WriteReports (st.result, faces, st.catalog, st.params, dir);
		fo::WriteResultJson (st.result, faces, st.params, dir + "\\result.json");
		st.lastReportDir = dir;
		SetStatus ("Звіти збережено: " + dir + " (report.html, *.csv, *.dxf, *.svg, result.json)");
	} catch (const std::exception& e) {
		SetStatus (std::string ("Помилка збереження звітів: ") + e.what ());
	}
}

void FacadeDialog::UpdateButtons ()
{
	createButton.SetStatus (st.hasResult && st.chosenVariant >= 0);
	reportsButton.SetStatus (st.hasResult);
}

void FacadeDialog::ButtonClicked (const DG::ButtonClickEvent& ev)
{
	if (ev.GetSource () == &closeButton) {
		ReadParams ();
		SaveSettings (st);
		PostCloseRequest (DG::ModalDialog::Cancel);
	} else if (ev.GetSource () == &createButton) {
		ReadParams ();
		SaveSettings (st);
		if (st.hasResult && st.chosenVariant >= 0)
			PostCloseRequest (DG::ModalDialog::Accept);
	} else if (ev.GetSource () == &catalogLoad) {
		LoadCatalog ();
	} else if (ev.GetSource () == &calcButton) {
		Calculate ();
	} else if (ev.GetSource () == &reportsButton) {
		SaveReports ();
	}
}

void FacadeDialog::ListBoxSelectionChanged (const DG::ListBoxSelectionEvent& ev)
{
	if (ev.GetSource () == &variantsList) {
		const short r = variantsList.GetSelectedItem ();
		st.chosenVariant = (r >= 1 && r <= (short) st.result.variants.size ()) ? r - 1 : -1;
		UpdateButtons ();
	}
}

} // namespace FoAC
