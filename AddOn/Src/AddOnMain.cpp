// Facade Optimizer — точка входу Add-On для Archicad 25.
// Меню: Параметри (Options) → Facade Optimizer…
#include "APIEnvir.h"
#include "ACAPinc.h"

#include "DGModule.hpp"
#include "RS.hpp"

#include "FoBridge.hpp"
#include "FoDialog.hpp"
#include "ResourceIds.hpp"

#include <ctime>
#include <iomanip>
#include <sstream>

static const GSResID AddOnInfoID = ID_ADDON_INFO;
static const Int32 AddOnNameID = 1;
static const Int32 AddOnDescriptionID = 2;

static const short AddOnMenuID = ID_ADDON_MENU;
static const Int32 AddOnCommandID = 1;

using namespace FoAC;

static GS::UniString U (const std::string& s) { return FromUtf8 (s); }

static void RunFacadeOptimizer ()
{
	DialogState st;
	LoadSettings (st);

	ExtractOptions eo;
	std::vector<std::string> warn;
	GSErrCode err = ExtractSelectedFaces (eo, st.faces, warn);
	if (err != NoError || st.faces.empty ()) {
		std::string msg;
		for (const std::string& w : warn) msg += w + "\n";
		if (err != NoError) msg += "Помилка API: " + std::to_string (err);
		DGAlert (DG_INFORMATION, U ("Facade Optimizer"), U ("Немає граней для розкладки"), U (msg), U ("OK"));
		return;
	}

	FacadeDialog dlg (st);
	if (!dlg.Invoke () || !st.hasResult || st.chosenVariant < 0)
		return;

	const fo::Variant& v = st.result.variants[st.chosenVariant];

	// попередження перед записом у модель
	std::string pre;
	if (!v.feasible) pre += "Варіант має порушені обмеження (див. попередження розрахунку).\n";
	for (const std::string& sku : st.params.skus) {
		const fo::StockItem* s = fo::FindSku (st.catalog, sku);
		if (s && !s->confirmed ()) { pre += "Матеріали не підтверджено (наявність / придатність до вентфасаду) — результат попередній.\n"; break; }
	}
	if (!pre.empty ()) {
		const short r = DGAlert (DG_WARNING, U ("Facade Optimizer"), U ("Створити панелі як попередній варіант?"), U (pre),
								 U ("Створити"), U ("Скасувати"));
		if (r != DG_OK)
			return;
	}

	std::vector<API_Guid> created;
	std::vector<std::string> cwarn;
	int deleted = 0;
	err = ACAPI_CallUndoableCommand (U ("Facade Optimizer: панелі облицювання"), [&] () -> GSErrCode {
		if (st.replacePrevious) {
			GSErrCode e = DeletePreviousPanels (st.selectedFaceIds, deleted);
			if (e != NoError) return e;
		}
		return CreatePanels (v, st.faces, st.catalog, st.create, created, cwarn);
	});

	// звіти для обраного варіанта
	std::string reportDir;
	{
		const std::time_t t = std::time (nullptr);
		std::tm tmv {};
		localtime_s (&tmv, &t);
		std::ostringstream name;
		name << std::put_time (&tmv, "%Y-%m-%d_%H%M%S");
		reportDir = DocumentsFolder () + "\\Reports\\" + name.str ();
		fo::Result one = st.result;
		std::vector<fo::Face> faces;
		for (const FaceCandidate& fc : st.faces) faces.push_back (fc.face);
		try {
			fo::WriteReports (one, faces, st.catalog, st.params, reportDir);
			fo::WriteResultJson (one, faces, st.params, reportDir + "\\result.json");
		} catch (...) {
			reportDir = "(не вдалося записати звіти)";
		}
	}

	std::ostringstream s;
	s << "Створено панелей: " << created.size () << " на шарі «" << st.create.layerName << "».\n";
	if (deleted) s << "Замінено раніше створених: " << deleted << ".\n";
	s << "Нових плит: " << v.m.sheetsNew << ", невикористано " << fo::Fmt (v.m.unusedPct (), 1) << " % (найкращий знайдений, не доведено оптимальним).\n";
	s << "Звіти: " << reportDir << "\n";
	for (const std::string& w : cwarn) s << "⚠ " << w << "\n";
	if (err != NoError) s << "Помилка API: " << err << "\n";
	DGAlert (err == NoError ? DG_INFORMATION : DG_ERROR, U ("Facade Optimizer"), U ("Готово"), U (s.str ()), U ("OK"));
}

static GSErrCode MenuCommandHandler (const API_MenuParams* menuParams)
{
	if (menuParams->menuItemRef.menuResID == AddOnMenuID && menuParams->menuItemRef.itemIndex == AddOnCommandID)
		RunFacadeOptimizer ();
	return NoError;
}

API_AddonType CheckEnvironment (API_EnvirParams* envir)
{
	RSGetIndString (&envir->addOnInfo.name, AddOnInfoID, AddOnNameID, ACAPI_GetOwnResModule ());
	RSGetIndString (&envir->addOnInfo.description, AddOnInfoID, AddOnDescriptionID, ACAPI_GetOwnResModule ());
	return APIAddon_Normal;
}

GSErrCode RegisterInterface (void)
{
#ifdef ServerMainVers_2700
	return ACAPI_MenuItem_RegisterMenu (AddOnMenuID, 0, MenuCode_Tools, MenuFlag_Default);
#else
	return ACAPI_Register_Menu (AddOnMenuID, 0, MenuCode_Tools, MenuFlag_Default);
#endif
}

GSErrCode Initialize (void)
{
#ifdef ServerMainVers_2700
	return ACAPI_MenuItem_InstallMenuHandler (AddOnMenuID, MenuCommandHandler);
#else
	return ACAPI_Install_MenuHandler (AddOnMenuID, MenuCommandHandler);
#endif
}

GSErrCode FreeData (void)
{
	return NoError;
}
