# Синтетичний приклад (НЕ модель UACHG)

`synthetic_building.ifc` згенеровано скриптом `IfcAdapter/make_synthetic_ifc.py`: умовна будівля 12 × 8 м, два поверхи по 3,1 м,
стіни 300 мм з вікнами 1500×1500 і дверима, поворот 30°, великі абсолютні координати. Розміри довільні.

```
python ../../IfcAdapter/fo_ifc.py audit synthetic_building.ifc -o input_audit.json
python ../../IfcAdapter/fo_ifc.py faces synthetic_building.ifc -o faces.json --outward-only --min-area 5 --facade-offset 150
fo_cli --faces faces.json --catalog ../../catalog/catalog.json --params params.json --out report
```

Цифри у `report/` показують роботу алгоритму на синтетиці й не є оцінкою економії для UACHG.
