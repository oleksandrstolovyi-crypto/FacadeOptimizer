// Facade Optimizer — публічний API ядра.
#pragma once

#include "Types.hpp"

#include <functional>
#include <string>
#include <vector>

namespace fo {

// ---------- геометрія ----------
double RingArea (const Ring& r);                       // зі знаком, мм²
double PolyArea (const PolygonWithHoles& p);           // чиста площа, мм²
void   Bounds (const PolygonWithHoles& p, double& minU, double& minV, double& maxU, double& maxV);
// Перетин прямокутника з набором областей (з отворами). Повертає 0..N полігонів.
std::vector<PolygonWithHoles> ClipRect (const std::vector<PolygonWithHoles>& regions,
										double x0, double y0, double x1, double y1);
// Об'єднання копланарних полігонів (контур + отвори) в області.
std::vector<PolygonWithHoles> UnionRegions (const std::vector<PolygonWithHoles>& polys);
Vec3   ToXYZ (const Face& f, double u, double v, double offset = 0);

// ---------- каталог ----------
// Читає catalog.json (масив items або {"items": [...]}). Невідомі поля → nullopt.
std::vector<StockItem> LoadCatalog (const std::string& path, std::vector<std::string>* warnings = nullptr);
const StockItem* FindSku (const std::vector<StockItem>& cat, const std::string& sku);

// ---------- розкладка (етап 1) ----------
struct PanelizeInput {
	const std::vector<Face>* faces = nullptr;
	const StockItem* stock = nullptr;
	Orientation orientation = Orientation::Vertical;
	double offU = 0, offV = 0;          // старт сітки відносно мінімуму грані
	const LayoutParams* params = nullptr;
};
std::vector<Piece> Panelize (const PanelizeInput& in, std::vector<std::string>& warnings);
// Кандидати старту сітки по осі (у межах [0, pitch)).
std::vector<double> OffsetCandidates (const std::vector<Face>& faces, bool alongU, double pitch, const LayoutParams& p);

// ---------- розкрій (етап 2) ----------
struct CutInput {
	std::vector<Piece>* pieces = nullptr;
	const std::vector<StockItem>* catalog = nullptr;
	const std::vector<InventoryItem>* inventory = nullptr;
	const LayoutParams* params = nullptr;
	std::vector<std::string> poolKeys;  // якщо sharedPool=false — окремий пул на кожну грань
};
void Cut (const CutInput& in, Variant& out);

// ---------- облік ----------
void ComputeMetrics (Variant& v, const std::vector<StockItem>& catalog, const LayoutParams& p);
// Лексикографічне порівняння: true, якщо a краще за b для заданої цілі.
bool Better (const Variant& a, const Variant& b, const std::string& objective);

// ---------- оптимізація ----------
using ProgressFn = std::function<bool (int done, int total)>;   // false — скасувати
Result Optimize (const std::vector<Face>& faces, const std::vector<StockItem>& catalog,
				 const std::vector<InventoryItem>& inventory, const LayoutParams& params,
				 ProgressFn progress = nullptr);

// ---------- ввід/вивід ----------
std::vector<Face> LoadFaces (const std::string& path, std::vector<std::string>* warnings = nullptr);
LayoutParams LoadParams (const std::string& path);
std::vector<InventoryItem> LoadInventory (const std::string& path);
void WriteResultJson (const Result& r, const std::vector<Face>& faces, const LayoutParams& p, const std::string& path);
// Звіти: фасад (SVG, DXF), карти розкрою (SVG, DXF), відомості (CSV).
void WriteReports (const Result& r, const std::vector<Face>& faces, const std::vector<StockItem>& catalog,
				   const LayoutParams& p, const std::string& outDir);

std::string Fmt (double v, int dec = 2);
const char* OrientationName (Orientation o);

} // namespace fo
