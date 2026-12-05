file(MAKE_DIRECTORY "${fixtureDir}")
set(ipl "${fixtureDir}/compact.rom")
set(font "${fixtureDir}/font.rom")
set(frame "${fixtureDir}/frame.ppm")

string(REPEAT "v" 2042 program)
string(REPEAT "x" 2048 glyphs)
file(WRITE "${ipl}" "${program}")
file(WRITE "${font}" "${glyphs}")

execute_process(COMMAND "${headless}" "${ipl}" 24 --x1 --font "${font}" --frame "${frame}" --trace
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT result STREQUAL "0" OR NOT error STREQUAL "" OR
   NOT output MATCHES "^1 fetch 0000 76\n" OR NOT output MATCHES "ticks=24 halted=yes\n$")
    message(FATAL_ERROR "Could not run a compact IPL and export its frame (${result}): ${output}${error}")
endif()
file(READ "${frame}" header LIMIT 15)
file(SIZE "${frame}" size)
if(NOT header STREQUAL "P6\n640 200\n255\n" OR NOT size EQUAL 384015)
    message(FATAL_ERROR "Incorrect framebuffer format or size")
endif()

execute_process(COMMAND "${headless}" "${ipl}" 24 --font "${ipl}"
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT result STREQUAL "1" OR NOT output STREQUAL "" OR NOT error MATCHES "2048")
    message(FATAL_ERROR "Bad font size was not diagnosed (${result}): ${output}${error}")
endif()

# Read the last byte of the first 2 KiB and an address just beyond it.
string(ASCII 58 255 7 58 1 8 118 probe)
string(REPEAT "v" 2040 padding)
foreach(lastByte IN ITEMS ff 76)
    set(content "${probe}${padding}")
    if(lastByte STREQUAL "76")
        string(APPEND content "v")
    endif()
    file(WRITE "${ipl}" "${content}")
    execute_process(COMMAND "${headless}" "${ipl}" 80 --x1 --trace
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
    if(NOT result EQUAL 0 OR NOT output MATCHES "read 07ff ${lastByte}" OR NOT output MATCHES "read 0801 ff")
        message(FATAL_ERROR "IPL boundary read failed (${result}): ${output}${error}")
    endif()
endforeach()

file(WRITE "${ipl}" "v")
execute_process(COMMAND "${headless}" "${ipl}" 24 --trace
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT result EQUAL 0 OR NOT output MATCHES "ticks=24 halted=yes")
    message(FATAL_ERROR "One-byte IPL did not boot (${result}): ${output}${error}")
endif()

foreach(length IN ITEMS 0 2049 4095)
    string(REPEAT "v" ${length} invalid)
    file(WRITE "${ipl}" "${invalid}")
    execute_process(COMMAND "${headless}" "${ipl}" 24
        RESULT_VARIABLE result ERROR_VARIABLE error)
    if(NOT result EQUAL 1 OR NOT error MATCHES "IPL image")
        message(FATAL_ERROR "Invalid IPL length ${length} accepted (${result}): ${error}")
    endif()
endforeach()
