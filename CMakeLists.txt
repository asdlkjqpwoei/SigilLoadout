cmake_minimum_required(VERSION 4.2)
set(CMAKE_CONFIGURATION_TYPES "Debug;Release" CACHE STRING "Supported build configurations" FORCE)
set(CMAKE_SUPPRESS_REGENERATION ON)
project(SigilLoadout VERSION 1.0.0 LANGUAGES C CXX)

include(cmake/Toolchain.cmake)

find_program(SL_GO_EXECUTABLE NAMES go NO_CACHE)
if(NOT SL_GO_EXECUTABLE)
	message(FATAL_ERROR "A local Go installation is required. Add its bin directory to PATH and configure again.")
endif()

include(cmake/Dependencies.cmake)

set(SL_MOD_ID "GBFR.SigilLoadout.WinUI")
set(SL_MOD_DESTINATION "Mods/${SL_MOD_ID}")
set(SL_RUN_DIRECTORY "${CMAKE_BINARY_DIR}/run")
set(SL_RELEASE "${CMAKE_BINARY_DIR}/upstream-release")
set(SL_RELEASE_ASSETS "${SL_RELEASE}/GBFR.SigilLoadout/assets")
set(SL_ASSET_DIRECTORY "" CACHE PATH "Extracted assets from Sigil Loadout v0.10.5")
find_program(SL_DOTNET dotnet REQUIRED)

add_custom_command(
	OUTPUT "${SL_RELEASE}/.extracted"
	COMMAND "${CMAKE_COMMAND}" "-DOUTPUT=${SL_RELEASE}" "-DASSET_SOURCE=${SL_ASSET_DIRECTORY}"
		-P "${PROJECT_SOURCE_DIR}/presentation/FetchAssets.cmake"
	COMMAND "${CMAKE_COMMAND}" -E touch "${SL_RELEASE}/.extracted"
	DEPENDS presentation/FetchAssets.cmake
	VERBATIM
)

set(SL_WINDOW_ICON "${SL_UPSTREAM}/SigilLoadout/icon.ico")
configure_file(src/Desktop/Desktop.rc.in Desktop.rc @ONLY)
add_executable(SigilLoadout WIN32 src/Desktop/Desktop.cpp "${CMAKE_CURRENT_BINARY_DIR}/Desktop.rc")
set_target_properties(SigilLoadout PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${SL_RUN_DIRECTORY}")
sigil_use_core(SigilLoadout)
sigil_use_desktop_commands(SigilLoadout)
target_link_libraries(SigilLoadout PRIVATE comctl32 dwmapi)
target_link_options(SigilLoadout PRIVATE "/MANIFEST:EMBED" "/MANIFESTINPUT:${PROJECT_SOURCE_DIR}/src/Desktop/Desktop.manifest")

include(presentation/Presentation.cmake)
include(cmake/WinUI.cmake)
include(cmake/GamePayload.cmake)

set(_payload "${SL_RUN_DIRECTORY}/$<CONFIG>/.payload")
add_custom_command(
	OUTPUT "${_payload}"
	BYPRODUCTS "${SL_RUN_DIRECTORY}/$<CONFIG>/SigilLoadout.Game.dll"
		"${SL_RUN_DIRECTORY}/$<CONFIG>/SigilActionCodec.exe"
	COMMAND "${CMAKE_COMMAND}" -E make_directory "${SL_RUN_DIRECTORY}/$<CONFIG>"
	COMMAND "${CMAKE_COMMAND}" -E copy_directory "${SL_BUNDLE}" "${SL_RUN_DIRECTORY}/$<CONFIG>"
	COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${SL_NATIVE_DLL}" "${SL_ADAPTER_DLL}"
		"${SL_ADAPTER_DEPS}" ${SL_WINUI_RUNTIME} "${SL_MOD_CONFIG}" "${SL_RUN_DIRECTORY}/$<CONFIG>"
	COMMAND "${CMAKE_COMMAND}" -E touch "${_payload}"
	DEPENDS "${SL_NATIVE_DLL}" "${SL_ADAPTER_DLL}" "${SL_ADAPTER_DEPS}" ${SL_WINUI_RUNTIME}
		"${SL_MOD_CONFIG}" "${SL_BUNDLE}/ui/index.html" "${SL_BUNDLE}/assets/sigils.yaml" "${SL_BUNDLE}/SigilActionCodec.exe"
	VERBATIM
)
target_sources(SigilLoadout PRIVATE "${_payload}")

add_executable(SigilLoadoutTest
	src/Test/CoreTests.cpp
	src/Test/ImportTests.cpp
	src/Test/Main.cpp
	src/Test/Tests.h
)
sigil_use_core(SigilLoadoutTest)
sigil_use_desktop_commands(SigilLoadoutTest)
enable_testing()
add_test(NAME StateAndTables COMMAND SigilLoadoutTest)

install(TARGETS SigilLoadout RUNTIME DESTINATION "${SL_MOD_DESTINATION}")
install(FILES "${SL_NATIVE_DLL}" "${SL_ADAPTER_DLL}" "${SL_ADAPTER_DEPS}" ${SL_WINUI_RUNTIME}
	"${SL_MOD_CONFIG}" "${SL_UPSTREAM}/LICENSE" DESTINATION "${SL_MOD_DESTINATION}")
install(DIRECTORY "${SL_BUNDLE}/" DESTINATION "${SL_MOD_DESTINATION}")

include(cmake/VisualStudio.cmake)
