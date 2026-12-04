include(FetchContent)

FetchContent_Declare(json
	GIT_REPOSITORY https://github.com/nlohmann/json.git
	GIT_TAG v3.12.0
	GIT_SHALLOW TRUE
	SOURCE_SUBDIR unused
)
FetchContent_Declare(lz4
	GIT_REPOSITORY https://github.com/lz4/lz4.git
	GIT_TAG v1.10.0
	GIT_SHALLOW TRUE
	SOURCE_SUBDIR unused
)
FetchContent_Declare(miniz
	URL https://codeload.github.com/richgel999/miniz/tar.gz/refs/tags/3.1.0
	URL_HASH SHA256=09569fc19d060ac9f5999ba9356728c2494ebe6a24ac0eb0a6b6ae3d396cfea6
	SOURCE_SUBDIR unused
)
FetchContent_Declare(quickjs
	URL https://codeload.github.com/quickjs-ng/quickjs/tar.gz/refs/tags/v0.10.1
	URL_HASH SHA256=4e917eea3bb6051a0551fdd3aac45199ff705fa08920c15b824a08c5fbb032e4
	SOURCE_SUBDIR unused
)
FetchContent_Declare(sigil_upstream
	URL https://codeload.github.com/baagod/GBFR-Sigil-Loadout/tar.gz/88659c1964adf139ee0c46bf96bb21db889a6c98
	DOWNLOAD_EXTRACT_TIMESTAMP TRUE
	SOURCE_SUBDIR unused
)
FetchContent_Declare(xxhash
	GIT_REPOSITORY https://github.com/Cyan4973/xxHash.git
	GIT_TAG v0.8.3
	GIT_SHALLOW TRUE
	SOURCE_SUBDIR unused
)
FetchContent_Declare(yaml
	GIT_REPOSITORY https://github.com/jbeder/yaml-cpp.git
	GIT_TAG 0.8.0
	GIT_SHALLOW TRUE
	SOURCE_SUBDIR unused
)
FetchContent_MakeAvailable(json lz4 miniz quickjs sigil_upstream xxhash yaml)

set(SL_JSON "${json_SOURCE_DIR}")
set(SL_LZ4 "${lz4_SOURCE_DIR}")
set(SL_MINIZ "${miniz_SOURCE_DIR}")
set(SL_QUICKJS "${quickjs_SOURCE_DIR}")
set(SL_MINIZ_CONFIG "${CMAKE_BINARY_DIR}/generated/miniz")
file(MAKE_DIRECTORY "${SL_MINIZ_CONFIG}")
file(CONFIGURE OUTPUT "${SL_MINIZ_CONFIG}/miniz_export.h" CONTENT "#pragma once\n#define MINIZ_EXPORT\n" NEWLINE_STYLE CRLF)
set(SL_UPSTREAM "${sigil_upstream_SOURCE_DIR}")
set(SL_XXHASH "${xxhash_SOURCE_DIR}")
set(SL_YAML "${yaml_SOURCE_DIR}")
