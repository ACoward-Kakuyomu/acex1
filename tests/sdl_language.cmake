file(MAKE_DIRECTORY "${fixtureDir}")
set(ipl "${fixtureDir}/empty.rom")
file(WRITE "${ipl}" "")

function(check_language locales expected)
    # A startup error before SDL video initialization makes this test independent of the desktop.
    execute_process(COMMAND "${CMAKE_COMMAND}" -E env "SDL_PREFERRED_LOCALES=${locales}"
        "${frontend}" ${ARGN} --ipl "${ipl}"
        RESULT_VARIABLE result ERROR_VARIABLE error OUTPUT_QUIET ENCODING UTF-8 TIMEOUT 5)
    if(NOT result STREQUAL "1" OR NOT error MATCHES "${expected}")
        message(FATAL_ERROR "Unexpected diagnostic for locales '${locales}' and '${ARGN}' (${result}): ${error}")
    endif()
endfunction()

check_language("en_US" "IPL を読み込めません" --lang ja)
check_language("ja_JP" "Expected a readable IPL image" --lang en)
check_language("fr_FR,ja_JP,en_US" "IPL を読み込めません" --lang auto)
check_language("en_US,ja_JP" "Expected a readable IPL image")
check_language("fr_FR" "Expected a readable IPL image")

execute_process(COMMAND "${CMAKE_COMMAND}" -E env "SDL_PREFERRED_LOCALES=en_US"
    "${frontend}" --lang de
    RESULT_VARIABLE result ERROR_VARIABLE error OUTPUT_QUIET ENCODING UTF-8 TIMEOUT 5)
if(NOT result STREQUAL "2" OR NOT error MATCHES "--lang must be auto, ja or en")
    message(FATAL_ERROR "Unsupported language was not rejected (${result}): ${error}")
endif()

foreach(option IN ITEMS --drive --drive1)
    check_language("en_US" "Expected a readable IPL image" "${option}" "${fixtureDir}/disk.2d")
endforeach()

foreach(legacy IN ITEMS --disk --disk-b)
    execute_process(COMMAND "${frontend}" --lang en "${legacy}" "${fixtureDir}/disk.2d"
        RESULT_VARIABLE result ERROR_VARIABLE error OUTPUT_QUIET ENCODING UTF-8 TIMEOUT 5)
    if(NOT result STREQUAL "2" OR NOT error MATCHES "\\[--drive " OR NOT error MATCHES "\\[--drive1 ")
        message(FATAL_ERROR "Unexpected usage for ${legacy} (${result}): ${error}")
    endif()
endforeach()
