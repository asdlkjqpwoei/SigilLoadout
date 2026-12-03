file(MAKE_DIRECTORY "${OUTPUT}")
if(ASSET_SOURCE)
	if(NOT EXISTS "${ASSET_SOURCE}/sigils.json" OR NOT EXISTS "${ASSET_SOURCE}/data.zip")
		message(FATAL_ERROR "SL_ASSET_DIRECTORY must contain the complete assets from Sigil Loadout v0.10.5.")
	endif()
	file(COPY "${ASSET_SOURCE}/" DESTINATION "${OUTPUT}/GBFR.SigilLoadout/assets")
	return()
endif()

set(_zip "${OUTPUT}/assets.zip")
file(DOWNLOAD
	"https://github.com/baagod/GBFR-Sigil-Loadout/releases/download/v0.10.5/GBFR-Sigil-Loadout-0.10.5.zip"
	"${_zip}"
	EXPECTED_HASH SHA256=8c4338db4ab134a41a929e1bd9167ca43bd99d61b6307db84d465bde950f22db
	TLS_VERIFY ON
	TIMEOUT 180
	INACTIVITY_TIMEOUT 30
)
file(ARCHIVE_EXTRACT INPUT "${_zip}" DESTINATION "${OUTPUT}" PATTERNS "GBFR.SigilLoadout/assets/*")
file(REMOVE "${_zip}")
