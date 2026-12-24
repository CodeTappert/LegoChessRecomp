cmake_minimum_required(VERSION 3.24)

project(LegoChessRecomp VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)

option(LEGOCHESS_BUILD_HOST_TESTS "Build pcrecomp host self-tests" ON)

if(WIN32 AND NOT MINGW)
    message(FATAL_ERROR
        "The Windows host currently requires MinGW-w64 (GCC). "
        "The pcrecomp win32hle compatibility headers rely on GCC/MinGW features.")
endif()

if(WIN32)
    # Keep each weak/selectany global in its own COMDAT-capable section.
    add_compile_options(-fdata-sections)
endif()

set(PCRECOMP_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/pcrecomp")
set(PCRECOMP_HLE_DIR "${PCRECOMP_ROOT}/runtime/win32hle")
if(NOT EXISTS "${PCRECOMP_HLE_DIR}/win32hle.h")
    message(FATAL_ERROR
        "pcrecomp submodule is missing. Run: git submodule update --init --recursive")
endif()

# pcrecomp is pinned at a revision that predates the host changes needed for
# lifted renderer DLLs and MinGW selectany data. Keep those changes as a
# reviewable patch instead of committing an unreachable submodule commit.
file(READ "${PCRECOMP_HLE_DIR}/module.c" _pcrecomp_module_source)
file(READ "${PCRECOMP_HLE_DIR}/win32hle.h" _pcrecomp_hle_header)
file(READ "${PCRECOMP_HLE_DIR}/dsound.c" _pcrecomp_dsound_source)
file(READ "${PCRECOMP_ROOT}/runtime/recomp32/recomp_types.h"
    _pcrecomp_types_source)
string(FIND "${_pcrecomp_module_source}" "native_export" _pcrecomp_native_export)
string(FIND "${_pcrecomp_module_source}" "hle_module_add_virtual"
    _pcrecomp_virtual_impl)
string(FIND "${_pcrecomp_hle_header}" "hle_module_add_virtual"
    _pcrecomp_virtual_api)
string(FIND "${_pcrecomp_hle_header}" "hle_dsound_set_bus_gain"
    _pcrecomp_audio_bus_api)
string(FIND "${_pcrecomp_dsound_source}" "hle_dsound_set_bus_gain"
    _pcrecomp_audio_bus_impl)
string(FIND "${_pcrecomp_types_source}" "__attribute__((selectany))"
    _pcrecomp_selectany)
if(_pcrecomp_native_export EQUAL -1 OR _pcrecomp_selectany EQUAL -1 OR
   _pcrecomp_virtual_impl EQUAL -1 OR _pcrecomp_virtual_api EQUAL -1 OR
   _pcrecomp_audio_bus_api EQUAL -1 OR _pcrecomp_audio_bus_impl EQUAL -1)
    message(FATAL_ERROR
        "pcrecomp is missing the LEGO Chess host patches. Apply them from the "
        "repository root with:\n"
        "  git -C third_party/pcrecomp apply ../../patches/pcrecomp-win64-host.patch")
endif()

# We provide our own main() and use SDL with SDL_MAIN_HANDLED. SDL2's CMake
# package otherwise adds -mwindows and SDL2main to executables.
set(SDL2_NO_MWINDOWS 1)
find_package(SDL2 CONFIG REQUIRED)
find_package(SDL2_ttf CONFIG REQUIRED)
find_package(Threads REQUIRED)
find_package(OpenGL REQUIRED)

# Optional FFmpeg support for AVI movie decoding.  Point LEGOCHESS_FFMPEG_ROOT
# at a shared or static FFmpeg development prefix (include/, lib/, bin/ on
# Windows).  The host still builds and plays without it, but skips AVI movies.
option(LEGOCHESS_WITH_FFMPEG "Link FFmpeg for AVI movie playback when available" ON)
set(LEGOCHESS_FFMPEG_ROOT "" CACHE PATH
    "FFmpeg development prefix containing include/, lib/ and bin/")
set(LEGOCHESS_FFMPEG_FOUND FALSE)
set(LEGOCHESS_FFMPEG_INCLUDE_DIRS "")
set(LEGOCHESS_FFMPEG_LINK_LIBS "")
set(LEGOCHESS_FFMPEG_BIN_DIR "")
if(LEGOCHESS_WITH_FFMPEG)
if(LEGOCHESS_FFMPEG_ROOT)
    set(_ffmpeg_hint "${LEGOCHESS_FFMPEG_ROOT}")
else()
    set(_ffmpeg_hint "")
endif()
find_path(LEGOCHESS_FFMPEG_INCLUDE_DIR NAMES libavformat/avformat.h
    HINTS "${_ffmpeg_hint}/include")
find_library(LEGOCHESS_FFMPEG_AVFORMAT NAMES libavformat avformat
    HINTS "${_ffmpeg_hint}/lib")
find_library(LEGOCHESS_FFMPEG_AVCODEC NAMES libavcodec avcodec
    HINTS "${_ffmpeg_hint}/lib")
find_library(LEGOCHESS_FFMPEG_AVUTIL NAMES libavutil avutil
    HINTS "${_ffmpeg_hint}/lib")
find_library(LEGOCHESS_FFMPEG_SWSCALE NAMES libswscale swscale
    HINTS "${_ffmpeg_hint}/lib")
find_library(LEGOCHESS_FFMPEG_SWRESAMPLE NAMES libswresample swresample
    HINTS "${_ffmpeg_hint}/lib")
if(LEGOCHESS_FFMPEG_INCLUDE_DIR AND LEGOCHESS_FFMPEG_AVFORMAT AND
   LEGOCHESS_FFMPEG_AVCODEC AND LEGOCHESS_FFMPEG_AVUTIL AND
   LEGOCHESS_FFMPEG_SWSCALE AND LEGOCHESS_FFMPEG_SWRESAMPLE)
    set(LEGOCHESS_FFMPEG_FOUND TRUE)
    set(LEGOCHESS_FFMPEG_INCLUDE_DIRS "${LEGOCHESS_FFMPEG_INCLUDE_DIR}")
    set(LEGOCHESS_FFMPEG_LINK_LIBS
        "${LEGOCHESS_FFMPEG_AVFORMAT}"
        "${LEGOCHESS_FFMPEG_AVCODEC}"
        "${LEGOCHESS_FFMPEG_SWSCALE}"
        "${LEGOCHESS_FFMPEG_SWRESAMPLE}"
        "${LEGOCHESS_FFMPEG_AVUTIL}"
    )
    get_filename_component(_ffmpeg_lib_dir
        "${LEGOCHESS_FFMPEG_AVFORMAT}" DIRECTORY)
    get_filename_component(_ffmpeg_prefix "${_ffmpeg_lib_dir}" DIRECTORY)
    if(EXISTS "${_ffmpeg_prefix}/bin")
        set(LEGOCHESS_FFMPEG_BIN_DIR "${_ffmpeg_prefix}/bin")
    endif()
    message(STATUS "LEGOCHESS FFmpeg enabled: ${LEGOCHESS_FFMPEG_INCLUDE_DIR}")
else()
    message(STATUS "LEGOCHESS FFmpeg not found; AVI movie playback will be stubbed")
endif()
else()
    message(STATUS "LEGOCHESS FFmpeg disabled by LEGOCHESS_WITH_FFMPEG")
endif()

# win32hle includes both <SDL.h> and <SDL2/SDL.h>, and <SDL_ttf.h> and
# <SDL2/SDL_ttf.h>. SDL's imported targets expose the SDL2 subdirectory; add
# the parent include directory too for the <SDL2/...> spellings.
get_target_property(_pcrecomp_sdl2_ttf_includes SDL2_ttf::SDL2_ttf INTERFACE_INCLUDE_DIRECTORIES)
if(_pcrecomp_sdl2_ttf_includes)
    list(GET _pcrecomp_sdl2_ttf_includes 0 _pcrecomp_sdl2_ttf_include)
    get_filename_component(PCRECOMP_SDL2_TTF_INCLUDE_ROOT "${_pcrecomp_sdl2_ttf_include}" DIRECTORY)
else()
    set(PCRECOMP_SDL2_TTF_INCLUDE_ROOT "")
endif()

file(GLOB PCRECOMP_HLE_SOURCES CONFIGURE_DEPENDS "${PCRECOMP_HLE_DIR}/*.c")
list(FILTER PCRECOMP_HLE_SOURCES EXCLUDE REGEX "_selftest\\.c$")
if(WIN32)
    list(APPEND PCRECOMP_HLE_SOURCES "${PCRECOMP_HLE_DIR}/win/posix.c")
endif()

add_library(pcrecomp_hle STATIC ${PCRECOMP_HLE_SOURCES})

target_include_directories(pcrecomp_hle PUBLIC
    "${PCRECOMP_ROOT}/runtime/recomp32"
    "${PCRECOMP_HLE_DIR}"
    ${SDL2_INCLUDE_DIRS}
)
if(PCRECOMP_SDL2_TTF_INCLUDE_ROOT)
    target_include_directories(pcrecomp_hle PUBLIC "${PCRECOMP_SDL2_TTF_INCLUDE_ROOT}")
endif()

target_compile_definitions(pcrecomp_hle PUBLIC
    SDL_MAIN_HANDLED
    RECOMP_MEM_BASE=0x100000000000ULL
)

if(WIN32)
    target_include_directories(pcrecomp_hle PUBLIC "${PCRECOMP_HLE_DIR}/win")
    target_compile_options(pcrecomp_hle PUBLIC -include "${PCRECOMP_HLE_DIR}/win/posix.h")
endif()

target_link_libraries(pcrecomp_hle PUBLIC
    SDL2::SDL2
    SDL2_ttf::SDL2_ttf
    Threads::Threads
)

if(WIN32)
    target_link_libraries(pcrecomp_hle PUBLIC
        ws2_32 winmm imm32 version ole32 oleaut32 shell32 setupapi
        advapi32 gdi32 user32 uuid rpcrt4 comctl32
    )
else()
    target_link_libraries(pcrecomp_hle PUBLIC m dl)
endif()

if(LEGOCHESS_BUILD_HOST_TESTS)
    enable_testing()

    # These upstream tests exercise the portable host spine and the DirectX
    # audio/input/display shims. They need no game data.
    set(PCRECOMP_HOST_TESTS
        win32hle_selftest
        ddraw_selftest
        dinput_selftest
        dsound_selftest
    )

    if(WIN32)
        get_filename_component(PCRECOMP_MINGW_BIN "${CMAKE_C_COMPILER}" DIRECTORY)
    endif()

    foreach(test_name IN LISTS PCRECOMP_HOST_TESTS)
        add_executable(${test_name} "${PCRECOMP_HLE_DIR}/${test_name}.c")
        target_link_libraries(${test_name} PRIVATE pcrecomp_hle)

        if(WIN32)
            add_custom_command(TARGET ${test_name} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "$<TARGET_FILE:SDL2::SDL2>" "$<TARGET_FILE_DIR:${test_name}>"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "$<TARGET_FILE:SDL2_ttf::SDL2_ttf>" "$<TARGET_FILE_DIR:${test_name}>"
            )
        endif()

        add_test(NAME ${test_name} COMMAND ${test_name})
        set_tests_properties(${test_name} PROPERTIES
            ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy"
        )
        if(WIN32)
            set_tests_properties(${test_name} PROPERTIES
                ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${PCRECOMP_MINGW_BIN}"
            )
        endif()
    endforeach()

    add_executable(msadpcm_selftest tests/msadpcm_selftest.c src/msadpcm.c)
    target_include_directories(msadpcm_selftest PRIVATE src)
    add_test(NAME msadpcm_selftest COMMAND msadpcm_selftest)

    add_executable(host_config_selftest tests/host_config_selftest.c src/host_config.c)
    target_include_directories(host_config_selftest PRIVATE src)
    add_test(NAME host_config_selftest COMMAND host_config_selftest)

    add_executable(midi_selftest tests/midi_selftest.c src/midi_soft.c)
    target_include_directories(midi_selftest PRIVATE src)
    target_link_libraries(midi_selftest PRIVATE pcrecomp_hle)
    add_test(NAME midi_selftest COMMAND midi_selftest)
    set_tests_properties(midi_selftest PROPERTIES
        ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy"
    )
    if(WIN32)
        add_custom_command(TARGET midi_selftest POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "$<TARGET_FILE:SDL2::SDL2>" "$<TARGET_FILE_DIR:midi_selftest>"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "$<TARGET_FILE:SDL2_ttf::SDL2_ttf>" "$<TARGET_FILE_DIR:midi_selftest>"
        )
    endif()
endif()

# Optional game-host target. Generated C is always made from the user's own
# executable and is not part of this repository.
set(LEGOCHESS_RECOMP_DIR "" CACHE PATH
    "Directory containing generated recomp_*.c (for example work/en/recomp)")
set(LEGOCHESS_EXTRA_RECOMP_DIRS "" CACHE STRING
    "Additional generated pcrecomp module dirs (renderer/helper DLLs)")

if(LEGOCHESS_RECOMP_DIR)
    set(LEGOCHESS_RECOMP_DIRS "${LEGOCHESS_RECOMP_DIR}")
    if(LEGOCHESS_EXTRA_RECOMP_DIRS)
        list(APPEND LEGOCHESS_RECOMP_DIRS ${LEGOCHESS_EXTRA_RECOMP_DIRS})
    endif()

    find_package(Python3 COMPONENTS Interpreter REQUIRED)

    # One executable needs one dispatch table. Merge the generated per-module
    # tables into a source file in the build directory.
    set(LEGOCHESS_COMBINED_DISPATCH "${CMAKE_CURRENT_BINARY_DIR}/recomp_combined_dispatch.c")
    execute_process(
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/merge_dispatch.py"
                --out "${LEGOCHESS_COMBINED_DISPATCH}" ${LEGOCHESS_RECOMP_DIRS}
        RESULT_VARIABLE LEGOCHESS_MERGE_RESULT
        OUTPUT_QUIET
    )
    if(NOT LEGOCHESS_MERGE_RESULT EQUAL 0)
        message(FATAL_ERROR "merging generated dispatch tables failed")
    endif()

    set(LEGOCHESS_RECOMP_SOURCES "")
    foreach(module_dir IN LISTS LEGOCHESS_RECOMP_DIRS)
        file(GLOB module_sources CONFIGURE_DEPENDS "${module_dir}/recomp_*.c")
        list(FILTER module_sources EXCLUDE REGEX "recomp_dispatch\\.c$")
        if(NOT module_sources)
            message(FATAL_ERROR
                "generated module dir has no recomp_*.c: ${module_dir}")
        endif()
        # Generated functions call each other without per-TU prototypes, so
        # force in that module's declaration header. Keep generated code
        # unoptimised for fast bring-up iterations; the runtime stays optimised.
        set_source_files_properties(${module_sources} PROPERTIES
            COMPILE_OPTIONS "-include;${module_dir}/recomp_funcs.h;-O0"
        )
        list(APPEND LEGOCHESS_RECOMP_SOURCES ${module_sources})
    endforeach()

    add_executable(legochess_recomp
        src/host_main.c
        src/host_config.c
        src/hle_extra.c
        src/avi_host.c
        src/midi_host.c
        src/midi_soft.c
        src/msadpcm.c
        src/renderer_gl.c
        src/host_ui.c
        ${LEGOCHESS_RECOMP_SOURCES}
        "${LEGOCHESS_COMBINED_DISPATCH}"
    )
    target_include_directories(legochess_recomp PRIVATE ${LEGOCHESS_RECOMP_DIRS})
    target_link_libraries(legochess_recomp PRIVATE pcrecomp_hle OpenGL::GL)
    if(LEGOCHESS_FFMPEG_FOUND)
        target_compile_definitions(legochess_recomp PRIVATE LEGOCHESS_HAVE_FFMPEG=1)
        target_include_directories(legochess_recomp PRIVATE
            ${LEGOCHESS_FFMPEG_INCLUDE_DIRS})
        target_link_libraries(legochess_recomp PRIVATE
            ${LEGOCHESS_FFMPEG_LINK_LIBS})
    endif()

    if(WIN32)
        add_custom_command(TARGET legochess_recomp POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "$<TARGET_FILE:SDL2::SDL2>" "$<TARGET_FILE_DIR:legochess_recomp>"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "$<TARGET_FILE:SDL2_ttf::SDL2_ttf>" "$<TARGET_FILE_DIR:legochess_recomp>"
        )
        if(LEGOCHESS_FFMPEG_FOUND AND LEGOCHESS_FFMPEG_BIN_DIR)
            file(GLOB _ffmpeg_dlls
                "${LEGOCHESS_FFMPEG_BIN_DIR}/avcodec-*.dll"
                "${LEGOCHESS_FFMPEG_BIN_DIR}/avformat-*.dll"
                "${LEGOCHESS_FFMPEG_BIN_DIR}/avutil-*.dll"
                "${LEGOCHESS_FFMPEG_BIN_DIR}/swscale-*.dll"
                "${LEGOCHESS_FFMPEG_BIN_DIR}/swresample-*.dll"
            )
            foreach(_ffmpeg_dll IN LISTS _ffmpeg_dlls)
                add_custom_command(TARGET legochess_recomp POST_BUILD
                    COMMAND ${CMAKE_COMMAND} -E copy_if_different
                        "${_ffmpeg_dll}" "$<TARGET_FILE_DIR:legochess_recomp>"
                )
            endforeach()
            if(EXISTS "${LEGOCHESS_FFMPEG_ROOT}/LICENSE.txt")
                add_custom_command(TARGET legochess_recomp POST_BUILD
                    COMMAND ${CMAKE_COMMAND} -E copy_if_different
                        "${LEGOCHESS_FFMPEG_ROOT}/LICENSE.txt"
                        "$<TARGET_FILE_DIR:legochess_recomp>"
                )
            endif()
        endif()
    endif()

    # Self-tests that need the built host itself. The config only has to be
    # syntactically valid for --check and the launcher UI dump; it does not
    # need to point at a real game installation.
    set(LEGOCHESS_SELFTEST_CONFIG "${CMAKE_CURRENT_BINARY_DIR}/host_selftest.ini")
    file(GENERATE OUTPUT "${LEGOCHESS_SELFTEST_CONFIG}" CONTENT
        "exe=$<TARGET_FILE:legochess_recomp>\ndata=${CMAKE_CURRENT_BINARY_DIR}\nlanguage=en\nopengl=0\nclick_assist=0\nnative_midi=0\nwindow_width=1024\nwindow_height=768\nrender_width=0\nrender_height=0\nfullscreen=0\nmaster_volume=50\nmusic_volume=80\nfmv_volume=70\nsfx_volume=60\nmute=0\n")
    add_test(NAME host_check_selftest
        COMMAND $<TARGET_FILE:legochess_recomp> --check --config "${LEGOCHESS_SELFTEST_CONFIG}")
    set_tests_properties(host_check_selftest PROPERTIES
        PASS_REGULAR_EXPRESSION "\\[check\\] result: OK")
    add_test(NAME launcher_ui_selftest
        COMMAND $<TARGET_FILE:legochess_recomp> --launcher --config "${LEGOCHESS_SELFTEST_CONFIG}")
    set_tests_properties(launcher_ui_selftest PROPERTIES
        ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy;LEGOCHESS_UI_TEST_HIDDEN=1;LEGOCHESS_LAUNCHER_DUMP=${CMAKE_CURRENT_BINARY_DIR}/launcher_ui_selftest.bmp"
        PASS_REGULAR_EXPRESSION "UI written to")
endif()
