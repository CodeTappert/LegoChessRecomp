# Build and run guide

This is the full build matrix for LEGO Chess. See the [README](../README.md) for
the short version, requirements and credits.

The repository contains no game data. You must supply your own ISO or disc
image and, for the default host, the official 2.06B update.

Clone the repository and enter it. A Git checkout is required because the build
scripts initialize and patch the pcrecomp submodule; the scripts do that
automatically if you did not use `--recursive`:

```sh
git clone --recursive https://github.com/CodeTappert/LegoChessRecomp.git
cd LegoChessRecomp
```

A GitHub source ZIP is not sufficient because it does not contain `pcrecomp`.

## One-command Windows build

`build.ps1` applies the pcrecomp patch, extracts the ISO and update, lifts the
executable, configures and builds the host, and stages the runtime DLLs. It does
not download any toolchain or game data. PowerShell 7 (`pwsh`) and the Python
requirements are prerequisites:

```powershell
pip install -r requirements.txt -r requirements-lift.txt
```

```powershell
pwsh ./build.ps1 -Language en `
  -Iso "D:\isos\LEGO Chess.iso" `
  -Patch "D:\isos\Upgrade206b_int.exe"
```

For a base 1.0 host, add `-Base` and omit `-Patch`:

```powershell
pwsh ./build.ps1 -Language de `
  -Iso "D:\isos\LEGO Schach (Germany).iso" -Base
```

The script finds CMake and Ninja on PATH or in Visual Studio Build Tools, MinGW
GCC on PATH, and SDL2/SDL2_ttf/FFmpeg under `C:\deps` or the repository's parent
`tools` directory. The expected package layouts are:

```text
C:\deps\SDL2-*\x86_64-w64-mingw32
C:\deps\SDL2_ttf-*\x86_64-w64-mingw32
C:\deps\ffmpeg-*
```

(The script also accepts the same packages under a `sdl2`, `sdl2_ttf` and
`ffmpeg` subdirectory.) Use `-DepsRoot <dir>` to search somewhere else, or pass
`-Sdl2Prefix`, `-Sdl2TtfPrefix` and `-FFmpegRoot` explicitly. Use `-NoFFmpeg` to
build without movie playback. `-CMake`, `-Ninja`, `-CCompiler` and `-Python`
override the detected programs.

Other useful options:

- `-Test` runs the host/runtime CTest checks after building.
- `-Clean` removes the selected build directory first.
- `-SkipExtract` and `-SkipLift` reuse existing game data or generated C.
- `-GameDir`, `-WorkDir`, `-RecompDir` and `-BuildDir` override the default
  ignored directories.
- `-Jobs` sets the parallel build count.

The update host is written to `build/host-x64`; base hosts go to
`build/host-x64-base`, `build/host-x64-de-base` or `build/host-x64-it-base`.
The script copies SDL2, SDL2_ttf, FFmpeg and the MinGW runtime DLLs beside the
host and prints the `legochess.ini` keys and direct run command.

## One-command Linux build

On x86-64 Linux, install the packages listed under "Linux host build" below and
the same Python requirements as above. The `build.sh` helper is POSIX `sh`
(Bash is not required) and runs the same patch/extract/lift/build flow:

```sh
./build.sh --language en \
  --iso "/path/LEGO Chess.iso" \
  --patch "/path/Upgrade206b_int.exe"
```

For a 1.0 base host, use `--base` and omit `--patch`:

```sh
./build.sh --language de \
  --iso "/path/LEGO Schach (Germany).iso" --base
```

It uses Ninja when available and otherwise CMake's default generator. FFmpeg
development libraries are required for movie playback unless `--no-ffmpeg` is
used; use `--deps-root`, `--sdl2-prefix`, `--sdl2-ttf-prefix` and
`--ffmpeg-root` for non-system packages. `--cmake`, `--ninja`, `--cc` and
`--python` override tools. Other options mirror `build.ps1`: `--test`, `--clean`,
`--skip-extract`, `--skip-lift`, `--jobs`, `--game-dir`, `--work-dir`,
`--recomp-dir` and `--build-dir`.

The update host is written to `build/linux-x64`; base hosts go to
`build/linux-x64-base`, `build/linux-x64-de-base` or `build/linux-x64-it-base`.
The script prints the `legochess.ini` keys and direct run command. Relative
paths are resolved from the repository root.

The sections below are the equivalent manual build steps, useful when you need
to customize a toolchain or investigate a failure.

## Prepare pcrecomp

The Windows host uses the pcrecomp runtime, pinned as a submodule at
`third_party/pcrecomp` (`5c61db4c98cded9c79acb5ff98dea9b907527f4b`). The host
needs a small runtime patch for the host-supplied virtual OpenGL module, MinGW
data linkage and safe validation of guest heap pointers:

```powershell
git submodule update --init --recursive
git -C third_party/pcrecomp apply ../../patches/pcrecomp-win64-host.patch
```

No compiler toolchain, SDL or FFmpeg package is downloaded by this repository.
The host was tested with MinGW-w64 GCC 16.1.0, SDL2 2.32.10, SDL2_ttf 2.24.0
and a shared FFmpeg 8.1 build.

## Extract the game data

`extract_game.py` needs `pycdlib`:

```powershell
pip install -r requirements.txt
```

Use one data/work pair per language so the language sets do not overwrite each
other. The default 2.06B host uses the official update on top of a local base
disc:

```powershell
python extract_game.py --iso "D:\isos\LEGO Chess.iso" `
  --patch "D:\isos\Upgrade206b_int.exe" `
  --game-dir game/en --work-dir work/en

python extract_game.py --iso "D:\isos\LEGO Schach (Germany).iso" `
  --patch "D:\isos\Upgrade206b_int.exe" `
  --game-dir game/de --work-dir work/de

python extract_game.py --iso "D:\isos\LEGO Scacchi (Italy) (Rerelease).iso" `
  --patch "D:\isos\Upgrade206b_int.exe" `
  --game-dir game/it --work-dir work/it
```

Useful options:

```text
--game-dir DIR         runtime data output (default: game)
--work-dir DIR         original modules/build metadata (default: work)
--allow-unknown-build  proceed with an unverified build (inspection only)
```

The extractor:

- extracts `main.z`, `pirates.res`, `western.res`, `tutorial.res` and the
  `intro/` movie tree from the ISO;
- installs all loose game assets from `main.z` into `<game-dir>`, including
  graphics, menus, sounds and tutorials;
- recovers the localized UI string table from `_SETUP.LIB` and writes it as
  `text.txt`. This is the table the game loads; some alternate installer ISOs
  omit the loose file, so sourcing it from the disc's setup library is required;
- verifies the known core-file hashes and reports the detected language/build;
- extracts the localized base `Lego Chess.exe` and renderer DLLs from `main.z`
  into `<work-dir>/original/base/`;
- when supplied, extracts the 2.06B executable and plugins into
  `<work-dir>/original/2.06b/`, and installs the 2.06B executable,
  `puzzles2.cdf` and the registration/scrapbook BMPs into `<game-dir>`;
- deliberately leaves the DirectX, Glide and Software renderer plugin DLLs out
  of `<game-dir>`; the host supplies the native OpenGL driver, so none of those
  retail renderer plugins are needed;
- handles the case difference between the 1.0 `*_PlugIn.dll` and 2.06B
  `*_Plugin.dll` names when overlaying the update;
- writes `<work-dir>/extracted.json` with source hashes, the selected text-table
  hash, asset counts and the selected baseline, and copies the same metadata to
  `<game-dir>/extracted.json` so the host can select the language automatically.

The command fails closed on an unsupported ISO or update unless
`--allow-unknown-build` is explicitly passed. The default host build targets the
2.06B executable; supply `--patch` for a runnable update data directory. For a
1.0 base-only runtime, run the same command without `--patch`, using separate
directories so the update and base sets do not overwrite each other:

```powershell
python extract_game.py --iso "D:\isos\LEGO Chess.iso" `
  --game-dir work/en/base_game --work-dir work/en/base_work

python extract_game.py --iso "D:\isos\LEGO Schach (Germany).iso" `
  --game-dir work/de/base_game --work-dir work/de/base_work

python extract_game.py --iso "D:\isos\LEGO Scacchi (Italy) (Rerelease).iso" `
  --game-dir work/it/base_game --work-dir work/it/base_work
```

The English, German and Italian 1.0 base executables are supported by separate
lifts and hosts; see [Base 1.0 hosts](#base-10-hosts) below.

## Lift the game executable

The lift needs `capstone` 5.0.7 or newer:

```powershell
pip install -r requirements-lift.txt
```

Lift the user-supplied 2.06B executable with pcrecomp's tools. The driver
performs pcrecomp's normal discovery plus missing entry-point recovery. It also
scans for function pointers materialized by `lea`, which the stock recovery pass
does not inspect. The retail renderer plugins are analyzed separately but are
not linked into the native host:

```powershell
python tools/lift_game.py --exe "work/en/original/2.06b/Lego Chess.exe" `
  --out work/en/recomp
```

The tool writes a `recomp_manifest.json` next to the generated C listing the
source hash, function count and automatically recovered entry points. It also
post-processes the generated C to call the host's optional click assist at the
board-selection site of the 2.06B and 1.0 base engines; the assist is a
config/CLI toggle (the host's built-in default is off; see the launcher section
in the README).

## Build the Windows update host

The update host links the 2.06B generated module. With the SDL2 prefixes and
FFmpeg prefix extracted on disk:

```powershell
cmake -S . -B build/host-x64 -G Ninja `
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=gcc `
  "-DCMAKE_PREFIX_PATH=C:\deps\SDL2-2.32.10\x86_64-w64-mingw32;C:\deps\SDL2_ttf-2.24.0\x86_64-w64-mingw32" `
  "-DLEGOCHESS_FFMPEG_ROOT=C:\deps\ffmpeg-n8.1-latest-win64-gpl-shared-8.1" `
  "-DLEGOCHESS_RECOMP_DIR=C:/path/to/work/en/recomp"
cmake --build build/host-x64
```

`LEGOCHESS_FFMPEG_ROOT` points at an FFmpeg prefix containing `include/`, `lib/`
and `bin/`; CMake copies the `avcodec`, `avformat`, `avutil`, `swscale` and
`swresample` DLLs (and the FFmpeg license file) beside the host. If the variable
is omitted and no FFmpeg development files are on the default search path, the
host still builds and skips AVI movies. Pass `-DLEGOCHESS_WITH_FFMPEG=OFF` to
force a movie-less build even when FFmpeg is installed.

Run the native host from the game data directory. The `--opengl` flag creates
the SDL/OpenGL window and registers the host's virtual OpenGL KLib plugin; no
retail renderer plugin or `--preload` is needed:

```powershell
build/host-x64/legochess_recomp.exe `
  --exe "game/en/Lego Chess.exe" `
  --data game/en `
  --opengl

# German and Italian use the same executable with localized data.
build/host-x64/legochess_recomp.exe --exe "game/de/Lego Chess.exe" `
  --data game/de --opengl --language de
build/host-x64/legochess_recomp.exe --exe "game/it/Lego Chess.exe" `
  --data game/it --opengl --language it
```

For a windowless host smoke test, add `--headless` with `--opengl`; the engine
driver setup and game logic run without presenting a window.

## Base 1.0 hosts

Each 1.0 executable has no update overlay and is linked as its own host binary.
The releases differ in layout:

| Host | Entry | Image span | KLib texture-format table |
|---|---|---|---|
| English 1.0 | `0x004678C0` | `0x2F7000` | `0x006B9B80` |
| German/Italian 1.0 | `0x00467BD0` | `0x2F9000` | `0x006BBB40` |

The English executable needs a registration seed; the German and Italian
executables lift without one:

```powershell
python tools/lift_game.py --exe "work/en/base_work/original/base/Lego Chess.exe" `
  --out work/en/recomp_base --seed 0x00468620
python tools/lift_game.py --exe "work/de/base_work/original/base/Lego Chess.exe" `
  --out work/de/recomp_base
python tools/lift_game.py --exe "work/it/base_work/original/base/Lego Chess.exe" `
  --out work/it/recomp_base
```

The seed is the small registration function at `0x00468620`; without it the stock
recovery pass misses a `.data` function pointer and the English base starts with
an unresolved indirect call. The German and Italian lifts each contain 2,486
functions. Build one host per language using the update host build configuration
above, substituting the build directory and lifted module:

```text
build/host-x64-base       -> work/en/recomp_base  (English)
build/host-x64-de-base    -> work/de/recomp_base  (German)
build/host-x64-it-base    -> work/it/recomp_base  (Italian)
```

Use a clean game-data directory with the retail `KLIB_*` renderer DLLs removed
(setup does this) so the host's native OpenGL driver is the one that loads.
Select the host in `legochess.ini` with `host_windows` (or `host_linux`), and
point `exe`/`data` at the matching base data directory. Example for German:

```ini
host_windows=build\host-x64-de-base\legochess_recomp.exe
exe=work/de/base_game/Lego Chess.exe
data=work/de/base_game
```

The same pattern selects `build\host-x64-base` for English and
`build\host-x64-it-base` for Italian. The host reads the language from
`<data>/extracted.json`; `--language en`, `de` or `it` can override it.

The base engines use different KLib texture-format table addresses
(`0x006B9B80` for English, `0x006BBB40` for German/Italian and `0x006F38C0` for
2.06B) and need a small polygon depth bias to keep the 2D profile backdrop
behind the 3D feather. The host selects both automatically from the lifted entry
point.

The English base profile screen, profile creation, 3D room and `lmi.avi` intro
were validated on Windows; the German and Italian base profile screens, profile
creation and 3D rooms were validated against their base-only localized data.
The German and Italian 1.0 engines pass two stale pointers to `HeapFree` during
the profile-to-room transition. The host validates heap headers before freeing and
ignores those pointers (logging them); the rooms still render. The optional
board-selection click assist is injected into all three base lifts and uses the
matching English or German/Italian board layout selected from the engine entry
point. A clean explanation for the engine's stale pointers and longer gameplay
validation remain open; destination clicks still use the original hit test.

`--language` accepts `en`, `de` or `it`; `--langid` accepts any 16-bit Windows
LANGID (for example `0x0407`). If neither option is given, the host reads
`game_build.code` from `extracted.json` in the game data directory (written by
setup) and selects that language; a data directory without the manifest defaults
to English. An explicit option overrides the manifest. The host overrides
`GetSystemDefaultLangID` because the 2.06B executable chooses its language from
the primary Windows language.

## Linux host build

The same CMake target builds on x86-64 Linux when the generated module is
present. It needs a C compiler, CMake, Ninja (or Make), Python 3, SDL2,
SDL2_ttf, OpenGL and (for AVI movie playback) FFmpeg 6.1+ development headers.
Debian/Ubuntu:

```sh
sudo apt-get install git build-essential cmake ninja-build python3 python3-pip \
  libsdl2-dev libsdl2-ttf-dev libgl1-mesa-dev \
  libavformat-dev libavcodec-dev libavutil-dev libswscale-dev libswresample-dev
```

Alpine:

```sh
apk add git build-base cmake ninja python3 py3-pip pkgconf sdl2-dev sdl2_ttf-dev mesa-dev ffmpeg-dev
```

Without the FFmpeg development packages the manual CMake build still succeeds
and skips AVI movies. The one-command `build.sh` requires FFmpeg unless
`--no-ffmpeg` is passed.

Build the host with the helper (it defaults to the generated module in
`work/en/recomp`; override that with `LEGOCHESS_RECOMP_DIR`):

```sh
tools/build_linux.sh
```

Or manually:

```sh
cmake -S . -B build/linux-x64 -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DLEGOCHESS_RECOMP_DIR=work/en/recomp
cmake --build build/linux-x64 -j 8
SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
  ctest --test-dir build/linux-x64 --output-on-failure
```

Run the Linux host:

```sh
./build/linux-x64/legochess_recomp --exe "game/en/Lego Chess.exe" \
  --data game/en --opengl

./build/linux-x64/legochess_recomp --exe "game/de/Lego Chess.exe" \
  --data game/de --opengl --language de
./build/linux-x64/legochess_recomp --exe "game/it/Lego Chess.exe" \
  --data game/it --opengl --language it
```

The three 1.0 base hosts use the same source with their own lifted modules.
Configure them in separate build directories:

```sh
cmake -S . -B build/linux-x64-base -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DLEGOCHESS_RECOMP_DIR=work/en/recomp_base
cmake -S . -B build/linux-x64-de-base -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DLEGOCHESS_RECOMP_DIR=work/de/recomp_base
cmake -S . -B build/linux-x64-it-base -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DLEGOCHESS_RECOMP_DIR=work/it/recomp_base
cmake --build build/linux-x64-base -j 8
cmake --build build/linux-x64-de-base -j 8
cmake --build build/linux-x64-it-base -j 8

./build/linux-x64-base/legochess_recomp \
  --exe "work/en/base_game/Lego Chess.exe" --data work/en/base_game --opengl
./build/linux-x64-de-base/legochess_recomp \
  --exe "work/de/base_game/Lego Chess.exe" --data work/de/base_game \
  --opengl --language de
./build/linux-x64-it-base/legochess_recomp \
  --exe "work/it/base_game/Lego Chess.exe" --data work/it/base_game \
  --opengl --language it
```

For a windowless smoke test, add `--headless` and set
`SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy` when there is no display. A
renderer check without a desktop can run under Xvfb with Mesa's software
renderer; the verified setup was Alpine 3.20, GCC 13.2.1, CMake 3.29.3,
SDL2 2.28.5, SDL2_ttf 2.20.2, FFmpeg 6.1.1 and Mesa 24.0.9 llvmpipe (OpenGL 4.5
compatibility). The startup AVI intro frames were also rendered under Xvfb, and
the German and Italian 1.0 base hosts reached their localized 3D rooms.

## Developer test switches

These are not launcher configuration:

- `LEGOCHESS_GL_TEST_HIDDEN=1` hides the OpenGL window for automated runs.
- `LEGOCHESS_MEDIA_SKIP=1` makes AVI opens fail so the startup movies are skipped.
- `LEGOCHESS_GL_AUTO_MOVIE_WAIT_MS` adjusts how long the auto-profile harness
  waits for the startup AVI sequence before injecting input.
- `LEGOCHESS_CLICK_ASSIST_TRACE=1` logs each click-assist decision and the
  engine-specific board state.
- `LEGOCHESS_AUDIO_TRACE=1` logs DirectSound buffer categories, stream bus
  assignments and the AVI-to-FMV audio handoff.
- `LEGOCHESS_GL_CLICK_SCRIPT=<file>` runs a developer
  `wait`/`board`/`media`/`move`/`click`/`clicknow`/`key` script (coordinates in
  the 640x480 game space; `key` names such as `f1`, `up`, `right`, `enter` and
  `esc`) through SDL input injection. `board` dumps engine-specific board state
  and `media 0`/`media 1` turns runtime AVI skipping off/on. With
  `LEGOCHESS_GL_AUTO_PROFILE=1` the script starts after the auto profile flow
  enters the room; otherwise it starts after
  `LEGOCHESS_GL_CLICK_SCRIPT_START_MS` (default 6000 ms).
- `LEGOCHESS_UI_OPEN_OVERLAY=1` opens the F1 overlay at startup.
- `LEGOCHESS_UI_TEST_HIDDEN=1` hides the launcher window.
- `LEGOCHESS_LAUNCHER_DUMP=<file.bmp>` renders the launcher UI to a BMP and exits
  without spawning (used by CTest).
- `LEGOCHESS_LAUNCHER_AUTOPLAY=1` skips the UI wait and attempts to launch for
  smoke tests.

The board/UI global fields in the generic `--clicklog` stream are the 2.06B
addresses; use `LEGOCHESS_CLICK_ASSIST_TRACE` for engine-specific board state on
base hosts.

## Tests

After building a Windows host, run its CTest checks with `build.ps1 ... -Test`, or
directly:

```powershell
ctest --test-dir build/host-x64 --output-on-failure
```

The data-independent repository self-test and Python unit tests are described in
the [README](../README.md#self-test). CI runs those checks; it does not build the
host because that requires the user's lifted game code.
