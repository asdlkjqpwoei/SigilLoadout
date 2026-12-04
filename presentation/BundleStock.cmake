cmake_minimum_required(VERSION 4.2)

if(STOCK AND NOT IS_DIRECTORY "${STOCK}")
	message(FATAL_ERROR "SL_STOCK_DIRECTORY must contain extracted game data.")
endif()

file(MAKE_DIRECTORY "${WORK}" "${OUTPUT}")
file(LOCK "${WORK}.lock" GUARD PROCESS TIMEOUT 120)
string(RANDOM LENGTH 16 ALPHABET 0123456789abcdef _run)
set(_stage "${WORK}/${_run}")
if(EXISTS "${_stage}")
	message(FATAL_ERROR "Stock staging directory already exists.")
endif()

file(MAKE_DIRECTORY "${_stage}/legacy/system")

set(_data "${SOURCE}")
set(_updated 0)
set(_legacy 0)
if(STOCK)
	file(MAKE_DIRECTORY "${_stage}/current")
	file(ARCHIVE_EXTRACT INPUT "${SOURCE}" DESTINATION "${_stage}/current")
	file(GLOB_RECURSE _files LIST_DIRECTORIES FALSE RELATIVE "${STOCK}" "${STOCK}/*.bxm" "${STOCK}/*.msg")

	foreach(_name IN LISTS _files)
		set(_copy "${STOCK}/${_name}")
		set(_original "${_stage}/current/${_name}")
		if(NOT EXISTS "${_original}")
			continue()
		endif()

		file(SHA256 "${_copy}" _current_hash)
		file(SHA256 "${_original}" _original_hash)
		if(_current_hash STREQUAL _original_hash)
			continue()
		endif()

		if(_name MATCHES "^system/player/data/pl[0-9]+/pl[0-9]+_action\\.msg$")
			cmake_path(GET _name PARENT_PATH _parent)
			file(MAKE_DIRECTORY "${_stage}/legacy/${_parent}")
			file(COPY_FILE "${_original}" "${_stage}/legacy/${_name}")
			math(EXPR _legacy "${_legacy} + 1")
		endif()

		file(COPY_FILE "${_copy}" "${_original}")
		math(EXPR _updated "${_updated} + 1")
	endforeach()

	if(_updated)
		set(_data "${_stage}/data.zip")
		execute_process(COMMAND "${CMAKE_COMMAND}" -E tar cf "${_data}" --format=zip pl system
			WORKING_DIRECTORY "${_stage}/current" COMMAND_ERROR_IS_FATAL ANY)
	endif()
endif()

set(_previous "${_stage}/legacy-actions.zip")
execute_process(COMMAND "${CMAKE_COMMAND}" -E tar cf "${_previous}" --format=zip system
	WORKING_DIRECTORY "${_stage}/legacy" COMMAND_ERROR_IS_FATAL ANY)
file(COPY_FILE "${_data}" "${OUTPUT}/data.zip" ONLY_IF_DIFFERENT)
file(COPY_FILE "${_previous}" "${OUTPUT}/legacy-actions.zip" ONLY_IF_DIFFERENT)
file(TOUCH "${OUTPUT}/data.zip" "${OUTPUT}/legacy-actions.zip")
message(STATUS "Refreshed ${_updated} stock action assets and retained ${_legacy} previous action tables for imports.")
file(REMOVE_RECURSE "${_stage}")
