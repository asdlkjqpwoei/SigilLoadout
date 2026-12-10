cmake_minimum_required(VERSION 4.2)
set(CMAKE_CONFIGURATION_TYPES "${SL_CONFIGURATION}" CACHE STRING "Runtime build configuration" FORCE)
project(SigilLoadoutRuntime LANGUAGES C CXX)
include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/Toolchain.cmake")

set(_engine "${SL_UPSTREAM}/GBFR.SigilLoadout.Native")
set(_generated "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(_layout "${_generated}/layout_resolver.cpp")
set(_layout_source "${_engine}/src/layout_resolver.cpp")
set(_layout_patch "${CMAKE_CURRENT_SOURCE_DIR}/LayoutResolver.patch")
find_package(Git REQUIRED)

add_custom_command(
	OUTPUT "${_layout}"
	COMMAND "${CMAKE_COMMAND}" -E make_directory "${_generated}"
	COMMAND "${CMAKE_COMMAND}" -E copy "${_layout_source}" "${_layout}"
	COMMAND "${CMAKE_COMMAND}" -E env --unset=GIT_DIR --unset=GIT_WORK_TREE
		"GIT_CEILING_DIRECTORIES=${CMAKE_CURRENT_BINARY_DIR}"
		"${GIT_EXECUTABLE}" -C "${_generated}" apply --ignore-space-change "${_layout_patch}"
	DEPENDS "${_layout_source}" "${_layout_patch}"
	VERBATIM
)

add_custom_command(
	OUTPUT "${_generated}/exclusive_table.inc"
	COMMAND "${CMAKE_COMMAND}" -E make_directory "${_generated}"
	COMMAND "${CMAKE_COMMAND}" "-DINPUT=${SL_STOCK_ASSETS}/sigils.chara.json"
		"-DOUTPUT=${_generated}/exclusive_table.inc" -P "${CMAKE_CURRENT_SOURCE_DIR}/GenerateExclusives.cmake"
	DEPENDS "${SL_STOCK_ASSETS}/sigils.chara.json" GenerateExclusives.cmake
	VERBATIM
)

add_library(Runtime SHARED
	Game.cpp
	GameSession.cpp
	MasteryRuntime.cpp
	"${_generated}/exclusive_table.inc"
	"${_engine}/src/exports.cpp"
	"${_layout}"
	"${_engine}/src/runtime.cpp"
	"${_engine}/src/runtime_state.cpp"
	"${_engine}/src/safe_game_access.cpp"
	"${_engine}/src/selection_store.cpp"
	"${_engine}/src/skill_hooks.cpp"
	"${_engine}/src/table_slot.cpp"
	"${_engine}/src/template_loadout.cpp"
	"${_engine}/third_party/safetyhook.cpp"
	"${_engine}/third_party/Zydis.c"
)
string(TOUPPER "${SL_CONFIGURATION}" _config)
set(_qjs_sources
	"${SL_QUICKJS}/cutils.c"
	"${SL_QUICKJS}/libregexp.c"
	"${SL_QUICKJS}/libunicode.c"
	"${SL_QUICKJS}/quickjs.c"
	"${SL_QUICKJS}/xsum.c"
)
set_source_files_properties(${_qjs_sources} PROPERTIES COMPILE_OPTIONS /W0)
add_executable(PrepareAssets
	"${SL_SOURCE_ROOT}/src/Core/PrepareAssets.cpp"
	"${SL_SOURCE_ROOT}/src/Core/FrontendBuild.cpp"
	"${SL_SOURCE_ROOT}/src/Core/FrontendBuild.h"
	${_qjs_sources}
)
set_target_properties(PrepareAssets PROPERTIES
	C_STANDARD 11
	C_STANDARD_REQUIRED ON
	"RUNTIME_OUTPUT_DIRECTORY_${_config}" "${CMAKE_CURRENT_BINARY_DIR}/bin")
sigil_use_files(PrepareAssets)
target_include_directories(PrepareAssets SYSTEM PRIVATE "${SL_QUICKJS}")
target_compile_definitions(PrepareAssets PRIVATE _WIN32_WINNT=0x0601)
target_link_options(PrepareAssets PRIVATE /STACK:33554432)

set_target_properties(Runtime PROPERTIES OUTPUT_NAME "SigilLoadout.Game"
	"RUNTIME_OUTPUT_DIRECTORY_${_config}" "${CMAKE_CURRENT_BINARY_DIR}/bin")
sigil_use_core(Runtime)
target_compile_definitions(Runtime PRIVATE GBFR20_NATIVE_EXPORTS)
target_include_directories(Runtime PRIVATE "${_generated}" "${_engine}" "${_engine}/third_party")
set_source_files_properties("${_engine}/third_party/Zydis.c" "${_engine}/third_party/safetyhook.cpp" PROPERTIES COMPILE_OPTIONS /W0)
