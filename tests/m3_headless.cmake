file(MAKE_DIRECTORY "${fixtureDir}")
set(input "${fixtureDir}/boot.d88")
set(output "${fixtureDir}/out.d88")
file(REMOVE "${output}")
execute_process(COMMAND "${fixtureMaker}" "${fixtureDir}" COMMAND_ERROR_IS_FATAL ANY)
file(SHA256 "${input}" originalHash)

execute_process(COMMAND "${headless}" "${fixtureDir}/boot.rom" 24000 --x1
    --drive "${input}" --disk-image 1 --disk-out "${output}"
    RESULT_VARIABLE result OUTPUT_VARIABLE log ERROR_VARIABLE error)
if(NOT result STREQUAL "0" OR NOT log STREQUAL "ticks=24000 halted=yes\n" OR NOT error STREQUAL "")
    message(FATAL_ERROR "Synthetic disk did not boot in the CLI (${result}): ${log}${error}")
endif()
file(SHA256 "${output}" outputHash)
if(NOT outputHash STREQUAL originalHash)
    message(FATAL_ERROR "Read-only boot changed the exported disk content")
endif()

execute_process(COMMAND "${headless}" "${fixtureDir}/boot-drive1.rom" 24000 --x1
    --drive1 "${input}"
    RESULT_VARIABLE result OUTPUT_VARIABLE log ERROR_VARIABLE error)
if(NOT result STREQUAL "0" OR NOT log STREQUAL "ticks=24000 halted=yes\n" OR NOT error STREQUAL "")
    message(FATAL_ERROR "Synthetic disk did not boot from CLI drive 1 (${result}): ${log}${error}")
endif()

execute_process(COMMAND "${headless}" "${fixtureDir}/boot.rom" 24000 --drive "${input}" --disk-out "${input}"
    RESULT_VARIABLE result ERROR_VARIABLE error)
file(SHA256 "${input}" inputHash)
if(NOT result STREQUAL "1" OR NOT error MATCHES "Cannot create" OR NOT inputHash STREQUAL originalHash)
    message(FATAL_ERROR "Disk output did not reject an existing destination (${result}): ${error}")
endif()

foreach(legacy IN ITEMS --disk --disk-b)
    execute_process(COMMAND "${headless}" "${fixtureDir}/boot.rom" 24000 "${legacy}" "${input}"
        RESULT_VARIABLE result ERROR_VARIABLE error)
    if(NOT result STREQUAL "2" OR NOT error MATCHES "\\[--drive " OR NOT error MATCHES "\\[--drive1 ")
        message(FATAL_ERROR "Unexpected usage for ${legacy} (${result}): ${error}")
    endif()
endforeach()
