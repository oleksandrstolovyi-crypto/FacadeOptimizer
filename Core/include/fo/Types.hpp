// Facade Optimizer — базові типи ядра.
// Ядро не залежить від Archicad: його можна тестувати й запускати як CLI.
// Одиниці: міліметри (довжини), м² лише у звітах.
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace fo {

struct Vec2 { double x = 0, y = 0; };
struct Vec3 { double x = 0, y = 0, z = 0; };

using Ring = std::vector<Vec2>;          // замкнений контур без повтору першої точки

struct PolygonWithHoles {
	Ring outer;                          // проти годинникової стрілки
	std::vector<Ring> holes;             // за годинниковою
};

// Плоска фасадна грань у локальній системі (u, v, n).
// u — горизонталь уздовж стіни, v — вертикаль, n — назовні.
// Точка XYZ = origin + u*U + v*V (+ offset*N для облицювання).
struct Face {
	std::string id;                      // face_id
	std::vector<std::string> sourceGuids;
	std::string building, section, storey, zoneId, materialGroup;
	Vec3 origin, U, V, N;
	std::vector<PolygonWithHoles> regions;  // у мм у площині (u, v)
	double facadeOffset = 0;             // винос лицьової площини облицювання від грані, мм
	std::vector<double> lockedSeamsU;    // заблоковані вертикальні шви (координата u)
	std::vector<double> lockedSeamsV;    // заблоковані горизонтальні шви (координата v), напр. рівні поверхів
	std::string geomHash;
};

// Позиція каталогу (керамограніт, плита тощо). Невідомі значення — std::nullopt.
struct StockItem {
	std::string sku, manufacturer, collection, color, finish, materialGroup;
	double W = 0, H = 0, T = 0;          // фактичні розміри, мм (W — ширина, H — висота плити)
	double nominalW = 0, nominalH = 0;
	bool directionalPattern = false;     // фактура з напрямком
	std::vector<int> allowedRotations{0};// 0 / 90 відносно орієнтації розкладки
	std::optional<double> unitPrice;     // за price_unit
	std::string currency, priceUnit;     // "шт." / "м²" / "упаковка"
	std::string availability = "unknown";// in_stock / order / out_of_stock / unknown
	std::optional<int> availableQty;
	std::optional<int> packMultiple;
	std::optional<bool> facadeUseVerified;
	std::optional<double> minPieceW, minPieceH, trimAllowance, kerf;
	std::string status;                  // напр. "за підбором проєкту; потребує підтвердження"
	bool confirmed() const;              // доступність і придатність підтверджено
};

// Наявна заготовка/залишок на складі.
struct InventoryItem {
	std::string id, sku, batch;
	double W = 0, H = 0;
	int qty = 1;
};

enum class Orientation { Vertical, Horizontal };   // довга сторона плити вздовж v / вздовж u

struct LayoutParams {
	double seamU = 8;                    // ширина вертикального шва, мм
	double seamV = 8;                    // ширина горизонтального шва, мм
	double kerf = 4;                     // ширина пропилу, мм
	double edgeTrim = 0;                 // торцювання краю заводської плити (на кожен оброблений край), мм
	double minPieceW = 150, minPieceH = 150;   // мінімальна деталь на фасаді
	double minOffcutW = 100, minOffcutH = 100; // мінімальний залишок, придатний до повторного використання
	double offsetStep = 50;              // крок перебору старту сітки, мм
	bool alignToFaceEdges = true;        // кандидати старту сітки за ребрами контуру/прорізів
	bool allowNarrowPieces = false;      // інакше варіанти з вузькими смугами відкидаються
	bool allowNonRect = false;           // Г-подібні/непрямокутні деталі; false — розбивати на прямокутники зі швом
	bool guillotine = true;              // лише наскрізні прямі різи
	bool sharedPool = true;              // спільний пул деталей для всіх граней
	std::vector<std::string> skus;       // дозволені формати (1–3)
	std::vector<Orientation> orientations{Orientation::Vertical};
	bool sameOffsetAllFaces = true;      // однакова прив'язка сітки на всіх гранях
	int maxVariants = 3;                 // найкращий + альтернативи
	double timeLimitSec = 30;
	unsigned seed = 1;
	std::string objective = "min_unused"; // min_unused | min_cost | min_cuts | max_whole
};

// Деталь фасаду (після розкладки).
struct Piece {
	std::string panelId, faceId, sku;
	Orientation orientation = Orientation::Vertical;
	PolygonWithHoles poly;               // u, v, мм
	double minU = 0, minV = 0, w = 0, h = 0;   // габарит (заготовка для розкрою)
	double netArea = 0;                  // площа полігона, мм²
	bool rect = true;
	bool whole = false;                  // ціла заводська плита без різу
	bool narrow = false;
	int row = 0, col = 0;
	// заповнюється розкроєм
	std::string sheetId;
	bool rotated = false;
	double sx = 0, sy = 0;               // позиція на плиті
	int cutCount = 0;
	std::string offcutParent;
};

struct FreeRect { double x = 0, y = 0, w = 0, h = 0; };

struct Sheet {
	std::string sheetId, sku;
	double W = 0, H = 0;
	bool fromInventory = false;
	std::string inventoryId;
	std::vector<int> pieceIdx;           // індекси в Result::pieces
	std::vector<FreeRect> free;          // невикористані прямокутники
	int cuts = 0;
	double kerfArea = 0;
};

struct Offcut {
	std::string id, sheetId, sku;
	double x = 0, y = 0, w = 0, h = 0;
	bool reusable = false;
};

struct Metrics {
	double A_new = 0, A_inventory = 0, A_installed = 0, A_reusable = 0, A_scrap = 0;  // м²
	double A_rectBlanks = 0;             // площа габаритних заготовок деталей, м²
	int sheetsNew = 0, sheetsInventory = 0, pieces = 0, wholeSheets = 0;
	int cuts = 0, scrapPieces = 0, reusablePieces = 0, uniqueSizes = 0, narrowPieces = 0, nonRectPieces = 0;
	int unplaced = 0;
	std::optional<double> cost;          // лише якщо відомі всі ціни
	double unusedPct() const;            // (reusable+scrap)/(new+inventory)*100; NaN = N/A
	double scrapPct() const;
	double utilization() const;
	double balanceError() const;         // |A_new + A_inv − A_inst − A_reus − A_scrap|
	std::map<std::string, int> sheetsBySku;
	int lowerBoundSheets = 0;            // нижня межа кількості плит найбільшого формату (за площею)
	double lowerBoundArea = 0;           // нижня межа закупівлі, м²: сума габаритних заготовок деталей
};

struct Variant {
	std::string name;
	std::string sku;                      // формат розкладки
	Orientation orientation = Orientation::Vertical;
	double offU = 0, offV = 0;
	std::vector<Piece> pieces;
	std::vector<Sheet> sheets;
	std::vector<Offcut> offcuts;
	Metrics m;
	std::vector<std::string> warnings;
	bool feasible = true;
};

struct Result {
	std::vector<Variant> variants;       // [0] — найкращий знайдений
	int evaluated = 0;
	double seconds = 0;
	bool timedOut = false;
	std::vector<std::string> warnings;
};

} // namespace fo
