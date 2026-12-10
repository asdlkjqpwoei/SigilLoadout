set(_native "${CMAKE_BINARY_DIR}/game")
set(_managed "${CMAKE_BINARY_DIR}/adapter")
set(_loader "${PROJECT_SOURCE_DIR}/src/Game/Loader")
set(_game_cpp
	"${PROJECT_SOURCE_DIR}/src/Game/Game.cpp"
	"${PROJECT_SOURCE_DIR}/src/Game/GameSession.cpp"
	"${PROJECT_SOURCE_DIR}/src/Game/MasteryRuntime.cpp"
)
set(_game_sources
	${_game_cpp}
	"${PROJECT_SOURCE_DIR}/src/Game/GameSession.h"
	"${PROJECT_SOURCE_DIR}/src/Game/LayoutResolver.patch"
	"${PROJECT_SOURCE_DIR}/src/Game/MasteryRuntime.h"
	"${_loader}/Mod.cs"
	"${_loader}/ModConfig.json"
)
set_source_files_properties(${_game_sources} PROPERTIES HEADER_FILE_ONLY TRUE)
source_group("Game integration" FILES ${_game_sources})
target_sources(SigilLoadout PRIVATE ${_game_sources})

# Include the game sources in IntelliSense while their own build compiles them.
set(_engine "${SL_UPSTREAM}/GBFR.SigilLoadout.Native")
set_source_files_properties(${_game_cpp} PROPERTIES VS_TOOL_OVERRIDE ClCompile)
set_property(SOURCE ${_game_cpp} PROPERTY VS_SETTINGS
	"ExcludedFromBuild=$([MSBuild]::ValueOrDefault('$(DesignTimeBuild)', 'false').Equals('false', StringComparison.OrdinalIgnoreCase))"
	"AdditionalIncludeDirectories=%(AdditionalIncludeDirectories)\;${_native}/$<CONFIG>/generated\;${_engine}\;${_engine}/third_party"
	"PreprocessorDefinitions=%(PreprocessorDefinitions)\;GBFR20_NATIVE_EXPORTS"
)

set(SL_NATIVE_DLL "${_native}/$<CONFIG>/bin/SigilLoadout.Game.dll")
set(SL_ASSET_BUILDER "${_native}/$<CONFIG>/bin/PrepareAssets.exe")
set(SL_ADAPTER_DLL "${_managed}/$<CONFIG>/publish/${SL_MOD_ID}.dll")
set(SL_ADAPTER_DEPS "${_managed}/$<CONFIG>/publish/${SL_MOD_ID}.deps.json")
set(SL_MOD_CONFIG "${_loader}/ModConfig.json")

set(_toolchain_args)
if(CMAKE_GENERATOR_INSTANCE)
	list(APPEND _toolchain_args "-DCMAKE_GENERATOR_INSTANCE=${CMAKE_GENERATOR_INSTANCE}")
endif()
if(CMAKE_GENERATOR_TOOLSET)
	list(APPEND _toolchain_args -T "${CMAKE_GENERATOR_TOOLSET}")
endif()

add_custom_command(
	OUTPUT "${SL_NATIVE_DLL}" "${SL_ASSET_BUILDER}"
	COMMAND "${CMAKE_COMMAND}" -S "${PROJECT_SOURCE_DIR}/src/Game" -B "${_native}/$<CONFIG>"
		-G "${CMAKE_GENERATOR}" -A "${CMAKE_GENERATOR_PLATFORM}" ${_toolchain_args}
		"-DSL_CONFIGURATION=$<CONFIG>" "-DSL_STOCK_ASSETS=${SL_STOCK_ASSETS}"
		"-DSL_JSON=${SL_JSON}" "-DSL_LZ4=${SL_LZ4}" "-DSL_QUICKJS=${SL_QUICKJS}" "-DSL_UPSTREAM=${SL_UPSTREAM}"
		"-DSL_XXHASH=${SL_XXHASH}" "-DSL_YAML=${SL_YAML}"
	COMMAND "${CMAKE_COMMAND}" --build "${_native}/$<CONFIG>" --config "$<CONFIG>" --target Runtime PrepareAssets --parallel
	DEPENDS "${SL_STOCK_ASSETS}/sigils.chara.json" ${SL_CORE_SOURCES} ${_game_sources}
		"${PROJECT_SOURCE_DIR}/src/Core/PrepareAssets.cpp"
		"${PROJECT_SOURCE_DIR}/src/Core/FrontendBuild.cpp" "${PROJECT_SOURCE_DIR}/src/Core/FrontendBuild.h"
		"${PROJECT_SOURCE_DIR}/cmake/Toolchain.cmake" "${PROJECT_SOURCE_DIR}/src/Game/CMakeLists.txt"
		"${PROJECT_SOURCE_DIR}/src/Game/GenerateExclusives.cmake"
	VERBATIM
)

add_custom_command(
	OUTPUT "${SL_ADAPTER_DLL}" "${SL_ADAPTER_DEPS}"
	COMMAND "${CMAKE_COMMAND}" -E make_directory "${_managed}/$<CONFIG>/source"
	COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${_loader}/Loader.csproj" "${_loader}/Mod.cs"
		"${_managed}/$<CONFIG>/source"
	COMMAND "${SL_DOTNET}" build "${_managed}/$<CONFIG>/source/Loader.csproj" --configuration "$<CONFIG>"
		--output "${_managed}/$<CONFIG>/publish" --verbosity quiet
	DEPENDS "${_loader}/Loader.csproj" "${_loader}/Mod.cs"
	VERBATIM
)

include("${PROJECT_SOURCE_DIR}/presentation/Presentation.cmake")

set(_payload_script "${CMAKE_CURRENT_LIST_FILE}")
set(_payload_destination "${SL_RUN_DIRECTORY}/$<CONFIG>")
set(_payload_stamp "${_payload_destination}/.staged")
set(_payload_files "${_payload_destination}/SigilLoadout.Game.dll"
	"${_payload_destination}/ModConfig.json" "${_payload_destination}/ui/index.html")
add_custom_command(
	OUTPUT "${_payload_stamp}" ${_payload_files}
	MAIN_DEPENDENCY "${_payload_script}"
	COMMAND "${CMAKE_COMMAND}" -E make_directory "${_payload_destination}"
	COMMAND "${CMAKE_COMMAND}" -E copy_directory "${SL_BUNDLE}/assets" "${_payload_destination}/assets"
	COMMAND "${CMAKE_COMMAND}" -E copy_directory "${SL_BUNDLE}/ui" "${_payload_destination}/ui"
	COMMAND "${CMAKE_COMMAND}" -E rm -f "${_payload_destination}/SigilActionCodec.exe"
	COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${SL_NATIVE_DLL}" "${SL_ADAPTER_DLL}"
		"${SL_ADAPTER_DEPS}" ${SL_WINUI_RUNTIME} "${SL_MOD_CONFIG}" "${_payload_destination}"
	COMMAND "${CMAKE_COMMAND}" -E touch_nocreate ${_payload_files}
	COMMAND "${CMAKE_COMMAND}" -E touch "${_payload_stamp}"
	DEPENDS "${SL_NATIVE_DLL}" "${SL_ADAPTER_DLL}" "${SL_ADAPTER_DEPS}" ${SL_WINUI_RUNTIME}
		"${SL_MOD_CONFIG}" "${SL_BUNDLE}/ui/index.html" "${SL_BUNDLE}/assets/sigils.yaml"
		"${SL_BUNDLE}/assets/data.zip" "${SL_BUNDLE}/assets/legacy-actions.zip"
	COMMENT "Staging SigilLoadout runtime files"
	VERBATIM
)
source_group("Game integration" FILES "${_payload_script}")
target_sources(SigilLoadout PRIVATE "${_payload_script}")
