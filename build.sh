#!/bin/sh
# Build a Linux x86-64 LEGO Chess host from your own ISO.
# The script applies the pcrecomp patch, extracts the ISO/update, lifts the
# executable, builds the host and optionally runs the CTest checks. No game
# data or toolchain is downloaded.
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
cd "$ROOT"

die()
{
    printf 'build.sh: %s\n' "$*" >&2
    exit 1
}

usage()
{
    cat <<'EOF'
Usage: ./build.sh --language en --iso "LEGO Chess.iso" --patch "Upgrade206b_int.exe"

Build the Linux x86-64 host from a legally obtained ISO. For the 2.06B update
host, --iso and --patch are required. For a 1.0 base host, use --base and omit
--patch. Relative paths are resolved from the repository root. The checkout must
be a Git repository so Git can initialize and patch the pcrecomp submodule.
FFmpeg development libraries are required for movie playback unless --no-ffmpeg
is passed.

Required for an update build:
  -l, --language en|de|it   Disc language (required)
  -i, --iso PATH            Original game ISO
  -p, --patch PATH          Official 2.06B update executable or ZIP

Build selection:
      --base                Build an unupdated 1.0 base host
      --no-ffmpeg           Build without AVI movie playback
      --test                Run the host/runtime CTest checks

Dependencies and tools:
      --deps-root DIR       Prefix containing SDL2, SDL2_ttf and FFmpeg dev files
      --sdl2-prefix DIR     SDL2 development prefix
      --sdl2-ttf-prefix DIR SDL2_ttf development prefix
      --ffmpeg-root DIR     FFmpeg development prefix
      --cmake PATH          CMake executable (default: cmake)
      --ninja PATH          Ninja executable (default: find ninja; else Make)
      --cc PATH             C compiler (default: cc, else gcc)
      --python PATH         Python 3.10+ executable (default: python3)

Output and incremental work:
      --build-dir DIR       Build directory (default: build/linux-x64[-...])
      --game-dir DIR        Extracted runtime game data
      --work-dir DIR        Extracted original executables/work files
      --recomp-dir DIR      Generated C directory
      --jobs N              Parallel build jobs (default: CPU count)
      --clean               Remove the selected build directory first
      --skip-extract        Reuse existing extracted data
      --skip-lift           Reuse existing generated C

Examples:
  ./build.sh --language en --iso "/path/LEGO Chess.iso" \
    --patch "/path/Upgrade206b_int.exe"

  ./build.sh --language de --iso "/path/LEGO Schach (Germany).iso" --base

  ./build.sh --language en --iso "/path/LEGO Chess.iso" \
    --patch "/path/Upgrade206b_int.exe" --deps-root /opt/lego-deps --test
EOF
}

root_path()
{
    case $1 in
        /*) printf '%s\n' "$1" ;;
        *) printf '%s\n' "$ROOT/$1" ;;
    esac
}

abs_tool()
{
    case $1 in
        /*) printf '%s\n' "$1" ;;
        */*) printf '%s\n' "$ROOT/$1" ;;
        *) printf '%s\n' "$1" ;;
    esac
}

resolve_program()
{
    program_label=$1
    program_value=$2
    program_fallback=$3
    if [ -n "$program_value" ]; then
        if command -v "$program_value" >/dev/null 2>&1; then
            abs_tool "$(command -v "$program_value")"
            return 0
        fi
        if [ -x "$program_value" ]; then
            abs_tool "$program_value"
            return 0
        fi
        die "$program_label not found: $program_value"
    fi
    program_found=$(command -v "$program_fallback" 2>/dev/null || true)
    [ -n "$program_found" ] || die "$program_label not found on PATH (looked for $program_fallback)."
    abs_tool "$program_found"
}

add_prefix()
{
    if [ -z "$PREFIX_PATH" ]; then
        PREFIX_PATH=$1
    else
        PREFIX_PATH="$PREFIX_PATH;$1"
    fi
}

LANGUAGE=
ISO=
PATCH=
BASE=0
BUILD_DIR_OPT=
GAME_DIR_OPT=
WORK_DIR_OPT=
RECOMP_DIR_OPT=
DEPS_ROOT_OPT=
SDL2_PREFIX_OPT=
SDL2_TTF_PREFIX_OPT=
FFMPEG_ROOT_OPT=
NO_FFMPEG=0
CMAKE_OPT=
NINJA_OPT=
CC_OPT=
PYTHON_OPT=
JOBS=${JOBS:-}
SKIP_EXTRACT=0
SKIP_LIFT=0
CLEAN=0
TEST=0

while [ $# -gt 0 ]; do
    case $1 in
        -l|--language)
            [ $# -ge 2 ] || die "missing value for $1"
            LANGUAGE=$2
            shift 2
            ;;
        -i|--iso)
            [ $# -ge 2 ] || die "missing value for $1"
            ISO=$2
            shift 2
            ;;
        -p|--patch)
            [ $# -ge 2 ] || die "missing value for $1"
            PATCH=$2
            shift 2
            ;;
        --base)
            BASE=1
            shift
            ;;
        --build-dir)
            [ $# -ge 2 ] || die "missing value for $1"
            BUILD_DIR_OPT=$2
            shift 2
            ;;
        --game-dir)
            [ $# -ge 2 ] || die "missing value for $1"
            GAME_DIR_OPT=$2
            shift 2
            ;;
        --work-dir)
            [ $# -ge 2 ] || die "missing value for $1"
            WORK_DIR_OPT=$2
            shift 2
            ;;
        --recomp-dir)
            [ $# -ge 2 ] || die "missing value for $1"
            RECOMP_DIR_OPT=$2
            shift 2
            ;;
        --deps-root)
            [ $# -ge 2 ] || die "missing value for $1"
            DEPS_ROOT_OPT=$2
            shift 2
            ;;
        --sdl2-prefix)
            [ $# -ge 2 ] || die "missing value for $1"
            SDL2_PREFIX_OPT=$2
            shift 2
            ;;
        --sdl2-ttf-prefix)
            [ $# -ge 2 ] || die "missing value for $1"
            SDL2_TTF_PREFIX_OPT=$2
            shift 2
            ;;
        --ffmpeg-root)
            [ $# -ge 2 ] || die "missing value for $1"
            FFMPEG_ROOT_OPT=$2
            shift 2
            ;;
        --no-ffmpeg)
            NO_FFMPEG=1
            shift
            ;;
        --cmake)
            [ $# -ge 2 ] || die "missing value for $1"
            CMAKE_OPT=$2
            shift 2
            ;;
        --ninja)
            [ $# -ge 2 ] || die "missing value for $1"
            NINJA_OPT=$2
            shift 2
            ;;
        --cc)
            [ $# -ge 2 ] || die "missing value for $1"
            CC_OPT=$2
            shift 2
            ;;
        --python)
            [ $# -ge 2 ] || die "missing value for $1"
            PYTHON_OPT=$2
            shift 2
            ;;
        --jobs)
            [ $# -ge 2 ] || die "missing value for $1"
            JOBS=$2
            shift 2
            ;;
        --skip-extract)
            SKIP_EXTRACT=1
            shift
            ;;
        --skip-lift)
            SKIP_LIFT=1
            shift
            ;;
        --clean)
            CLEAN=1
            shift
            ;;
        --test)
            TEST=1
            shift
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        --)
            shift
            [ $# -eq 0 ] || die "unexpected argument: $1"
            break
            ;;
        *)
            die "unknown option: $1 (try --help)"
            ;;
    esac
done

[ -n "$LANGUAGE" ] || die "--language is required (en, de or it)"
case $LANGUAGE in
    en|de|it) ;;
    *) die "unsupported language: $LANGUAGE (use en, de or it)" ;;
esac

if [ "$BASE" -eq 1 ]; then
    MODE=base
else
    MODE=update
fi

if [ "$MODE" = base ] && [ -n "$PATCH" ]; then
    die "--patch cannot be used with --base; the base host starts from the unupdated 1.0 disc."
fi

if [ -n "$ISO" ]; then
    ISO_PATH=$(root_path "$ISO")
else
    ISO_PATH=
fi
if [ -n "$PATCH" ]; then
    PATCH_PATH=$(root_path "$PATCH")
else
    PATCH_PATH=
fi

if [ "$SKIP_EXTRACT" -eq 0 ]; then
    [ -n "$ISO" ] || die "--iso is required unless --skip-extract is used"
    [ -f "$ISO_PATH" ] || die "ISO not found: $ISO_PATH"
    if [ "$MODE" = update ]; then
        [ -n "$PATCH" ] || die "--patch is required for the 2.06B update host. Use --base for a 1.0 base host."
        [ -f "$PATCH_PATH" ] || die "update file not found: $PATCH_PATH"
    fi
fi

if [ -z "$GAME_DIR_OPT" ]; then
    if [ "$MODE" = base ]; then
        GAME_DIR="$ROOT/work/$LANGUAGE/base_game"
    else
        GAME_DIR="$ROOT/game/$LANGUAGE"
    fi
else
    GAME_DIR=$(root_path "$GAME_DIR_OPT")
fi

if [ -z "$WORK_DIR_OPT" ]; then
    if [ "$MODE" = base ]; then
        WORK_DIR="$ROOT/work/$LANGUAGE/base_work"
    else
        WORK_DIR="$ROOT/work/$LANGUAGE"
    fi
else
    WORK_DIR=$(root_path "$WORK_DIR_OPT")
fi

if [ -z "$RECOMP_DIR_OPT" ]; then
    if [ "$MODE" = base ]; then
        RECOMP_DIR="$ROOT/work/$LANGUAGE/recomp_base"
    else
        RECOMP_DIR="$WORK_DIR/recomp"
    fi
else
    RECOMP_DIR=$(root_path "$RECOMP_DIR_OPT")
fi

if [ -z "$BUILD_DIR_OPT" ]; then
    if [ "$MODE" = base ]; then
        case $LANGUAGE in
            en) BUILD_DIR="$ROOT/build/linux-x64-base" ;;
            de) BUILD_DIR="$ROOT/build/linux-x64-de-base" ;;
            it) BUILD_DIR="$ROOT/build/linux-x64-it-base" ;;
        esac
    else
        BUILD_DIR="$ROOT/build/linux-x64"
    fi
else
    BUILD_DIR=$(root_path "$BUILD_DIR_OPT")
fi

if [ -z "$JOBS" ]; then
    JOBS=$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)
fi
case $JOBS in
    ''|*[!0-9]*) die "--jobs must be a positive integer" ;;
esac
[ "$JOBS" -ge 1 ] || die "--jobs must be a positive integer"

PYTHON_TOOL=$(resolve_program 'Python' "$PYTHON_OPT" python3)
CMAKE_TOOL=$(resolve_program 'CMake' "$CMAKE_OPT" cmake)
GIT_TOOL=$(resolve_program 'Git' '' git)

NINJA_TOOL=
if [ -n "$NINJA_OPT" ]; then
    NINJA_TOOL=$(resolve_program 'Ninja' "$NINJA_OPT" ninja)
elif command -v ninja >/dev/null 2>&1; then
    NINJA_TOOL=$(command -v ninja)
    NINJA_TOOL=$(abs_tool "$NINJA_TOOL")
fi

if [ -n "$CC_OPT" ]; then
    CC_TOOL=$(resolve_program 'C compiler' "$CC_OPT" cc)
elif command -v cc >/dev/null 2>&1; then
    CC_TOOL=$(command -v cc)
    CC_TOOL=$(abs_tool "$CC_TOOL")
elif command -v gcc >/dev/null 2>&1; then
    CC_TOOL=$(command -v gcc)
    CC_TOOL=$(abs_tool "$CC_TOOL")
else
    die "C compiler (cc or gcc) not found. Install a C compiler or pass --cc."
fi

if ! "$PYTHON_TOOL" -c 'import sys; raise SystemExit(0 if sys.version_info >= (3, 10) else 1)' >/dev/null 2>&1; then
    die "Python 3.10 or newer is required: $PYTHON_TOOL"
fi
if [ "$SKIP_EXTRACT" -eq 0 ]; then
    if ! "$PYTHON_TOOL" -c 'import pycdlib' >/dev/null 2>&1; then
        die "Python package pycdlib is missing. Install requirements.txt, for example: \"$PYTHON_TOOL\" -m pip install -r requirements.txt"
    fi
fi
if [ "$SKIP_LIFT" -eq 0 ]; then
    if ! "$PYTHON_TOOL" -c 'import capstone; parts = tuple(int(x) for x in capstone.__version__.split(".")[:3]); raise SystemExit(0 if parts >= (5, 0, 7) else 1)' >/dev/null 2>&1; then
        die "Python package capstone 5.0.7 or newer is required. Install requirements-lift.txt, for example: \"$PYTHON_TOOL\" -m pip install -r requirements-lift.txt"
    fi
fi

COMPILER_MACHINE=$("$CC_TOOL" -dumpmachine 2>/dev/null || true)
case $COMPILER_MACHINE in
    *x86_64*) ;;
    *) die "the selected compiler is not an x86-64 compiler: $CC_TOOL ($COMPILER_MACHINE)" ;;
esac

if [ ! -e "$ROOT/.git" ]; then
    die "this is not a Git checkout. Clone the repository with Git so third_party/pcrecomp can be initialized."
fi

SUBMODULE="$ROOT/third_party/pcrecomp"
if [ ! -f "$SUBMODULE/runtime/win32hle/win32hle.h" ]; then
    printf '== pcrecomp submodule ==\n'
    "$GIT_TOOL" -C "$ROOT" submodule update --init --recursive || die "pcrecomp submodule initialization failed."
fi

PATCH_FILE="$ROOT/patches/pcrecomp-win64-host.patch"
if "$GIT_TOOL" -C "$SUBMODULE" apply --reverse --check "$PATCH_FILE" >/dev/null 2>&1; then
    printf '== pcrecomp patch: already applied ==\n'
else
    if ! "$GIT_TOOL" -C "$SUBMODULE" apply --check "$PATCH_FILE" >/dev/null 2>&1; then
        die "pcrecomp host patch does not apply. Verify third_party/pcrecomp is at the pinned commit."
    fi
    "$GIT_TOOL" -C "$SUBMODULE" apply "$PATCH_FILE" || die "pcrecomp host patch failed to apply."
    printf '== pcrecomp patch: applied ==\n'
fi

PREFIX_PATH=
DEPS_ROOT=
if [ -n "$DEPS_ROOT_OPT" ]; then
    DEPS_ROOT=$(root_path "$DEPS_ROOT_OPT")
    [ -d "$DEPS_ROOT" ] || die "dependency root not found: $DEPS_ROOT"
    add_prefix "$DEPS_ROOT"
fi
if [ -n "$SDL2_PREFIX_OPT" ]; then
    SDL2_PREFIX=$(root_path "$SDL2_PREFIX_OPT")
    [ -d "$SDL2_PREFIX" ] || die "SDL2 prefix not found: $SDL2_PREFIX"
    add_prefix "$SDL2_PREFIX"
fi
if [ -n "$SDL2_TTF_PREFIX_OPT" ]; then
    SDL2_TTF_PREFIX=$(root_path "$SDL2_TTF_PREFIX_OPT")
    [ -d "$SDL2_TTF_PREFIX" ] || die "SDL2_ttf prefix not found: $SDL2_TTF_PREFIX"
    add_prefix "$SDL2_TTF_PREFIX"
fi

FFMPEG_ROOT=
if [ "$NO_FFMPEG" -eq 0 ]; then
    if [ -n "$FFMPEG_ROOT_OPT" ]; then
        FFMPEG_ROOT=$(root_path "$FFMPEG_ROOT_OPT")
        [ -d "$FFMPEG_ROOT" ] || die "FFmpeg root not found: $FFMPEG_ROOT"
    elif [ -n "$DEPS_ROOT" ]; then
        FFMPEG_ROOT=$DEPS_ROOT
    fi
fi

printf 'LEGO Chess build: %s (%s)\n' "$LANGUAGE" "$MODE"
printf 'Repository: %s\n' "$ROOT"
printf 'Python: %s\n' "$PYTHON_TOOL"
printf 'CMake: %s\n' "$CMAKE_TOOL"
if [ -n "$NINJA_TOOL" ]; then
    printf 'Ninja: %s\n' "$NINJA_TOOL"
else
    printf 'Generator: CMake default (Ninja not found)\n'
fi
printf 'Compiler: %s\n' "$CC_TOOL"
if [ -n "$PREFIX_PATH" ]; then
    printf 'Dependency prefixes: %s\n' "$PREFIX_PATH"
fi
if [ "$NO_FFMPEG" -eq 1 ]; then
    printf 'FFmpeg: disabled\n'
elif [ -n "$FFMPEG_ROOT" ]; then
    printf 'FFmpeg: %s\n' "$FFMPEG_ROOT"
else
    printf 'FFmpeg: system packages\n'
fi

if [ "$SKIP_EXTRACT" -eq 0 ]; then
    printf '== extract %s ==\n' "$LANGUAGE"
    if [ "$MODE" = update ]; then
        "$PYTHON_TOOL" "$ROOT/extract_game.py" \
            --iso "$ISO_PATH" --patch "$PATCH_PATH" \
            --game-dir "$GAME_DIR" --work-dir "$WORK_DIR" || die "Game-data extraction failed."
    else
        "$PYTHON_TOOL" "$ROOT/extract_game.py" \
            --iso "$ISO_PATH" \
            --game-dir "$GAME_DIR" --work-dir "$WORK_DIR" || die "Game-data extraction failed."
    fi
else
    printf '== extract: skipped ==\n'
fi

if [ "$MODE" = base ]; then
    LIFT_EXE="$WORK_DIR/original/base/Lego Chess.exe"
else
    LIFT_EXE="$WORK_DIR/original/2.06b/Lego Chess.exe"
fi
[ -f "$LIFT_EXE" ] || die "the extracted executable needed for lifting was not found: $LIFT_EXE"

if [ "$SKIP_LIFT" -eq 0 ]; then
    printf '== lift %s executable ==\n' "$LANGUAGE"
    if [ "$MODE" = base ] && [ "$LANGUAGE" = en ]; then
        "$PYTHON_TOOL" "$ROOT/tools/lift_game.py" --exe "$LIFT_EXE" --out "$RECOMP_DIR" --seed 0x00468620 || die "Game executable lifting failed."
    else
        "$PYTHON_TOOL" "$ROOT/tools/lift_game.py" --exe "$LIFT_EXE" --out "$RECOMP_DIR" || die "Game executable lifting failed."
    fi
else
    printf '== lift: skipped ==\n'
fi
[ -d "$RECOMP_DIR" ] || die "generated recompilation directory not found: $RECOMP_DIR"

if [ "$CLEAN" -eq 1 ] && [ -d "$BUILD_DIR" ]; then
    ROOT_REAL=$(CDPATH= cd -- "$ROOT" && pwd -P)
    BUILD_REAL=$(CDPATH= cd -- "$BUILD_DIR" 2>/dev/null && pwd -P) || die "cannot resolve build directory for --clean: $BUILD_DIR"
    if [ -z "$BUILD_REAL" ] || [ "$BUILD_REAL" = "/" ] || [ "$BUILD_REAL" = "$ROOT_REAL" ]; then
        die "refusing to clean dangerous build directory: $BUILD_DIR"
    fi
    case "$ROOT_REAL/" in
        "$BUILD_REAL/"*) die "refusing to clean build directory that contains the repository: $BUILD_DIR" ;;
    esac
    printf '== clean %s ==\n' "$BUILD_DIR"
    rm -rf -- "$BUILD_DIR"
fi

set -- -S "$ROOT" -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE=Release
if [ -n "$NINJA_TOOL" ]; then
    set -- "$@" -G Ninja -DCMAKE_MAKE_PROGRAM="$NINJA_TOOL"
fi
set -- "$@" \
    -DCMAKE_C_COMPILER="$CC_TOOL" \
    -DPython3_EXECUTABLE="$PYTHON_TOOL" \
    -DLEGOCHESS_RECOMP_DIR="$RECOMP_DIR"
if [ -n "$PREFIX_PATH" ]; then
    set -- "$@" -DCMAKE_PREFIX_PATH="$PREFIX_PATH"
fi
if [ "$NO_FFMPEG" -eq 1 ]; then
    set -- "$@" -DLEGOCHESS_WITH_FFMPEG=OFF
else
    set -- "$@" -DLEGOCHESS_WITH_FFMPEG=ON
    if [ -n "$FFMPEG_ROOT" ]; then
        set -- "$@" -DLEGOCHESS_FFMPEG_ROOT="$FFMPEG_ROOT"
    fi
fi

printf '== configure ==\n'
"$CMAKE_TOOL" "$@" || die "CMake configuration failed."

if [ "$NO_FFMPEG" -eq 0 ]; then
    if ! grep -q '^LEGOCHESS_FFMPEG_AVFORMAT:FILEPATH=/' "$BUILD_DIR/CMakeCache.txt" 2>/dev/null; then
        die "FFmpeg development files were not found, so AVI movie playback would be disabled. Install the FFmpeg development packages (see docs/BUILD.md), pass --ffmpeg-root/--deps-root, or use --no-ffmpeg."
    fi
fi

printf '== build ==\n'
"$CMAKE_TOOL" --build "$BUILD_DIR" --parallel "$JOBS" || die "Build failed."

if [ "$TEST" -eq 1 ]; then
    CTEST_TOOL=$(command -v ctest 2>/dev/null || true)
    if [ -z "$CTEST_TOOL" ]; then
        CMAKE_DIR=$(dirname -- "$CMAKE_TOOL")
        if [ -x "$CMAKE_DIR/ctest" ]; then
            CTEST_TOOL="$CMAKE_DIR/ctest"
        fi
    fi
    [ -n "$CTEST_TOOL" ] || die "ctest was not found next to CMake or on PATH."
    printf '== CTest ==\n'
    SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
        "$CTEST_TOOL" --test-dir "$BUILD_DIR" --output-on-failure || die "CTest checks failed."
fi

HOST="$BUILD_DIR/legochess_recomp"
[ -x "$HOST" ] || die "the build finished but the host was not produced: $HOST"
GAME_EXE="$GAME_DIR/Lego Chess.exe"

printf '\n== done ==\n'
printf 'Host: %s\n' "$HOST"
printf 'Game data: %s\n' "$GAME_DIR"
printf '\nTo use the launcher, set these keys in legochess.ini:\n'
printf '  host_linux=%s\n' "$HOST"
printf '  exe=%s\n' "$GAME_EXE"
printf '  data=%s\n' "$GAME_DIR"
printf '  language=%s\n' "$LANGUAGE"
printf '  opengl=1\n'
printf '\nThen run ./legochess.sh.\n'
printf '\nOr run directly:\n'
printf '  "%s" --exe "%s" --data "%s" --language %s --opengl\n' "$HOST" "$GAME_EXE" "$GAME_DIR" "$LANGUAGE"
if [ "$TEST" -eq 0 ]; then
    printf '\nUse --test to run the host/runtime CTest checks.\n'
fi
