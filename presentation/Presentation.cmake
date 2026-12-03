find_program(SL_NODE node REQUIRED)
find_program(SL_PNPM NAMES pnpm.cmd pnpm REQUIRED)

set(_codec_module "${SL_UPSTREAM}/SigilLoadout/go.mod")
file(STRINGS "${_codec_module}" _go_directive REGEX "^go[ \t]+" LIMIT_COUNT 1)
if(NOT _go_directive MATCHES "^go[ \t]+([0-9]+\\.[0-9]+(\\.[0-9]+)?)([ \t]|$)")
	message(FATAL_ERROR "The action codec go.mod must declare its minimum Go version.")
endif()
set(_required_go "${CMAKE_MATCH_1}")

set(_local_go "${CMAKE_COMMAND}" -E env GOTOOLCHAIN=local GOWORK=off "${SL_GO_EXECUTABLE}")
execute_process(COMMAND ${_local_go} env GOVERSION
	RESULT_VARIABLE _go_result OUTPUT_VARIABLE _go_version ERROR_VARIABLE _go_error
	OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_STRIP_TRAILING_WHITESPACE)
if(NOT _go_result STREQUAL "0" OR NOT _go_version MATCHES "^go([0-9]+\\.[0-9]+(\\.[0-9]+)?)(.*)$")
	message(FATAL_ERROR "Cannot read the local Go version from ${SL_GO_EXECUTABLE}. ${_go_error}")
endif()
set(_installed_go "${CMAKE_MATCH_1}")
set(_go_suffix "${CMAKE_MATCH_3}")
if(_installed_go VERSION_LESS _required_go OR (_installed_go VERSION_EQUAL _required_go AND _go_suffix MATCHES "^(beta|rc)"))
	message(FATAL_ERROR "The action codec requires local Go ${_required_go} or later. Found ${_go_version}.")
endif()
message(STATUS "Using local ${_go_version} to build the action codec.")

set(SL_BUNDLE "${CMAKE_BINARY_DIR}/bundle")
set(_frontend "${CMAKE_BINARY_DIR}/presentation/frontend")
set(_codec "${CMAKE_BINARY_DIR}/presentation/codec")

add_custom_command(
	OUTPUT "${SL_BUNDLE}/assets/sigils.yaml" "${_frontend}/package.json" "${_codec}/go.mod"
	COMMAND "${SL_NODE}" "${CMAKE_CURRENT_LIST_DIR}/Prepare.mjs"
		"${SL_UPSTREAM}/SigilLoadout" "${SL_RELEASE_ASSETS}"
		"${SL_BUNDLE}/assets" "${_frontend}" "${_codec}"
	DEPENDS "${SL_RELEASE}/.extracted" "${_codec_module}"
		"${CMAKE_CURRENT_LIST_DIR}/Prepare.mjs" "${CMAKE_CURRENT_LIST_DIR}/Bridge.ts"
		"${CMAKE_CURRENT_LIST_DIR}/Models.ts" "${CMAKE_CURRENT_LIST_DIR}/Extras.tsx"
		"${CMAKE_CURRENT_LIST_DIR}/MasteryRules.yaml" "${CMAKE_CURRENT_LIST_DIR}/ActionCodec.go"
		"${CMAKE_CURRENT_LIST_DIR}/ActionImports.go" "${CMAKE_CURRENT_LIST_DIR}/ActionState.go"
		"${CMAKE_CURRENT_LIST_DIR}/vite.config.ts"
	VERBATIM
)

add_custom_command(
	OUTPUT "${_frontend}/node_modules/.sigil-installed"
	COMMAND "${SL_PNPM}" install --frozen-lockfile
	COMMAND "${CMAKE_COMMAND}" -E touch "${_frontend}/node_modules/.sigil-installed"
	DEPENDS "${_frontend}/package.json"
	WORKING_DIRECTORY "${_frontend}"
	VERBATIM
)
add_custom_command(
	OUTPUT "${SL_BUNDLE}/ui/index.html"
	COMMAND "${SL_PNPM}" exec vite build --outDir "${SL_BUNDLE}/ui" --emptyOutDir
	DEPENDS "${_frontend}/node_modules/.sigil-installed" "${_frontend}/package.json"
	WORKING_DIRECTORY "${_frontend}"
	VERBATIM
)
add_custom_command(
	OUTPUT "${SL_BUNDLE}/SigilActionCodec.exe"
	COMMAND ${_local_go} -C "${_codec}" build -trimpath -buildvcs=false
		-ldflags "-s -w" -o "${SL_BUNDLE}/SigilActionCodec.exe" .
	DEPENDS "${_codec}/go.mod" "${SL_GO_EXECUTABLE}"
	VERBATIM
)


set(_presentation_inputs
	"${CMAKE_CURRENT_LIST_DIR}/ActionCodec.go"
	"${CMAKE_CURRENT_LIST_DIR}/ActionImports.go"
	"${CMAKE_CURRENT_LIST_DIR}/ActionState.go"
	"${CMAKE_CURRENT_LIST_DIR}/Bridge.ts"
	"${CMAKE_CURRENT_LIST_DIR}/Extras.tsx"
	"${CMAKE_CURRENT_LIST_DIR}/MasteryRules.yaml"
	"${CMAKE_CURRENT_LIST_DIR}/Models.ts"
	"${CMAKE_CURRENT_LIST_DIR}/Prepare.mjs"
	"${CMAKE_CURRENT_LIST_DIR}/vite.config.ts"
)
source_group("Presentation" FILES ${_presentation_inputs})
target_sources(SigilLoadout PRIVATE ${_presentation_inputs})
