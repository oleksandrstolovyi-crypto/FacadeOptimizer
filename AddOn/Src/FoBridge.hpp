// Міст між Archicad 25 API та ядром Facade Optimizer.
#ifndef FO_BRIDGE_HPP
#define FO_BRIDGE_HPP

#include "APIEnvir.h"
#include "ACAPinc.h"

#include "fo/FacadeOptimizer.hpp"

#include <map>
#include <string>
#include <vector>

namespace FoAC {

// Грань-кандидат, вилучена з 3D-тіл виділених елементів.
struct FaceCandidate {
	fo::Face face;                    // у мм, координати плану (з урахуванням LocOrigo)
	double areaM2 = 0;
	int holes = 0;
	bool outwardHint = false;
	short floorInd = 0;               // поверх джерельного елемента (найнижчого)
	double storyLevelMM = 0;          // відмітка цього поверху, мм
	std::vector<API_Guid> elemGuids;
	std::string elemSummary;          // напр. "Стіна ×2"
};

struct ExtractOptions {
	double minAreaM2 = 0.5;
	bool lockStoreySeams = false;
};

// Вибране у проєкті: стіни, колони, перекриття, балки. Повертає грані (вертикальні площини).
GSErrCode ExtractSelectedFaces (const ExtractOptions& opt, std::vector<FaceCandidate>& out, std::vector<std::string>& warnings);

struct CreateOptions {
	double panelThicknessMM = 6;      // якщо в каталозі товщина невідома
	double facadeOffsetMM = 0;        // винос лицьової площини від грані стіни (утеплення + вентзазор)
	std::string layerName = "FO Фасад — облицювання";
	std::string revision = "R1";
};

// Створює Morph-панелі на окремому шарі в одній Undo-операції. Повертає GUID-и створених панелей.
GSErrCode CreatePanels (const fo::Variant& v, const std::vector<FaceCandidate>& faces,
						const std::vector<fo::StockItem>& catalog, const CreateOptions& opt,
						std::vector<API_Guid>& created, std::vector<std::string>& warnings);

// Видаляє лише панелі, створені цим плагіном раніше (за записом у проєкті), для заданих face_id.
GSErrCode DeletePreviousPanels (const std::vector<std::string>& faceIds, int& deleted);

// Записи про створені панелі зберігаються в проєкті (ModulData), щоб повторна генерація
// не чіпала чужі елементи.
struct PanelRecord { API_Guid guid; std::string panelId, faceId, geomHash; };
std::vector<PanelRecord> LoadRecords ();
GSErrCode SaveRecords (const std::vector<PanelRecord>& recs);

std::string ToUtf8 (const GS::UniString& s);
GS::UniString FromUtf8 (const std::string& s);
std::string DocumentsFolder ();       // ...\Documents\FacadeOptimizer
std::string GuidStr (const API_Guid& g);

} // namespace FoAC

#endif
