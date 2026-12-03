set(_native "${CMAKE_BINARY_DIR}/game")
set(_managed "${CMAKE_BINARY_DIR}/adapter")
set(_loader "${PROJECT_SOURCE_DIR}/src/Game/Loader")
set(_game_sources
	"${PROJECT_SOURCE_DIR}/src/Game/Game.cpp"
	"${PROJECT_SOURCE_DIR}/src/Game/GameSession.cpp"
	"${PROJECT_SOURCE_DIR}/src/Game/GameSession.h"
	"${PROJECT_SOURCE_DIR}/src/Game/MasteryRuntime.cpp"
	"${PROJECT_SOURCE_DIR}/src/Game/MasteryRuntime.h"
	"${_loader}/Mod.cs"
	"${_loader}/ModConfig.json"
)
set_source_files_properties(${_game_sources} PROPERTIES HEADER_FILE_ONLY TRUE)
source_group("Game integration" FILES ${_game_sources})
target_sources(SigilLoadout PRIVATE ${_game_sources})

set(SL_NATIVE_DLL "${_native}/$<CONFIG>/bin/SigilLoadout.Game.dll")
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
	OUTPUT "${SL_NATIVE_DLL}"
	COMMAND "${CMAKE_COMMAND}" -S "${PROJECT_SOURCE_DIR}/src/Game" -B "${_native}/$<CONFIG>"
		-G "${CMAKE_GENERATOR}" -A "${CMAKE_GENERATOR_PLATFORM}" ${_toolchain_args}
		"-DSL_CONFIGURATION=$<CONFIG>" "-DSL_RELEASE_ASSETS=${SL_RELEASE_ASSETS}"
		"-DSL_JSON=${SL_JSON}" "-DSL_LZ4=${SL_LZ4}" "-DSL_UPSTREAM=${SL_UPSTREAM}"
		"-DSL_XXHASH=${SL_XXHASH}" "-DSL_YAML=${SL_YAML}"
	COMMAND "${CMAKE_COMMAND}" --build "${_native}/$<CONFIG>" --config "$<CONFIG>" --target Runtime --parallel
	DEPENDS "${SL_RELEASE}/.extracted" ${SL_CORE_SOURCES} ${_game_sources}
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
