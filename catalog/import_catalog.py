"""Імпорт каталогу постачальника (CSV/XLSX/JSON) у catalog.json зі збереженням попередньої версії.

    python import_catalog.py supplier.xlsx --catalog catalog.json [--sheet Аркуш1] [--source "Агромат 2026-12-20"]

Заголовки колонок — як у схемі (sku, manufacturer, collection, color, nominal_W, nominal_H, actual_W,
actual_H, thickness, unit_price, currency, price_unit, availability, available_quantity, ...).
Порожні клітинки → null (не нуль). Позиції з однаковим sku оновлюються, нові — додаються.
Попередня версія зберігається в previous_versions (дата, джерело, items).
"""
import argparse
import csv
import datetime as dt
import json
import os

FIELDS = ["sku", "manufacturer", "collection", "color", "finish", "texture_axis", "directional_pattern",
          "nominal_W", "nominal_H", "actual_W", "actual_H", "thickness", "unit_price", "currency", "price_unit",
          "supplier", "source_URL", "checked_at", "availability", "available_quantity", "pack_multiple", "lead_time",
          "batch_id", "facade_use_verified", "allowed_rotations", "min_piece_width", "min_piece_height",
          "min_edge_distance", "edge_finish", "trim_allowance", "kerf", "cutting_method", "fixing_rules",
          "material_group", "zone", "status", "notes"]
NUM = {"nominal_W", "nominal_H", "actual_W", "actual_H", "thickness", "unit_price", "min_piece_width",
       "min_piece_height", "min_edge_distance", "trim_allowance", "kerf"}
INT = {"available_quantity", "pack_multiple"}
BOOL = {"directional_pattern", "facade_use_verified"}
AVAIL = {"in_stock", "order", "out_of_stock", "unknown"}


def conv(k, v):
    if v is None or (isinstance(v, str) and v.strip() == ""):
        return None
    if k in NUM:
        return float(str(v).replace(",", "."))
    if k in INT:
        return int(float(str(v).replace(",", ".")))
    if k in BOOL:
        return str(v).strip().lower() in ("1", "true", "так", "yes", "y")
    if k == "allowed_rotations":
        return [int(x) for x in str(v).replace(";", ",").split(",") if x.strip()]
    if k == "availability":
        s = str(v).strip().lower()
        return s if s in AVAIL else "unknown"
    return str(v).strip()


def read_rows(path, sheet):
    ext = os.path.splitext(path)[1].lower()
    if ext == ".json":
        d = json.load(open(path, encoding="utf-8"))
        return d["items"] if isinstance(d, dict) else d
    if ext in (".xlsx", ".xlsm"):
        import openpyxl
        wb = openpyxl.load_workbook(path, read_only=True, data_only=True)
        ws = wb[sheet] if sheet else wb.worksheets[0]
        rows = list(ws.iter_rows(values_only=True))
        head = [str(h).strip() if h is not None else "" for h in rows[0]]
        return [dict(zip(head, r)) for r in rows[1:] if any(c is not None for c in r)]
    with open(path, encoding="utf-8-sig", newline="") as fh:
        sample = fh.read(4096); fh.seek(0)
        dialect = csv.Sniffer().sniff(sample, delimiters=";,\t")
        return list(csv.DictReader(fh, dialect=dialect))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("source")
    ap.add_argument("--catalog", default="catalog.json")
    ap.add_argument("--sheet")
    ap.add_argument("--source-name", default=None)
    a = ap.parse_args()
    cat = json.load(open(a.catalog, encoding="utf-8")) if os.path.exists(a.catalog) else {"schema": "fo.catalog/1", "items": []}
    prev = {"saved_at": dt.datetime.now().isoformat(timespec="seconds"), "version": cat.get("version"), "items": cat.get("items", [])}
    cat.setdefault("previous_versions", []).append(prev)
    by_sku = {it["sku"]: it for it in cat.get("items", [])}
    added = updated = skipped = 0
    for row in read_rows(a.source, a.sheet):
        item = {k: conv(k, row.get(k)) for k in FIELDS}
        if not item["sku"]:
            skipped += 1
            continue
        item["checked_at"] = item["checked_at"] or dt.date.today().isoformat()
        if item["sku"] in by_sku:
            by_sku[item["sku"]].update({k: v for k, v in item.items() if v is not None})
            updated += 1
        else:
            item["availability"] = item["availability"] or "unknown"
            by_sku[item["sku"]] = item
            added += 1
    cat["items"] = list(by_sku.values())
    cat["version"] = dt.datetime.now().strftime("%Y-%m-%d-%H%M") + (f" ({a.source_name})" if a.source_name else "")
    json.dump(cat, open(a.catalog, "w", encoding="utf-8"), ensure_ascii=False, indent=1)
    print(f"Додано {added}, оновлено {updated}, пропущено без sku {skipped}. Версія {cat['version']}")


if __name__ == "__main__":
    main()
