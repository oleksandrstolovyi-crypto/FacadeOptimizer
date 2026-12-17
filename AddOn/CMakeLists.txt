# Facade Optimizer — Add-On для Archicad 25 (Windows, Visual Studio 2019 / toolset v142).
# Основа: офіційний шаблон GRAPHISOFT archicad-addon-cmake (Tools/).
# Збірка: див. README_BUILD.md
cmake_minimum_required (VERSION 3.19)

include (Tools/CMakeCommon.cmake)

set_property (GLOBAL PROPERTY USE_FOLDERS ON)
set (AC_API_DEVKIT_DIR "$ENV{AC_API_DEVKIT_DIR}" CACHE PATH "API DevKit directory.")

if (NOT DEFINED AC_VERSION)
	set (AC_VERSION 25)
endif ()
if (NOT AC_VERSION EQUAL 25)
	message (WARNING "Плагін написано й перевірено за API Archicad 25. AC_VERSION=${AC_VERSION} не перевірявся.")
endif ()

message (STATUS "Archicad Version: ${AC_VERSION}")
SetGlobalCompilerDefinitions (${AC_VERSION})

ReadConfigJson ()
set (AC_ADDON_LANGUAGE "${addOnDefaultLanguage}" CACHE STRING "Add-On language code.")

project (${addOnName}-${AC_VERSION})

set (AC_ADDON_FOR_DISTRIBUTION OFF CACHE BOOL "")

set (AddOnSourcesFolder Src)
set (AddOnResourcesFolder .)
set (PCH_HEADER "Src/PrecompiledHeader.hpp")

GenerateAddOnProject (FacadeOptimizerAddOn ${AC_VERSION} "${AC_API_DEVKIT_DIR}" ${AddOnSourcesFolder} ${AddOnResourcesFolder} ${AC_ADDON_LANGUAGE} ${addOnDefaultLanguage} ${PCH_HEADER})

# Ядро оптимізації (C++17, без залежностей від Archicad): ../Core
add_subdirectory (${CMAKE_CURRENT_LIST_DIR}/../Core ${CMAKE_BINARY_DIR}/fo_core)
target_link_libraries (FacadeOptimizerAddOn PRIVATE fo_core)
target_compile_features (FacadeOptimizerAddOn PUBLIC cxx_std_17)
if (WIN32)
	# /WX- : шаблон вмикає /W4 /WX; попередження не повинні зупиняти першу збірку.
	# /utf-8 : українські рядки у вихідному коді.
	target_compile_options (FacadeOptimizerAddOn PRIVATE /WX- /utf-8 /wd4100 /wd4996)
	target_compile_options (fo_core PRIVATE /utf-8 /EHsc)
endif ()
