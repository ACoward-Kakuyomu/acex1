cmake_minimum_required(VERSION 4.2)
project(acex1 VERSION 0.1.0 LANGUAGES CXX)

if(MSVC)
    # The Release ZIP can run without a separate VC++ runtime installation.
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>$<$<NOT:$<CONFIG:Release>>:DLL>")
endif()

add_library(acex1_z80 STATIC src/core/z80.cpp)
target_compile_features(acex1_z80 PUBLIC cxx_std_20)
target_include_directories(acex1_z80 SYSTEM PUBLIC third_party/chips)
target_include_directories(acex1_z80 PUBLIC src/core)

enable_testing()
add_executable(z80_smoke tests/z80_smoke.cpp)
target_link_libraries(z80_smoke PRIVATE acex1_z80)
add_test(NAME z80_smoke COMMAND z80_smoke)

add_library(acex1_ymfm STATIC third_party/ymfm/ymfm_opm.cpp third_party/ymfm/ymfm_ssg.cpp)
target_compile_features(acex1_ymfm PUBLIC cxx_std_20)
target_include_directories(acex1_ymfm SYSTEM PUBLIC third_party/ymfm)

add_library(acex1_core STATIC src/core/ctc.cpp src/core/d88.cpp src/core/dma.cpp src/core/fdc.cpp src/core/machine.cpp src/core/sound.cpp
    src/core/sub_cpu.cpp src/core/tape.cpp src/core/video.cpp)
target_link_libraries(acex1_core PUBLIC acex1_z80 acex1_ymfm)

add_executable(m1_machine tests/m1_machine.cpp)
target_link_libraries(m1_machine PRIVATE acex1_core)
add_test(NAME m1_machine COMMAND m1_machine)

add_executable(m2_machine tests/m2_machine.cpp)
target_link_libraries(m2_machine PRIVATE acex1_core)
add_test(NAME m2_machine COMMAND m2_machine)

add_executable(m3_disk tests/m3_disk.cpp)
target_link_libraries(m3_disk PRIVATE acex1_core)
add_test(NAME m3_disk COMMAND m3_disk)

add_executable(m4_devices tests/m4_devices.cpp)
target_link_libraries(m4_devices PRIVATE acex1_core)
add_test(NAME m4_devices COMMAND m4_devices)

add_executable(m5_turbo tests/m5_turbo.cpp)
target_link_libraries(m5_turbo PRIVATE acex1_core)
add_test(NAME m5_turbo COMMAND m5_turbo)

add_executable(m6_color tests/m6_color.cpp)
target_link_libraries(m6_color PRIVATE acex1_core)
add_test(NAME m6_color COMMAND m6_color)

add_executable(m7_session tests/m7_session.cpp)
target_link_libraries(m7_session PRIVATE acex1_core)
add_test(NAME m7_session COMMAND m7_session)

add_library(acex1_rom_files STATIC src/frontend/rom_files.cpp src/frontend/disk_files.cpp src/frontend/settings.cpp
    src/frontend/localization.cpp)
target_link_libraries(acex1_rom_files PUBLIC acex1_core)
if(MSVC)
    target_compile_options(acex1_rom_files PUBLIC "$<$<COMPILE_LANGUAGE:CXX>:/utf-8>")
endif()

add_executable(acex1-headless src/frontend/headless.cpp)
target_link_libraries(acex1-headless PRIVATE acex1_rom_files)
add_executable(kanji tests/kanji.cpp)
target_include_directories(kanji PRIVATE src/frontend)
target_link_libraries(kanji PRIVATE acex1_rom_files)
add_test(NAME kanji COMMAND kanji "${CMAKE_CURRENT_BINARY_DIR}/kanji-fixtures")
add_executable(m7_files tests/m7_files.cpp)
target_include_directories(m7_files PRIVATE src/frontend)
target_link_libraries(m7_files PRIVATE acex1_rom_files)
add_test(NAME m7_files COMMAND m7_files "${CMAKE_CURRENT_BINARY_DIR}/m7-files")
add_test(NAME startup
    COMMAND "${CMAKE_COMMAND}"
        "-Dheadless=$<TARGET_FILE:acex1-headless>"
        "-DfixtureDir=${CMAKE_CURRENT_BINARY_DIR}/startup-fixtures"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/startup.cmake")
add_test(NAME m1_headless
    COMMAND "${CMAKE_COMMAND}"
        "-Dheadless=$<TARGET_FILE:acex1-headless>"
        "-DfixtureDir=${CMAKE_CURRENT_BINARY_DIR}/m1-fixtures"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/m1_headless.cmake")

add_test(NAME m2_headless
    COMMAND "${CMAKE_COMMAND}"
        "-Dheadless=$<TARGET_FILE:acex1-headless>"
        "-DfixtureDir=${CMAKE_CURRENT_BINARY_DIR}/m2-fixtures"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/m2_headless.cmake")

add_test(NAME m3_headless
    COMMAND "${CMAKE_COMMAND}"
        "-Dheadless=$<TARGET_FILE:acex1-headless>"
        "-DfixtureMaker=$<TARGET_FILE:m3_disk>"
        "-DfixtureDir=${CMAKE_CURRENT_BINARY_DIR}/m3-fixtures"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/m3_headless.cmake")

add_test(NAME m4_headless
    COMMAND "${CMAKE_COMMAND}"
        "-Dheadless=$<TARGET_FILE:acex1-headless>"
        "-DfixtureDir=${CMAKE_CURRENT_BINARY_DIR}/m4-fixtures"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/m4_headless.cmake")

add_test(NAME m5_headless
    COMMAND "${CMAKE_COMMAND}"
        "-Dheadless=$<TARGET_FILE:acex1-headless>"
        "-DfixtureDir=${CMAKE_CURRENT_BINARY_DIR}/m5-fixtures"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/m5_headless.cmake")

option(ACEX1_BUILD_FRONTEND "Build the SDL3 frontend" OFF)
if(ACEX1_BUILD_FRONTEND)
    find_package(SDL3 3.4.20 EXACT CONFIG REQUIRED COMPONENTS SDL3-shared)
    cmake_path(CONVERT "${SDL3_DIR}/.." TO_CMAKE_PATH_LIST sdl_root NORMALIZE)
    file(STRINGS "${sdl_root}/.git-hash" sdl_commit LIMIT_COUNT 1)
    if(NOT sdl_commit STREQUAL "f00dc919ca35b9756316e86c4777392de442f9b2")
        message(FATAL_ERROR "Use the official SDL 3.4.20 VC development package.")
    endif()

    add_executable(acex1 src/frontend/sdl_frontend.cpp src/frontend/sdl_input.cpp)
    target_link_libraries(acex1 PRIVATE acex1_rom_files SDL3::SDL3-shared)
    add_executable(sdl_input tests/sdl_input.cpp src/frontend/sdl_input.cpp)
    target_include_directories(sdl_input PRIVATE src/frontend)
    target_link_libraries(sdl_input PRIVATE acex1_core SDL3::SDL3-shared)
    add_test(NAME sdl_input COMMAND sdl_input)
    if(WIN32)
        set_tests_properties(sdl_input PROPERTIES
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:SDL3::SDL3-shared>")
        enable_language(RC)
        configure_file(src/frontend/acex1.rc.in acex1.rc @ONLY)
        set_target_properties(acex1 PROPERTIES WIN32_EXECUTABLE TRUE)
        target_sources(acex1 PRIVATE src/frontend/windows_menu.cpp "${CMAKE_CURRENT_BINARY_DIR}/acex1.rc")
        target_include_directories(acex1 PRIVATE src/frontend)
        target_compile_definitions(acex1 PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:ACEX1_VERSION=\"${PROJECT_VERSION}\">")
        target_link_libraries(acex1 PRIVATE comctl32 comdlg32 shell32)
        add_test(NAME sdl_language
            COMMAND "${CMAKE_COMMAND}"
                "-Dfrontend=$<TARGET_FILE:acex1>"
                "-DfixtureDir=${CMAKE_CURRENT_BINARY_DIR}/sdl-language"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/sdl_language.cmake")
    endif()
    add_custom_command(TARGET acex1 POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:SDL3::SDL3-shared>" "$<TARGET_FILE_DIR:acex1>"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${sdl_root}/LICENSE.txt" "$<TARGET_FILE_DIR:acex1>/SDL3-LICENSE.txt"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/third_party/ymfm/LICENSE" "$<TARGET_FILE_DIR:acex1>/ymfm-LICENSE.txt"
        VERBATIM)
    if(WIN32)
        install(TARGETS acex1 acex1-headless RUNTIME DESTINATION . CONFIGURATIONS Release)
        install(FILES "$<TARGET_FILE:SDL3::SDL3-shared>" README.md LICENSE THIRD_PARTY_NOTICES.md
            DESTINATION . CONFIGURATIONS Release)
        install(FILES "${sdl_root}/LICENSE.txt" DESTINATION . RENAME SDL3-LICENSE.txt CONFIGURATIONS Release)
        install(FILES third_party/chips/LICENSE DESTINATION third_party/chips CONFIGURATIONS Release)
        install(FILES third_party/ymfm/LICENSE DESTINATION third_party/ymfm CONFIGURATIONS Release)
        install(DIRECTORY docs/ DESTINATION docs CONFIGURATIONS Release)
        set(CPACK_GENERATOR ZIP)
        set(CPACK_PACKAGE_FILE_NAME "acex1-${PROJECT_VERSION}-windows-x64")
        set(CPACK_INCLUDE_TOPLEVEL_DIRECTORY OFF)
        include(CPack)
    endif()
endif()
