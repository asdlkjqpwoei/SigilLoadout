set(SL_BUNDLE "${CMAKE_BINARY_DIR}/bundle")
set(_frontend "${CMAKE_BINARY_DIR}/presentation/frontend")
set(_packages "${CMAKE_BINARY_DIR}/presentation/packages")
set(SL_STOCK_DIRECTORY "" CACHE PATH "Extracted stock action data used for the offline catalog")

if(SL_STOCK_DIRECTORY)
	file(GLOB_RECURSE _stock_files LIST_DIRECTORIES FALSE
		"${SL_STOCK_DIRECTORY}/*.bxm" "${SL_STOCK_DIRECTORY}/*.msg")
endif()

set(_presentation "${CMAKE_CURRENT_LIST_DIR}")
set(_ui_sources
	"${_presentation}/ActionColumnWidths.ts"
	"${_presentation}/Bridge.ts"
	"${_presentation}/BuildFrontend.js"
	"${_presentation}/Extras.tsx"
	"${_presentation}/Locale.ts"
	"${_presentation}/Models.ts"
	"${_presentation}/Prepare.mjs"
	"${_presentation}/Startup.ts"
	"${_presentation}/ToolbarFit.ts"
)
set(_upstream_ui "${SL_UPSTREAM}/SigilLoadout/frontend")
file(GLOB_RECURSE _upstream_ui_sources LIST_DIRECTORIES FALSE "${_upstream_ui}/src/*")
file(GLOB _stock_data LIST_DIRECTORIES FALSE "${SL_STOCK_ASSETS}/*.json")

add_custom_command(
	OUTPUT "${SL_BUNDLE}/assets/data.zip" "${SL_BUNDLE}/assets/legacy-actions.zip"
	COMMAND "${CMAKE_COMMAND}" "-DSOURCE=${SL_STOCK_ASSETS}/data.zip" "-DSTOCK=${SL_STOCK_DIRECTORY}"
		"-DOUTPUT=${SL_BUNDLE}/assets" "-DWORK=${CMAKE_BINARY_DIR}/presentation/stock"
		-P "${_presentation}/BundleStock.cmake"
	DEPENDS "${SL_STOCK_ASSETS}/data.zip" "${_presentation}/BundleStock.cmake" ${_stock_files}
	VERBATIM
)

add_custom_command(
	OUTPUT "${SL_BUNDLE}/assets/sigils.yaml"
	COMMAND "${SL_ASSET_BUILDER}" "${SL_STOCK_ASSETS}" "${_presentation}" "${SL_BUNDLE}/assets"
	COMMAND "${CMAKE_COMMAND}" -E touch "${SL_BUNDLE}/assets/sigils.yaml"
	DEPENDS ${_stock_data} "${SL_ASSET_BUILDER}"
		"${_presentation}/GameLocales.yaml" "${_presentation}/MasteryRules.yaml"
	VERBATIM
)

add_custom_command(
	OUTPUT "${_packages}/packages.json"
	COMMAND "${CMAKE_COMMAND}" "-DOUTPUT=${_packages}" -P "${_presentation}/FetchFrontend.cmake"
	DEPENDS "${_presentation}/FetchFrontend.cmake"
	VERBATIM
)

add_custom_command(
	OUTPUT "${SL_BUNDLE}/ui/index.html"
	COMMAND "${SL_ASSET_BUILDER}" ui "${_upstream_ui}" "${_presentation}" "${_packages}" "${_frontend}" "${SL_BUNDLE}/ui"
	DEPENDS "${SL_ASSET_BUILDER}" "${_packages}/packages.json" ${_ui_sources} ${_upstream_ui_sources}
		"${_upstream_ui}/index.html"
	VERBATIM
)

set(_presentation_inputs ${_ui_sources}
	"${_presentation}/BundleStock.cmake"
	"${_presentation}/FetchFrontend.cmake"
	"${_presentation}/GameLocales.yaml"
	"${_presentation}/MasteryRules.yaml"
)
source_group("Presentation" FILES ${_presentation_inputs})
target_sources(SigilLoadout PRIVATE ${_presentation_inputs})
