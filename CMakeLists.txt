cmake_minimum_required(VERSION 4.2)
set(CMAKE_CONFIGURATION_TYPES "Debug;Release" CACHE STRING "Supported build configurations" FORCE)
set(CMAKE_SUPPRESS_REGENERATION ON)
project(SigilLoadout VERSION 1.0.0 LANGUAGES C CXX)

include(cmake/Toolchain.cmake)

include(cmake/Dependencies.cmake)

set(SL_MOD_ID "GBFR.SigilLoadout")
set(SL_MOD_DESTINATION "Mods/${SL_MOD_ID}")
set(SL_RUN_DIRECTORY "${CMAKE_BINARY_DIR}/run")
set(SL_ASSET_DIRECTORY "" CACHE PATH "Optional stock data directory")
set(SL_STOCK_ASSETS "${SL_UPSTREAM}/SigilLoadout/assets")
if(SL_ASSET_DIRECTORY)
	set(SL_STOCK_ASSETS "${SL_ASSET_DIRECTORY}")
endif()
if(NOT EXISTS "${SL_STOCK_ASSETS}/data.zip" OR NOT EXISTS "${SL_STOCK_ASSETS}/sigils.json")
	message(FATAL_ERROR "Stock assets must include data.zip and sigils.json: ${SL_STOCK_ASSETS}")
endif()
find_program(SL_DOTNET dotnet REQUIRED)

set(SL_WINDOW_ICON "${SL_UPSTREAM}/SigilLoadout/icon.ico")
configure_file(src/Desktop/Desktop.rc.in Desktop.rc @ONLY)
add_executable(SigilLoadout WIN32 src/Desktop/Desktop.cpp "${CMAKE_CURRENT_BINARY_DIR}/Desktop.rc")
set_target_properties(SigilLoadout PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${SL_RUN_DIRECTORY}")
sigil_use_core(SigilLoadout)
sigil_use_desktop_commands(SigilLoadout)
target_link_libraries(SigilLoadout PRIVATE comctl32 dwmapi)
target_link_options(SigilLoadout PRIVATE "/MANIFEST:EMBED" "/MANIFESTINPUT:${PROJECT_SOURCE_DIR}/src/Desktop/Desktop.manifest")

include(cmake/WinUI.cmake)
include(cmake/GamePayload.cmake)

add_executable(SigilLoadoutTest
	src/Test/ActionTrackTests.cpp
	src/Test/CoreTests.cpp
	src/Test/ImportTests.cpp
	src/Test/Main.cpp
	src/Test/Tests.h
)
sigil_use_core(SigilLoadoutTest)
sigil_use_desktop_commands(SigilLoadoutTest)
enable_testing()
add_test(NAME StateAndTables COMMAND SigilLoadoutTest)
add_test(NAME ActionTracks COMMAND SigilLoadoutTest tracks)

install(TARGETS SigilLoadout RUNTIME DESTINATION "${SL_MOD_DESTINATION}")
install(FILES "${SL_NATIVE_DLL}" "${SL_ADAPTER_DLL}" "${SL_ADAPTER_DEPS}" ${SL_WINUI_RUNTIME}
	"${SL_MOD_CONFIG}" "${SL_UPSTREAM}/LICENSE" DESTINATION "${SL_MOD_DESTINATION}")
install(FILES "${SL_MINIZ}/LICENSE" DESTINATION "${SL_MOD_DESTINATION}" RENAME LICENSE.miniz)
install(DIRECTORY "${SL_BUNDLE}/assets" "${SL_BUNDLE}/ui" DESTINATION "${SL_MOD_DESTINATION}")

set_property(GLOBAL PROPERTY USE_FOLDERS ON)
set_property(DIRECTORY PROPERTY VS_STARTUP_PROJECT SigilLoadout)
file(REMOVE "${CMAKE_CURRENT_BINARY_DIR}/ide/${PROJECT_NAME}.slnx")
