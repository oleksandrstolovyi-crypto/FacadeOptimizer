"""Генерує ЯВНО СИНТЕТИЧНУ IFC-модель для тестів Facade Optimizer.

Це не модель UACHG: розміри довільні. Будинок 12 × 8 м, 2 поверхи по 3,1 м,
зовнішні стіни 300 мм із вікнами та дверима (IfcOpeningElement + IfcRelVoidsElement),
поворот усієї будівлі на 30° і зміщення від початку координат — для перевірки трансформацій.

    python make_synthetic_ifc.py synthetic_building.ifc
"""
import math
import sys

import ifcopenshell
import ifcopenshell.api as api
import ifcopenshell.util.placement


def main(out):
    f = api.run("project.create_file", version="IFC4")
    proj = api.run("root.create_entity", f, ifc_class="IfcProject", name="SYNTHETIC — не UACHG")
    api.run("unit.assign_unit", f, length={"is_metric": True, "raw": "MILLIMETERS"})
    ctx = api.run("context.add_context", f, context_type="Model")
    body = api.run("context.add_context", f, context_type="Model", context_identifier="Body",
                   target_view="MODEL_VIEW", parent=ctx)
    site = api.run("root.create_entity", f, ifc_class="IfcSite", name="Synthetic site")
    bld = api.run("root.create_entity", f, ifc_class="IfcBuilding", name="SYN-B1")
    api.run("aggregate.assign_object", f, relating_object=proj, products=[site])
    api.run("aggregate.assign_object", f, relating_object=site, products=[bld])

    ang = math.radians(30)
    ca, sa = math.cos(ang), math.sin(ang)
    base = (250000.0, 410000.0)          # великі абсолютні координати
    def place(x, y, z, rot=0.0):
        a = ang + rot
        m = [[math.cos(a), -math.sin(a), 0, base[0] + x * ca - y * sa],
             [math.sin(a), math.cos(a), 0, base[1] + x * sa + y * ca],
             [0, 0, 1, z], [0, 0, 0, 1]]
        return m

    L, D, T = 12000.0, 8000.0, 300.0
    H = 3100.0
    for s in range(2):
        st = api.run("root.create_entity", f, ifc_class="IfcBuildingStorey", name=f"Поверх {s + 1}")
        st.Elevation = s * H
        api.run("aggregate.assign_object", f, relating_object=bld, products=[st])
        # чотири стіни по периметру: (x0,y0, напрям, довжина)
        walls = [(0, 0, 0.0, L), (L, 0, math.pi / 2, D), (L, D, math.pi, L), (0, D, -math.pi / 2, D)]
        for wi, (x0, y0, rot, length) in enumerate(walls):
            w = api.run("root.create_entity", f, ifc_class="IfcWall", name=f"Стіна {s + 1}.{wi + 1}")
            api.run("spatial.assign_container", f, relating_structure=st, products=[w])
            rep = api.run("geometry.add_wall_representation", f, context=body, length=length / 1000, height=H / 1000, thickness=T / 1000)
            api.run("geometry.assign_representation", f, product=w, representation=rep)
            api.run("geometry.edit_object_placement", f, product=w, matrix=place(x0, y0, s * H, rot), is_si=False)
            pset = api.run("pset.add_pset", f, product=w, name="Pset_WallCommon")
            api.run("pset.edit_pset", f, pset=pset, properties={"IsExternal": True})
            # прорізи: вікна, на 1-му поверсі стіни 1 — ще двері
            ops = []
            n = int(length // 3000)
            for k in range(n):
                cx = (k + 0.5) * length / n
                ops.append((cx - 750, 900, 1500, 1500))          # x, z, ширина, висота
            if s == 0 and wi == 0:
                ops[0] = (ops[0][0] + 200, 0, 1000, 2200)        # двері
            for (ox, oz, ow, oh) in ops:
                op = api.run("root.create_entity", f, ifc_class="IfcOpeningElement", name="Проріз")
                orep = api.run("geometry.add_wall_representation", f, context=body, length=ow / 1000, height=oh / 1000, thickness=(T + 200) / 1000)
                api.run("geometry.assign_representation", f, product=op, representation=orep)
                # локальна точка прорізу в системі стіни
                a = ang + rot
                lx = x0 + ox * math.cos(rot) - (-100) * math.sin(rot)
                ly = y0 + ox * math.sin(rot) + (-100) * math.cos(rot)
                m = [[math.cos(a), -math.sin(a), 0, base[0] + lx * ca - ly * sa],
                     [math.sin(a), math.cos(a), 0, base[1] + lx * sa + ly * ca],
                     [0, 0, 1, s * H + oz], [0, 0, 0, 1]]
                api.run("geometry.edit_object_placement", f, product=op, matrix=m, is_si=False)
                api.run("feature.add_feature", f, feature=op, element=w)
    f.write(out)
    print("OK:", out)


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else "synthetic_building.ifc")
