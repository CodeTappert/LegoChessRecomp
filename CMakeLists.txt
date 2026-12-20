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

set(PCRECOMP_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/pcrecomp")
set(PCRECOMP_HLE_DIR "${PCRECOMP_ROOT}/runtime/win32hle")
if(NOT EXISTS "${PCRECOMP_HLE_DIR}/win32hle.h")
    message(FATAL_ERROR
        "pcrecomp submodule is missing. Run: git submodule update --init --recursive")
endif()

# We provide our own main() and use SDL with SDL_MAIN_HANDLED. SDL2's CMake
# package otherwise adds -mwindows and SDL2main to executables.
set(SDL2_NO_MWINDOWS 1)
find_package(SDL2 CONFIG REQUIRED)
find_package(SDL2_ttf CONFIG REQUIRED)
find_package(Threads REQUIRED)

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
endif()

# Optional game-host target. Generated C is always made from the user's own
# executable and is not part of this repository.
set(LEGOCHESS_RECOMP_DIR "" CACHE PATH
    "Directory containing generated recomp_*.c (for example work/en/recomp)")

if(LEGOCHESS_RECOMP_DIR)
    file(GLOB LEGOCHESS_RECOMP_SOURCES CONFIGURE_DEPENDS
        "${LEGOCHESS_RECOMP_DIR}/recomp_*.c")
    if(NOT LEGOCHESS_RECOMP_SOURCES)
        message(FATAL_ERROR
            "LEGOCHESS_RECOMP_DIR is set but contains no recomp_*.c: "
            "${LEGOCHESS_RECOMP_DIR}")
    endif()

    add_executable(legochess_recomp
        src/host_main.c
        ${LEGOCHESS_RECOMP_SOURCES}
    )
    target_include_directories(legochess_recomp PRIVATE "${LEGOCHESS_RECOMP_DIR}")
    target_link_libraries(legochess_recomp PRIVATE pcrecomp_hle)

    # Generated functions call each other without per-TU prototypes, so force
    # in the generated declaration header. Keep generated code unoptimised for
    # fast bring-up iterations; the runtime stays optimised.
    set_source_files_properties(${LEGOCHESS_RECOMP_SOURCES} PROPERTIES
        COMPILE_OPTIONS "-include;${LEGOCHESS_RECOMP_DIR}/recomp_funcs.h;-O0"
    )

    if(WIN32)
        add_custom_command(TARGET legochess_recomp POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "$<TARGET_FILE:SDL2::SDL2>" "$<TARGET_FILE_DIR:legochess_recomp>"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "$<TARGET_FILE:SDL2_ttf::SDL2_ttf>" "$<TARGET_FILE_DIR:legochess_recomp>"
        )
    endif()
endif()
