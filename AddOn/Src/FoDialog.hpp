// Діалог Facade Optimizer (Archicad 25, DG).
#ifndef FO_DIALOG_HPP
#define FO_DIALOG_HPP

#include "APIEnvir.h"
#include "ACAPinc.h"
#include "DGModule.hpp"

#include "FoBridge.hpp"
#include "ResourceIds.hpp"

namespace FoAC {

struct DialogState {
	std::vector<FaceCandidate> faces;
	std::vector<fo::StockItem> catalog;
	std::string catalogPath;
	fo::LayoutParams params;
	CreateOptions create;
	bool replacePrevious = true;
	bool lockStoreys = false;
	fo::Result result;
	bool hasResult = false;
	int chosenVariant = -1;
	std::vector<std::string> selectedFaceIds;
	std::string lastReportDir;
};

class FacadeDialog : public DG::ModalDialog,
					 public DG::PanelObserver,
					 public DG::ButtonItemObserver,
					 public DG::ListBoxObserver,
					 public DG::CompoundItemObserver
{
public:
	enum Items {
		CreateButtonId = 1, CloseButtonId = 2,
		FacesLabelId = 3, FacesListId = 4,
		CatalogLabelId = 5, CatalogPathId = 6, CatalogLoadId = 7,
		SkuLabelId = 8, SkuListId = 9,
		OrientLabelId = 10, OrientPopupId = 11, ObjLabelId = 12, ObjPopupId = 13,
		SeamULabelId = 14, SeamUId = 15, SeamVLabelId = 16, SeamVId = 17,
		KerfLabelId = 18, KerfId = 19, TrimLabelId = 20, TrimId = 21,
		MinPieceLabelId = 22, MinPieceId = 23, MinOffcutLabelId = 24, MinOffcutId = 25,
		OffsetLabelId = 26, OffsetId = 27, ThickLabelId = 28, ThickId = 29,
		TimeLabelId = 30, TimeId = 31,
		SharedPoolId = 32, AllowNonRectId = 33, AllowNarrowId = 34, LockStoreysId = 35,
		CalcButtonId = 36, VariantsListId = 37, StatusTextId = 38, ReportsButtonId = 39,
		SeparatorId = 40, ReplaceId = 41
	};

	explicit FacadeDialog (DialogState& state);
	~FacadeDialog ();

private:
	virtual void ButtonClicked (const DG::ButtonClickEvent& ev) override;
	virtual void ListBoxSelectionChanged (const DG::ListBoxSelectionEvent& ev) override;

	void FillFaces ();
	void LoadCatalog ();
	void FillSkus ();
	void ReadParams ();
	void Calculate ();
	void FillVariants ();
	void SaveReports ();
	void UpdateButtons ();
	void SetStatus (const std::string& s);

	DialogState& st;
	std::vector<int> skuIndex;            // рядок списку → індекс у каталозі

	DG::Button createButton, closeButton;
	DG::LeftText facesLabel;
	DG::MultiSelListBox facesList;
	DG::LeftText catalogLabel;
	DG::TextEdit catalogPath;
	DG::Button catalogLoad;
	DG::LeftText skuLabel;
	DG::MultiSelListBox skuList;
	DG::LeftText orientLabel;
	DG::PopUp orientPopup;
	DG::LeftText objLabel;
	DG::PopUp objPopup;
	DG::LeftText seamULabel; DG::RealEdit seamU;
	DG::LeftText seamVLabel; DG::RealEdit seamV;
	DG::LeftText kerfLabel; DG::RealEdit kerf;
	DG::LeftText trimLabel; DG::RealEdit trim;
	DG::LeftText minPieceLabel; DG::RealEdit minPiece;
	DG::LeftText minOffcutLabel; DG::RealEdit minOffcut;
	DG::LeftText offsetLabel; DG::RealEdit offset;
	DG::LeftText thickLabel; DG::RealEdit thick;
	DG::LeftText timeLabel; DG::RealEdit timeLimit;
	DG::CheckBox sharedPool, allowNonRect, allowNarrow, lockStoreys;
	DG::Button calcButton;
	DG::SingleSelListBox variantsList;
	DG::LeftText statusText;
	DG::Button reportsButton;
	DG::Separator separator;
	DG::CheckBox replacePrev;
};

// Налаштування між запусками: Documents\FacadeOptimizer\settings.json
void LoadSettings (DialogState& st);
void SaveSettings (const DialogState& st);

} // namespace FoAC

#endif
