# Facade Optimizer — інструкція збірки Add-On для Archicad 25 (для IT)

Документ для того, хто збирає плагін. Архітекторові потрібен лише готовий файл `FacadeOptimizer.apx`.

## Що потрібно (Windows 10/11 x64)

| Компонент | Версія | Примітка |
|---|---|---|
| Visual Studio | 2019 або 2022 | Робоче навантаження «Desktop development with C++». У VS 2022 додатково поставити компонент **MSVC v142 — VS 2019 C++ x64/x86 build tools** (для Archicad 25 потрібен саме toolset v142) |
| CMake | 3.19+ | Додати в PATH |
| Python | 3.10+ | Додати в PATH (компіляція ресурсів) |
| Git | будь-яка | — |
| Archicad 25 API Development Kit | 25.3002 | Скрипт збірки завантажує його сам з GitHub GRAPHISOFT. Або вкажіть локальну копію |
| Archicad 25 | встановлений | Для перевірки результату |

Доступ в інтернет потрібен лише для автоматичного завантаження DevKit (`github.com/GRAPHISOFT/archicad-api-devkit`).

## Збірка

Структура репозиторію: `Core/` (ядро, C++17), `AddOn/` (плагін), `Tools/` у `AddOn/` — офіційні інструменти GRAPHISOFT `archicad-addon-cmake-tools`.

```bat
cd FacadeOptimizer\AddOn
python Tools\BuildAddOn.py --configFile config.json --acVersion 25 --buildConfig Release --package
```

Скрипт:
1. завантажує DevKit 25.3002 у `AddOn\Build\...`;
2. генерує проєкт Visual Studio з toolset v142;
3. компілює ресурси (`RINT\*.grc`, `RFIX\*.grc`) і C++ (плагін + `Core`);
4. кладе `FacadeOptimizer.apx` у `AddOn\Build\25\INT\Release\` (точний шлях скрипт виводить у кінці) і, з `--package`, архів у `AddOn\Build\Package`.

Якщо DevKit уже встановлено локально:

```bat
python Tools\BuildAddOn.py --configFile config.json --acVersion 25 --devKitPath "C:\Program Files\GRAPHISOFT\API Development Kit 25.3002" --buildNum 3002 --buildConfig Release
```

Ручна збірка (без скрипта):

```bat
cmake -B Build -G "Visual Studio 16 2019" -A x64 -T v142 -DAC_VERSION=25 -DAC_API_DEVKIT_DIR="<шлях до DevKit>\Support"
cmake --build Build --config Release
```

## MDID — ідентифікатор Add-On

У `RFIX\AddOnFix.grc` стоїть тимчасовий `MDID 1 / 1`. Для постійного використання в бюро зареєструйтеся на порталі розробників GRAPHISOFT (безкоштовно), отримайте **Developer ID** і впишіть його та будь-який унікальний **Local ID**. Однаковий MDID у двох різних Add-On не дасть Archicad завантажити один із них.

## Встановлення в Archicad 25

1. Archicad → **Параметри → Менеджер Add-On** (Options → Add-On Manager) → **Додати…** → вибрати `FacadeOptimizer.apx`.
   Або скопіювати `.apx` у `C:\Program Files\GRAPHISOFT\ARCHICAD 25\Add-Ons\` і перезапустити Archicad.
2. Скопіювати `catalog\catalog.json` у `Документи\FacadeOptimizer\catalog.json` (шлях можна змінити в діалозі).
3. Команда з'явиться в меню **Параметри → Facade Optimizer…**.

Python, IfcOpenShell та інші бібліотеки на робочому місці архітектора **не потрібні**: ядро вкомпільоване в `.apx`.

## Що перевірено, а що — ні

| Перевірка | Стан |
|---|---|
| Ядро (розкладка, розкрій, облік, звіти): збірка GCC 13 + 357 автотестів | ✅ пройдено |
| Ядро: компіляція під Windows-ціль (MinGW-w64, `-Wall`) | ✅ без помилок і попереджень |
| Код плагіна (`Src\*.cpp`): синтаксис і назви API проти заголовків DevKit 25.3002 (clang, ціль Windows) | ✅ без помилок у нашому коді |
| Компіляція в MSVC v142, лінкування з бібліотеками DevKit, компіляція ресурсів `.grc` | ❌ не виконувалось — потрібна Windows-машина |
| Завантаження в Archicad 25, вигляд діалогу, створення Morph, властивості, Undo | ❌ не перевірено |

Найімовірніші місця для доопрацювання після першої збірки:
- **Попередження MSVC /W4** — шаблон робить їх помилками; у `CMakeLists.txt` уже вимкнено `/WX`.
- **Макет діалогу** (`RINT\FacadeOptimizer.grc`) — координати підібрані без перегляду; можливо, доведеться зсунути елементи.
- **Висота Morph** — тіло будується у світових координатах відносно поверху вихідної стіни (`tranmat`, `level = 0`). Якщо панелі опиняться зміщеними по висоті на відмітку поверху, змініть розрахунок `base.z` у `FoBridge.cpp` → `BuildPrismBody`.
- **Властивості** записуються, лише якщо Morph за замовчуванням має класифікацію. Інакше ID панелі буде в полі ID, а повна таблиця — у звітах.

Якщо збірка падає — надішліть повний текст помилки з вікна Output Visual Studio.
