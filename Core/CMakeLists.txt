# fo_core — статична бібліотека ядра. Використовується CLI, тестами й Add-On.
file (GLOB FO_CORE_SRC ${CMAKE_CURRENT_LIST_DIR}/src/*.cpp)
file (GLOB CLIPPER_SRC ${CMAKE_CURRENT_LIST_DIR}/third_party/Clipper2Lib/src/*.cpp)

add_library (fo_core STATIC ${FO_CORE_SRC} ${CLIPPER_SRC})
target_include_directories (fo_core PUBLIC
	${CMAKE_CURRENT_LIST_DIR}/include
	${CMAKE_CURRENT_LIST_DIR}/third_party
	${CMAKE_CURRENT_LIST_DIR}/third_party/Clipper2Lib/include)
target_compile_features (fo_core PUBLIC cxx_std_17)
if (MSVC)
	target_compile_options (fo_core PRIVATE /utf-8 /W3)
else ()
	target_compile_options (fo_core PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif ()
