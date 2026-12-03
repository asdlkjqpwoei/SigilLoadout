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
FetchContent_MakeAvailable(json lz4 sigil_upstream xxhash yaml)

set(SL_JSON "${json_SOURCE_DIR}")
set(SL_LZ4 "${lz4_SOURCE_DIR}")
set(SL_UPSTREAM "${sigil_upstream_SOURCE_DIR}")
set(SL_XXHASH "${xxhash_SOURCE_DIR}")
set(SL_YAML "${yaml_SOURCE_DIR}")
