"""Facade Optimizer — IFC-адаптер (працює з будь-якою IFC2X3/IFC4 моделлю, лише читання).

Команди:
  python fo_ifc.py audit  model.ifc  -o input_audit.json
  python fo_ifc.py faces  model.ifc  -o faces.json [--face-ids F001,F002] [--outward-only]
                          [--external-only] [--min-area 1.0] [--lock-storeys] [--zone Z] [--material-group G]

audit  — файл (шлях, розмір, дата, SHA-256), схема, одиниці, просторова структура, класи,
         матеріали, геоприв'язка і перелік кандидатів зовнішніх граней з GUID.
faces  — експорт вибраних граней у faces.json (fo.faces/1) для ядра / CLI.

Геометрія береться з тріангуляції IfcOpenShell у світових координатах (з урахуванням
локальних розміщень і вже вирізаних прорізів). Копланарні трикутники об'єднуються у
полігони з отворами (Shapely). Абсолютні координати зсуваються на local_origin для
числової стабільності. Модель НЕ змінюється.
"""
import argparse
import datetime as dt
import hashlib
import json
import math
import os
import sys
from collections import defaultdict

import ifcopenshell
import ifcopenshell.geom
import ifcopenshell.util.element as uel
import ifcopenshell.util.unit as uunit
from shapely.geometry import MultiPolygon, Polygon
from shapely.ops import unary_union

CANDIDATE_CLASSES = ["IfcWall", "IfcWallStandardCase", "IfcCovering", "IfcSlab", "IfcColumn",
                     "IfcCurtainWall", "IfcPlate", "IfcBuildingElementProxy", "IfcMember", "IfcRailing"]
DEFAULT_FACE_CLASSES = ["IfcWall", "IfcWallStandardCase", "IfcColumn", "IfcSlab", "IfcCovering"]


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def sub(a, b): return (a[0] - b[0], a[1] - b[1], a[2] - b[2])
def dot(a, b): return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]
def cross(a, b): return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])
def norm(a):
    l = math.sqrt(dot(a, a))
    return (a[0] / l, a[1] / l, a[2] / l) if l > 1e-12 else (0.0, 0.0, 0.0)


def storey_of(el):
    c = uel.get_container(el)
    while c is not None and not c.is_a("IfcBuildingStorey"):
        c = uel.get_aggregate(c)
    return c


def is_external(el):
    for pset in ("Pset_WallCommon", "Pset_SlabCommon", "Pset_ColumnCommon", "Pset_CoveringCommon"):
        v = uel.get_pset(el, pset, "IsExternal")
        if v is not None:
            return bool(v)
    return None


def materials(el):
    m = uel.get_material(el)
    if m is None:
        return []
    names = []
    for attr in ("Name",):
        if hasattr(m, attr) and getattr(m, attr):
            names.append(m.Name)
    for sub_ in ("MaterialLayers", "MaterialConstituents", "Materials"):
        for x in (getattr(m, sub_, None) or []):
            mat = getattr(x, "Material", x)
            if getattr(mat, "Name", None):
                names.append(mat.Name)
    if m.is_a("IfcMaterialLayerSetUsage"):
        for x in m.ForLayerSet.MaterialLayers:
            if x.Material:
                names.append(x.Material.Name)
    return sorted(set(names))


def collect_geometry(model, classes):
    """Повертає {guid: (element, verts_mm, faces)} — світові координати у мм."""
    st = ifcopenshell.geom.settings()
    st.set("use-world-coords", True)
    out, failed = {}, []
    elems = []
    for c in classes:
        try:
            elems += model.by_type(c)
        except RuntimeError:
            pass
    seen = set()
    for el in elems:
        if el.GlobalId in seen or not getattr(el, "Representation", None):
            continue
        seen.add(el.GlobalId)
        try:
            sh = ifcopenshell.geom.create_shape(st, el)
            g = sh.geometry
            v = g.verts
            verts = [(v[i] * 1000.0, v[i + 1] * 1000.0, v[i + 2] * 1000.0) for i in range(0, len(v), 3)]
            fc = g.faces
            faces = [(fc[i], fc[i + 1], fc[i + 2]) for i in range(0, len(fc), 3)]
            out[el.GlobalId] = (el, verts, faces)
        except Exception as e:  # noqa: BLE001
            failed.append({"guid": el.GlobalId, "class": el.is_a(), "error": str(e)[:200]})
    return out, failed


def extract_faces(geo, min_area_m2=0.5, include_horizontal=False, local_origin=None):
    """Кластеризує копланарні трикутники всіх елементів у плоскі грані з отворами."""
    groups = defaultdict(list)           # ключ площини → [(guid, tri3d)]
    normals = {}
    for guid, (el, verts, faces) in geo.items():
        for (a, b, c) in faces:
            p, q, r = verts[a], verts[b], verts[c]
            n = cross(sub(q, p), sub(r, p))
            area2 = math.sqrt(dot(n, n))
            if area2 < 1.0:              # < 0,5 мм²
                continue
            n = norm(n)
            vertical_face = abs(n[2]) < 0.02
            horizontal_face = abs(n[2]) > 0.98
            if not vertical_face and not (include_horizontal and horizontal_face):
                continue                  # похилі — не підтримуються в MVP
            nk = (round(n[0], 2), round(n[1], 2), round(n[2], 2))
            d = dot(n, p)
            key = (nk, round(d / 2.0))   # допуск площини 2 мм
            groups[key].append((guid, (p, q, r)))
            normals[key] = n
    if local_origin is None:
        xs = [v[0] for (_, vs, _) in geo.values() for v in vs] or [0]
        ys = [v[1] for (_, vs, _) in geo.values() for v in vs] or [0]
        local_origin = (math.floor(min(xs) / 1000) * 1000, math.floor(min(ys) / 1000) * 1000, 0.0)
    # центр будівлі для підказки «назовні»
    allp = [v for (_, vs, _) in geo.values() for v in vs]
    cx = sum(p[0] for p in allp) / max(1, len(allp))
    cy = sum(p[1] for p in allp) / max(1, len(allp))
    result = []
    for key, tris in groups.items():
        n = normals[key]
        if abs(n[2]) > 0.98:
            V = (0.0, 1.0, 0.0); U = norm(cross(V, n))
        else:
            V = (0.0, 0.0, 1.0); U = norm(cross(V, n))
        V = norm(cross(n, U))
        o = tris[0][1][0]
        polys, guids = [], set()
        for guid, (p, q, r) in tris:
            pts = [(dot(sub(x, o), U), dot(sub(x, o), V)) for x in (p, q, r)]
            pg = Polygon(pts)
            if pg.area > 1.0:
                polys.append(pg.buffer(0.05, join_style=2))
            guids.add(guid)
        if not polys:
            continue
        merged = unary_union(polys).buffer(-0.05, join_style=2)
        comps = list(merged.geoms) if isinstance(merged, MultiPolygon) else [merged]
        for comp in comps:
            comp = comp.simplify(0.5)
            if comp.is_empty or comp.area * 1e-6 < min_area_m2:
                continue
            minx, miny, maxx, maxy = comp.bounds
            origin = (o[0] + U[0] * minx + V[0] * miny, o[1] + U[1] * minx + V[1] * miny, o[2] + U[2] * minx + V[2] * miny)
            def loc(c):
                return [[round(x - minx, 2), round(y - miny, 2)] for (x, y) in list(c.coords)[:-1]]
            # GUID-и, трикутники яких лежать у цій компоненті
            comp_guids = sorted({g for g, (p, q, r) in tris
                                 if comp.buffer(1).contains(Polygon([(dot(sub(x, o), U), dot(sub(x, o), V)) for x in (p, q, r)]).centroid)})
            centre = (origin[0] + U[0] * (maxx - minx) / 2, origin[1] + U[1] * (maxx - minx) / 2)
            outward = dot((centre[0] - cx, centre[1] - cy, 0.0), n) > 0 if abs(n[2]) < 0.5 else None
            result.append({
                "normal": [round(c, 4) for c in n], "U": [round(c, 6) for c in U], "V": [round(c, 6) for c in V],
                "origin_world_mm": [round(c, 2) for c in origin],
                "origin": [round(origin[0] - local_origin[0], 2), round(origin[1] - local_origin[1], 2), round(origin[2] - local_origin[2], 2)],
                "width_mm": round(maxx - minx, 1), "height_mm": round(maxy - miny, 1),
                "area_m2": round(comp.area * 1e-6, 3), "holes": len(comp.interiors),
                "outer": loc(comp.exterior), "holes_uv": [loc(h) for h in comp.interiors],
                "source_guids": comp_guids, "outward_hint": outward,
                "orientation": "horizontal" if abs(n[2]) > 0.98 else "vertical",
            })
    result.sort(key=lambda f: (-f["area_m2"], f["origin_world_mm"]))
    for i, f in enumerate(result, 1):
        f["face_id"] = f"F{i:03d}"
        f["geom_hash"] = hashlib.sha1(json.dumps([f["outer"], f["holes_uv"], f["normal"]]).encode()).hexdigest()[:16]
    return result, local_origin


def element_meta(model, guids):
    out = {}
    for g in guids:
        el = model.by_guid(g)
        st = storey_of(el)
        out[g] = {"class": el.is_a(), "name": el.Name, "storey": st.Name if st else None,
                  "is_external": is_external(el), "materials": materials(el)}
    return out


def cmd_audit(args):
    path = args.ifc
    info = {"tool": "Facade Optimizer fo_ifc.py audit", "generated_at": dt.datetime.now().isoformat(timespec="seconds"),
            "note": "Аудит лише для читання. Кандидати граней — підказки; зовнішню грань, бік і допустимість підтверджує архітектор."}
    st = os.stat(path)
    info["file"] = {"path": os.path.abspath(path), "size_bytes": st.st_size,
                    "modified": dt.datetime.fromtimestamp(st.st_mtime).isoformat(timespec="seconds"), "sha256": sha256(path)}
    model = ifcopenshell.open(path)
    info["schema"] = model.schema
    hdr = model.header
    info["header"] = {"file_name": getattr(hdr.file_name, "name", None), "time_stamp": getattr(hdr.file_name, "time_stamp", None),
                      "originating_system": getattr(hdr.file_name, "originating_system", None),
                      "description": list(getattr(hdr.file_description, "description", []) or [])}
    scale = uunit.calculate_unit_scale(model)      # одиниця довжини проєкту → метри
    info["units"] = {"length_unit_to_m": scale, "length_unit": "mm" if abs(scale - 0.001) < 1e-9 else ("m" if abs(scale - 1) < 1e-9 else str(scale))}
    proj = model.by_type("IfcProject")
    info["project"] = proj[0].Name if proj else None
    spatial = []
    for b in model.by_type("IfcBuilding"):
        sts = [s for s in model.by_type("IfcBuildingStorey") if storey_of(s) is None or True]
        spatial.append({"building": b.Name, "guid": b.GlobalId})
    info["buildings"] = spatial
    info["storeys"] = sorted([{"name": s.Name, "guid": s.GlobalId, "elevation_mm": round((s.Elevation or 0) * scale * 1000, 1)}
                              for s in model.by_type("IfcBuildingStorey")], key=lambda x: x["elevation_mm"])
    counts = defaultdict(int)
    for e in model.by_type("IfcProduct"):
        counts[e.is_a()] += 1
    info["class_counts"] = dict(sorted(counts.items(), key=lambda kv: -kv[1]))
    info["materials"] = sorted({m.Name for m in model.by_type("IfcMaterial") if m.Name})
    georef = {}
    if model.schema != "IFC2X3":
        for mc in model.by_type("IfcMapConversion"):
            georef = {"eastings": mc.Eastings, "northings": mc.Northings, "height": mc.OrthogonalHeight,
                      "x_axis_abscissa": mc.XAxisAbscissa, "x_axis_ordinate": mc.XAxisOrdinate, "scale": mc.Scale}
    info["georeference"] = georef or None
    reps = defaultdict(int)
    for r in model.by_type("IfcShapeRepresentation"):
        reps[r.RepresentationType or "None"] += 1
    info["representation_types"] = dict(reps)
    classes = args.classes.split(",") if args.classes else DEFAULT_FACE_CLASSES
    geo, failed = collect_geometry(model, classes)
    faces, lo = extract_faces(geo, args.min_area, args.include_horizontal)
    meta = element_meta(model, {g for f in faces for g in f["source_guids"]})
    info["local_origin_mm"] = lo
    info["geometry_failed"] = failed
    info["face_candidates"] = []
    for f in faces:
        ext = [meta[g]["is_external"] for g in f["source_guids"]]
        info["face_candidates"].append({
            "face_id": f["face_id"], "orientation": f["orientation"], "normal": f["normal"],
            "area_m2": f["area_m2"], "width_mm": f["width_mm"], "height_mm": f["height_mm"], "holes": f["holes"],
            "outward_hint": f["outward_hint"],
            "is_external_hint": (True if ext and all(e is True for e in ext) else (False if ext and all(e is False for e in ext) else None)),
            "storeys": sorted({meta[g]["storey"] for g in f["source_guids"] if meta[g]["storey"]}),
            "classes": sorted({meta[g]["class"] for g in f["source_guids"]}),
            "materials": sorted({m for g in f["source_guids"] for m in meta[g]["materials"]}),
            "source_guids": f["source_guids"], "origin_world_mm": f["origin_world_mm"], "geom_hash": f["geom_hash"]})
    info["summary"] = {"face_candidates": len(faces), "outward": sum(1 for f in faces if f["outward_hint"]),
                       "elements_with_geometry": len(geo), "elements_failed": len(failed)}
    with open(args.output, "w", encoding="utf-8") as fh:
        json.dump(info, fh, ensure_ascii=False, indent=1)
    print(f"Аудит: {args.output} — граней-кандидатів {len(faces)}, назовні {info['summary']['outward']}, помилок геометрії {len(failed)}")


def cmd_faces(args):
    model = ifcopenshell.open(args.ifc)
    classes = args.classes.split(",") if args.classes else DEFAULT_FACE_CLASSES
    geo, failed = collect_geometry(model, classes)
    faces, lo = extract_faces(geo, args.min_area, args.include_horizontal)
    meta = element_meta(model, {g for f in faces for g in f["source_guids"]})
    want = set(args.face_ids.split(",")) if args.face_ids else None
    scale = uunit.calculate_unit_scale(model)
    storeys = sorted({round((s.Elevation or 0) * scale * 1000, 1) for s in model.by_type("IfcBuildingStorey")})
    out = []
    for f in faces:
        if want and f["face_id"] not in want:
            continue
        if args.outward_only and not f["outward_hint"]:
            continue
        if args.external_only and not all(meta[g]["is_external"] for g in f["source_guids"]):
            continue
        locked_v = []
        if args.lock_storeys and f["orientation"] == "vertical":
            z0 = f["origin_world_mm"][2]
            locked_v = [round(z - z0, 1) for z in storeys if 1 < z - z0 < f["height_mm"] - 1]
        out.append({
            "face_id": f["face_id"], "source_guids": f["source_guids"],
            "building": args.building, "section": args.section,
            "storey": ",".join(sorted({meta[g]["storey"] for g in f["source_guids"] if meta[g]["storey"]})),
            "zone_id": args.zone or "", "material_group": args.material_group or "",
            "origin": f["origin"], "u": f["U"], "v": f["V"], "n": f["normal"],
            "regions": [{"outer": f["outer"], "holes": f["holes_uv"]}],
            "facade_offset": args.facade_offset, "locked_seams_v": locked_v, "geom_hash": f["geom_hash"]})
    doc = {"schema": "fo.faces/1", "units": "mm", "source_file": os.path.abspath(args.ifc),
           "local_origin_mm": lo, "faces": out}
    with open(args.output, "w", encoding="utf-8") as fh:
        json.dump(doc, fh, ensure_ascii=False, indent=1)
    print(f"Грані: {args.output} — {len(out)} шт.")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sp = ap.add_subparsers(dest="cmd", required=True)
    for name in ("audit", "faces"):
        p = sp.add_parser(name)
        p.add_argument("ifc")
        p.add_argument("-o", "--output", required=True)
        p.add_argument("--classes", help="класи IFC через кому")
        p.add_argument("--min-area", type=float, default=0.5, help="мін. площа грані, м²")
        p.add_argument("--include-horizontal", action="store_true")
        if name == "faces":
            p.add_argument("--face-ids")
            p.add_argument("--outward-only", action="store_true")
            p.add_argument("--external-only", action="store_true")
            p.add_argument("--lock-storeys", action="store_true", help="горизонтальні шви на рівнях поверхів")
            p.add_argument("--zone"); p.add_argument("--material-group")
            p.add_argument("--building", default=""); p.add_argument("--section", default="")
            p.add_argument("--facade-offset", type=float, default=0.0, help="винос облицювання від грані, мм")
    args = ap.parse_args()
    if not os.path.isfile(args.ifc):
        print(f"Файл не знайдено або немає доступу: {args.ifc}", file=sys.stderr)
        sys.exit(2)
    (cmd_audit if args.cmd == "audit" else cmd_faces)(args)


if __name__ == "__main__":
    main()
