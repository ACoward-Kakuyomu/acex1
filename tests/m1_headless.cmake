file(MAKE_DIRECTORY "${fixtureDir}")
set(ipl "${fixtureDir}/合成 IPL.rom")

# LD A,42h; OUT (10h),A; HALT.
string(ASCII 62 66 211 16 118 program)
string(REPEAT "v" 4091 padding)
file(WRITE "${ipl}" "${program}${padding}")

execute_process(COMMAND "${headless}" "${ipl}" 24 --trace
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT result STREQUAL "0" OR NOT error STREQUAL "" OR
   NOT output MATCHES "^1 fetch 0000 3e\n" OR NOT output MATCHES " out 4210 42\n" OR
   NOT output MATCHES "ticks=24 halted=yes\n$")
    message(FATAL_ERROR "Unexpected synthetic IPL run (${result}): ${output}${error}")
endif()

execute_process(COMMAND "${headless}" "${ipl}" 1
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT result STREQUAL "0" OR NOT error STREQUAL "" OR
   NOT output STREQUAL "ticks=1 halted=no\n")
    message(FATAL_ERROR "Unexpected early stop (${result}): ${output}${error}")
endif()

set(shortIpl "${fixtureDir}/short.rom")
set(longIpl "${fixtureDir}/long.rom")
string(SUBSTRING "${padding}" 1 -1 shortPadding)
file(WRITE "${shortIpl}" "${program}${shortPadding}")
file(WRITE "${longIpl}" "${program}${padding}v")
foreach(malformed IN ITEMS "${shortIpl}" "${longIpl}")
    execute_process(COMMAND "${headless}" "${malformed}" 24
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
    if(NOT result STREQUAL "1" OR NOT output STREQUAL "" OR NOT error MATCHES "4096")
        message(FATAL_ERROR "Bad IPL size was not diagnosed (${result}): ${output}${error}")
    endif()
endforeach()

foreach(invalidTicks IN ITEMS 0 -1 24x 18446744073709551616)
    execute_process(COMMAND "${headless}" "${ipl}" "${invalidTicks}"
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
    if(NOT result STREQUAL "2" OR NOT output STREQUAL "" OR NOT error MATCHES "T-states")
        message(FATAL_ERROR "Invalid T-state count was not diagnosed (${result}): ${output}${error}")
    endif()
endforeach()
