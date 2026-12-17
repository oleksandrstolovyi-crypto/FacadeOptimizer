# Ядро, CLI і тести Facade Optimizer (без Archicad).
# Збірка Add-On для Archicad 25 — окремо, див. AddOn/README_BUILD.md
cmake_minimum_required (VERSION 3.16)
project (FacadeOptimizerCore CXX)

set (CMAKE_CXX_STANDARD 17)
set (CMAKE_CXX_STANDARD_REQUIRED ON)

add_subdirectory (Core)

add_executable (fo_cli CLI/main.cpp)
target_link_libraries (fo_cli PRIVATE fo_core)

enable_testing ()
add_executable (fo_tests Tests/tests.cpp)
target_link_libraries (fo_tests PRIVATE fo_core)
add_test (NAME fo_tests COMMAND fo_tests)
