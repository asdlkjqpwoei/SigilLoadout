if(NOT WIN32 OR NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
	message(FATAL_ERROR "Build with the Visual Studio 2026 x64 preset.")
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

get_filename_component(SL_SOURCE_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(SL_CORE_SOURCES
	"${SL_SOURCE_ROOT}/src/Core/Archive.cpp"
	"${SL_SOURCE_ROOT}/src/Core/Archive.h"
	"${SL_SOURCE_ROOT}/src/Core/Files.cpp"
	"${SL_SOURCE_ROOT}/src/Core/Files.h"
	"${SL_SOURCE_ROOT}/src/Core/Mastery.cpp"
	"${SL_SOURCE_ROOT}/src/Core/Mastery.h"
	"${SL_SOURCE_ROOT}/src/Core/MasteryActivity.cpp"
	"${SL_SOURCE_ROOT}/src/Core/MasteryActivity.h"
	"${SL_SOURCE_ROOT}/src/Core/State.cpp"
	"${SL_SOURCE_ROOT}/src/Core/State.h"
	"${SL_SOURCE_ROOT}/src/Core/Tables.cpp"
	"${SL_SOURCE_ROOT}/src/Core/Tables.h"
)

function(sigil_use_core target)
	file(GLOB _yaml_sources "${SL_YAML}/src/*.cpp")
	set(_codecs "${SL_LZ4}/lib/lz4.c" "${SL_XXHASH}/xxhash.c")
	set_source_files_properties(${_yaml_sources} ${_codecs} PROPERTIES COMPILE_OPTIONS /W0)
	source_group("Dependencies" FILES ${_yaml_sources} ${_codecs})
	source_group("Core" FILES ${SL_CORE_SOURCES})
	target_sources(${target} PRIVATE ${SL_CORE_SOURCES} ${_yaml_sources} ${_codecs})
	target_compile_definitions(${target} PRIVATE WIN32_LEAN_AND_MEAN= NOMINMAX= UNICODE _UNICODE
		YAML_CPP_STATIC_DEFINE YAML_CPP_NO_CONTRIB)
	target_compile_options(${target} PRIVATE /W4 /utf-8 "$<$<COMPILE_LANGUAGE:CXX>:/permissive-;/Zc:__cplusplus>")
	target_include_directories(${target} PRIVATE "${SL_SOURCE_ROOT}/src/Core")
	target_include_directories(${target} SYSTEM PRIVATE "${SL_JSON}/include" "${SL_YAML}/include"
		"${SL_LZ4}/lib" "${SL_XXHASH}")
	target_link_libraries(${target} PRIVATE shell32 ole32)
endfunction()

function(sigil_use_desktop_commands target)
	set(_desktop_sources
		"${SL_SOURCE_ROOT}/src/Desktop/Codec.cpp"
		"${SL_SOURCE_ROOT}/src/Desktop/Codec.h"
		"${SL_SOURCE_ROOT}/src/Desktop/Commands.cpp"
		"${SL_SOURCE_ROOT}/src/Desktop/Commands.h"
	)
	source_group("Desktop" FILES ${_desktop_sources})
	target_sources(${target} PRIVATE ${_desktop_sources})
	target_include_directories(${target} PRIVATE "${SL_SOURCE_ROOT}/src/Desktop")
endfunction()
