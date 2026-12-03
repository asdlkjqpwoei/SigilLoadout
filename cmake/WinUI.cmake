set(_restore "${CMAKE_BINARY_DIR}/winui")
file(MAKE_DIRECTORY "${_restore}")
configure_file("${CMAKE_CURRENT_LIST_DIR}/WindowsSdk.csproj" "${_restore}/WindowsSdk.csproj" COPYONLY)
execute_process(
	COMMAND "${SL_DOTNET}" restore --verbosity quiet "${_restore}/WindowsSdk.csproj"
	COMMAND_ERROR_IS_FATAL ANY
)

file(READ "${_restore}/obj/project.assets.json" _asset_file)
string(JSON _root_count LENGTH "${_asset_file}" packageFolders)
math(EXPR _last_root "${_root_count} - 1")
string(JSON _library_count LENGTH "${_asset_file}" libraries)
math(EXPR _last_library "${_library_count} - 1")
foreach(_index RANGE ${_last_library})
	string(JSON _key MEMBER "${_asset_file}" libraries ${_index})
	string(JSON _package_path GET "${_asset_file}" libraries "${_key}" path)
	string(REGEX REPLACE "/.*$" "" _package_name "${_key}")
	string(REPLACE "." "_" _package_name "${_package_name}")
	foreach(_root_index RANGE ${_last_root})
		string(JSON _root MEMBER "${_asset_file}" packageFolders ${_root_index})
		file(TO_CMAKE_PATH "${_root}" _root)
		if(EXISTS "${_root}/${_package_path}/.nupkg.metadata")
			set("_pkg_${_package_name}" "${_root}/${_package_path}")
			break()
		endif()
	endforeach()
endforeach()

set(_metadata "${_pkg_Microsoft_WindowsAppSDK_InteractiveExperiences}/metadata/10.0.18362.0")
file(GLOB _projection_inputs CONFIGURE_DEPENDS
	"${_metadata}/*.winmd"
	"${_pkg_Microsoft_WindowsAppSDK_WinUI}/metadata/*.winmd"
	"${_pkg_Microsoft_WindowsAppSDK_Foundation}/metadata/*.winmd"
)
list(APPEND _projection_inputs "${_pkg_Microsoft_Web_WebView2}/lib/Microsoft.Web.WebView2.Core.winmd")

set(_projection "${_restore}/projection")
add_custom_command(
	OUTPUT "${_projection}/winrt/Microsoft.UI.Xaml.h"
	COMMAND "${_pkg_Microsoft_Windows_CppWinRT}/bin/cppwinrt.exe"
		-input sdk -input ${_projection_inputs} -output "${_projection}"
	DEPENDS ${_projection_inputs}
	VERBATIM
)
target_sources(SigilLoadout PRIVATE "${_projection}/winrt/Microsoft.UI.Xaml.h")
target_include_directories(SigilLoadout SYSTEM PRIVATE
	"${_projection}"
	"${_pkg_Microsoft_WindowsAppSDK_Foundation}/include"
	"${_pkg_Microsoft_WindowsAppSDK_WinUI}/include"
	"${_pkg_Microsoft_WindowsAppSDK_InteractiveExperiences}/include"
)
target_link_libraries(SigilLoadout PRIVATE
	"${_pkg_Microsoft_WindowsAppSDK_Foundation}/lib/native/x64/Microsoft.WindowsAppRuntime.Bootstrap.lib"
	windowsapp
)
set(SL_WINUI_RUNTIME
	"${_pkg_Microsoft_WindowsAppSDK_Foundation}/runtimes/win-x64/native/Microsoft.WindowsAppRuntime.Bootstrap.dll"
	"${_pkg_Microsoft_Web_WebView2}/runtimes/win-x64/native_uap/Microsoft.Web.WebView2.Core.dll"
	"${_pkg_Microsoft_Web_WebView2}/runtimes/win-x64/native/WebView2Loader.dll"
)
