# LEGO Chess — static recompilation

A clean-room host and static-recompilation build pipeline for the 1998 Windows
game LEGO Chess. The goal is a native Windows x64 port with an OpenGL/Vulkan
renderer (no DirectDraw/Direct3D/Glide wrapper), and a Linux build as the second
target.

The repository contains no game data. Users must supply their own ISO, plus the
official 2.06B update for the default 2.06B host, or only the base 1.0 disc data
for one of the English, German or Italian 1.0 base hosts. Extracted data and
generated code live in ignored `game/` and `work/` directories.

## Status

- **Setup implemented:** a supported ISO now produces a complete runtime game
  directory. Setup installs every loose asset inside `main.z`, the four core data
  archives, the `intro/` movies, the localized UI text table from the disc's
  `_SETUP.LIB`, and the 2.06B update overlay. English, German and Italian 1.0
  discs are identified by their core-data hashes.
- **Windows x64 host boots and renders natively:** the generated 2.06B executable
  runs in the x64 win32hle host with a native OpenGL renderer registered through
  the game's KLib plugin interface. No retail DirectX, Glide or software
  renderer plugin is installed or loaded. The renderer implements the KLib
  polygon and triangle primitives, which restores the full main-menu room, its
  3D objects, the Story game map and the Story game board. The tested 2.06B boot
  passes the CD check, loads the UI string table and runs in English; setup and
  host language selection support German and Italian data sets.
- **All three 1.0 base hosts boot and render natively:** the un-updated English,
  German and Italian `Lego Chess.exe` files each have their own lift and host
  build. They pass the CD check and render the localized profile screen, profile
  creation and the 3D main-menu room with the native OpenGL driver. The German
  and Italian 1.0 engines pass two stale pointers to `HeapFree` at the
  profile-to-room transition; the HLE now validates heap headers and ignores
  them, and the rooms render correctly.
- **Linux x64 host builds and renders natively:** the same host source builds as
  an x86-64 ELF. On Alpine 3.20 (musl) with SDL2 2.28.5, SDL2_ttf 2.20.2,
  FFmpeg 6.1.1 and Mesa 24.0.9 llvmpipe under Xvfb, the host's nine CTest checks
  pass (including the new preflight and launcher-UI checks), the headless host
  boots the user-supplied 2.06B executable and data, and the native OpenGL driver
  captures 1280x960 profile frames. English, German and Italian localized profile
  screens render correctly, the German and Italian 1.0 base hosts reach their
  localized 3D rooms, and the startup AVI intro frames also render under Xvfb.
- **Sound effects decode natively:** the startup ACM conversions decode the
  game's 4-bit MS ADPCM WAVs to real 16-bit PCM. Full and partial blocks,
  mono/stereo audio and the WAVEFORMATEX coefficient table are handled; the PCM
  output matches Windows ACM byte-for-byte across all 164 game ADPCM files.
- **MIDI music plays through a host synth:** the game's WINMM MIDI-stream API is
  served by a dependency-free software synth mixed into the host audio stream.
  It consumes the game's MIDIEVENT buffers, follows tempo and time division,
  renders notes/controllers/program changes, and returns the position/done
  callbacks that keep the game's double buffer refilled. The update host and all
  three 1.0 base hosts streamed music continuously on Windows; the Linux update
  host also streamed it under Xvfb. A native WinMM device is available as an
  opt-in backend through `native_midi=1` or `--native-midi`; software is the
  default.
- **AVI movies play through FFmpeg:** the game's AVIFile/AVIStream playback path
  is implemented on FFmpeg. It decodes the Indeo 5 and MS Video 1 clips used by
  the intro, story and advisor AVIs and honors the packed DIB formats the engine
  requests: 16-bit RGB555 for full-screen movies and 24-bit BGR for the advisor
  portraits. RGB555 frames use the original shift-only 5→8-bit expansion so the
  engine's `0x00808090` chromakey still matches. The update host played the
  complete startup `lmi.avi` → `krisalis.avi` → `intro.avi` sequence; the
  English and German base hosts and the Linux 2.06B host rendered startup movie
  frames with the 16-bit path. Live Quick Play advisor overlays now composite
  correctly on Windows for the English, German and Italian 1.0 base hosts and
  the 2.06B update, with the gray video backgrounds keyed out. A Story level
  intro (Western `L1intro.AVI`, 320x200) was also validated on the 2.06B update
  and English 1.0 base on Windows, and on the English base under Linux/Xvfb;
  after the letterboxed cutscene the Story board loaded.
  A captured host-audio mix confirmed the movie soundtrack is played. FFmpeg is
  an optional build dependency; without it the host still builds and skips AVI
  movies.
- **Click assist covers all engines:** the optional piece-body selection assist
  is injected into the 2.06B and all three 1.0 base lifts. It redirects an
  empty-tile torso click to the frontmost friendly piece in the same file within
  two ranks; destination clicks remain unchanged. Scripted Quick Play board
  clicks validated the redirect and piece selection on Windows for 2.06B and all
  three base engines, and on the English base host under Linux/Xvfb. The host
  default stays off; the sample launcher config enables it.
- **Launcher, F1 overlay and quality controls:** the platform launch scripts open
  a GUI settings launcher when run with no arguments; extra CLI arguments keep
  the previous direct launch. The launcher and the in-game F1 overlay expose
  window resolution and an independent internal render resolution
  (`render_width`/`render_height`, `0x0` = match window) as dropdowns, master,
  music, FMV and sounds volumes as draggable sliders, plus fullscreen, mute,
  click assist and native MIDI. Music covers the MIDI soundtrack and the
  Win/Lose cues, FMV covers AVI movie audio, and Sounds covers menu, voice,
  ambience and board effects. Window/fullscreen, all volume controls and click
  assist apply live; render-target changes take effect on the next frame and
  native MIDI takes effect on the next start. Settings persist to
  `legochess.ini`. The internal render target draws the game offscreen and
  scales it to any window, falling back to match-window if framebuffer objects
  are unavailable. A `--check` mode validates config, game paths and build
  options. Verified on Windows and Linux/Xvfb, including mouse and keyboard
  drive of the overlay (dropdown, sliders and mixer buses), F1 key injection,
  render-target switching and launcher host spawning.
- **Optional follow-up validation and polish:** Story win/lose and outro cutscene
  checks, deeper save/load and destination-click testing, a GUI host/edition
  picker, and a console-less release build are still worthwhile but are not
  required to run the port. Port-side improvements are exposed through
  launcher/config toggles; the optional click assist and native MIDI backend are
  examples.
- The default code target for all three languages is the official 2.06B
  executable; each supported 1.0 language also has its own lifted executable and
  host build. 2.06B is international and installs the same executable for every
  language; the 1.0 language differences live in the executable, game data
  archives and localized UI text table.

See [docs/X64_HOST.md](docs/X64_HOST.md) for the current bring-up findings.

## Supported releases

| Language | Official title | Build |
|---|---|---|
| English | LEGO Chess | UK/International 1.0 |
| German | LEGO Schach | 1.0 |
| Italian | LEGO Scacchi | 1.0 |

See [docs/LOCALIZED_TITLES.md](docs/LOCALIZED_TITLES.md) for the names used in
other languages and the sources used to verify them.

## Requirements

- Python 3.10 or newer
- `pip install -r requirements.txt` (pycdlib) for setup
- `pip install -r requirements-lift.txt` (capstone) for lifting generated code
- A supported LEGO Chess ISO. BIN/CUE images must be converted to ISO first.
- The official 2.06B update installer (`Upgrade206b_int.exe`), or the ZIP that
  contains it. This is the common code baseline for the multilingual port.
- Git, MinGW-w64 GCC, CMake 3.24+, Ninja, and SDL2/SDL2_ttf MinGW development
  packages for the x64 host.
- FFmpeg 6.1+ development libraries for AVI movie playback. This is optional:
  without it the host builds and skips AVI movies. A shared FFmpeg build is
  easiest on Windows because the runtime DLLs are copied beside the host.

## Setup (extraction stage)

Use one data/work pair per language so the language sets do not overwrite each
other:

```powershell
pip install -r requirements.txt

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
  of `<game-dir>`. The host supplies the native OpenGL driver, so none of those
  retail renderer plugins are needed. Their extracted copies remain under
  `<work-dir>/original/` for reference;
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
lifts and hosts; see [Base 1.0 host](#base-10-host) below.

## Host runtime build

The Windows host uses the pcrecomp runtime, pinned as a submodule at
`third_party/pcrecomp` (`5c61db4c98cded9c79acb5ff98dea9b907527f4b`). The host
needs a small runtime patch for the host-supplied virtual OpenGL module, MinGW
data linkage and safe validation of guest heap pointers:

```powershell
git submodule update --init --recursive
git -C third_party/pcrecomp apply ../../patches/pcrecomp-win64-host.patch
```

The runtime build needs MinGW-w64, CMake, Ninja, the SDL2/SDL2_ttf MinGW
development packages and, for AVI movie playback, FFmpeg 6.1+ development
libraries. Tested with MinGW-w64 GCC 16.1.0, SDL2 2.32.10, SDL2_ttf 2.24.0 and
a shared FFmpeg 8.1 build. With the SDL2 prefixes and FFmpeg prefix extracted on
disk:

```powershell
cmake -S . -B build/host-x64 -G Ninja `
  -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_C_COMPILER=gcc `
  "-DCMAKE_PREFIX_PATH=C:\deps\SDL2-2.32.10\x86_64-w64-mingw32;C:\deps\SDL2_ttf-2.24.0\x86_64-w64-mingw32" `
  "-DLEGOCHESS_FFMPEG_ROOT=C:\deps\ffmpeg-n8.1-latest-win64-gpl-shared-8.1"
cmake --build build/host-x64
ctest --test-dir build/host-x64 --output-on-failure
```

`LEGOCHESS_FFMPEG_ROOT` points at an FFmpeg prefix containing `include/`, `lib/`
and `bin/`; CMake copies the `avcodec`, `avformat`, `avutil`, `swscale` and
`swresample` DLLs (and the FFmpeg license file) beside the host. If the variable
is omitted and no FFmpeg development files are on the default search path, the
host still builds and skips AVI movies. Pass `-DLEGOCHESS_WITH_FFMPEG=OFF` to
force a movie-less build even when FFmpeg is installed.

That produces the reusable `pcrecomp_hle` runtime plus nine CTest checks: four
upstream smoke tests (`win32hle_selftest`, `ddraw_selftest`, `dinput_selftest`,
`dsound_selftest`), the host's `msadpcm_selftest` decoder test,
`host_config_selftest` (config parsing/saving), `midi_selftest` (software synth),
`host_check_selftest` (the built host's `--check` mode) and
`launcher_ui_selftest` (launcher rendering under SDL's dummy video driver).
`dsound_selftest` additionally covers the SFX/FMV/MUSIC mixer buses, AVI movie
audio handoff, the 44.1 kHz stereo music classification and host audio streams.
These checks pass for the Windows x64 update, all three 1.0 base and the
no-FFmpeg builds, and for the linked Linux x64 update and base builds.

Lift the user-supplied 2.06B executable with pcrecomp's tools. The driver
performs pcrecomp's normal discovery plus missing entry-point recovery. It also
scans for function pointers materialized by `lea`, which the stock recovery pass
does not inspect. The retail renderer plugins are analyzed separately but are
not linked into the native host:

```powershell
pip install -r requirements-lift.txt

python tools/lift_game.py --exe "work/en/original/2.06b/Lego Chess.exe" `
  --out work/en/recomp
```

The tool writes a `recomp_manifest.json` next to the generated C listing the
source hash, function count and automatically recovered entry points. It also
post-processes the generated C to call the host's optional click assist at the
board-selection site of the 2.06B and 1.0 base engines; the assist is a
config/CLI toggle (the host's built-in default is off; see the launcher section).
Link the generated engine module into the host by pointing CMake at its output
directory:

```powershell
cmake -S . -B build/host-x64 -G Ninja `
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=gcc `
  "-DCMAKE_PREFIX_PATH=C:\deps\SDL2-2.32.10\x86_64-w64-mingw32;C:\deps\SDL2_ttf-2.24.0\x86_64-w64-mingw32" `
  "-DLEGOCHESS_FFMPEG_ROOT=C:\deps\ffmpeg-n8.1-latest-win64-gpl-shared-8.1" `
  "-DLEGOCHESS_RECOMP_DIR=C:/path/to/work/en/recomp"
cmake --build build/host-x64 --target legochess_recomp
```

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

### Base 1.0 host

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
functions. Build one host per language using the main host build configuration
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

### Linux host build

The same CMake target builds on x86-64 Linux when the generated module is
present. It needs a C compiler, CMake, Ninja (or Make), Python 3, SDL2,
SDL2_ttf, OpenGL and (for AVI movie playback) FFmpeg 6.1+ development headers.
Debian/Ubuntu:

```sh
sudo apt-get install build-essential cmake ninja-build python3 \
  libsdl2-dev libsdl2-ttf-dev libgl1-mesa-dev \
  libavformat-dev libavcodec-dev libavutil-dev libswscale-dev libswresample-dev
```

Alpine:

```sh
apk add build-base cmake ninja python3 pkgconf sdl2-dev sdl2_ttf-dev mesa-dev ffmpeg-dev
```

Without the FFmpeg development packages the host still builds and skips AVI
movies.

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

### Launcher, F1 overlay and configuration toggles

The repository root contains platform launchers and a shared INI file:

- Windows: run `legochess.cmd` (uses `build/host-x64/legochess_recomp.exe`).
- Linux: run `./legochess.sh` (uses `build/linux-x64/legochess_recomp`).
- Run with no arguments and the script opens the GUI settings launcher. Set
  `LEGOCHESS_NO_LAUNCHER=1`, or pass CLI options, to skip the GUI and launch
  directly as before. The GUI launcher starts the same host binary the script
  selected.
- Both pass `legochess.ini` to the host as `--config`; set `LEGOCHESS_CONFIG` to
  use another file. Command-line options override the file in direct mode.
- The current host/edition is selected with `host_windows` / `host_linux` and the
  `exe` / `data` keys; the launcher configures that selected host. A GUI
  host/edition picker is not implemented yet.

Supported `legochess.ini` keys are `exe`, `data`, `language` (`auto`, `en`, `de`,
`it`), `opengl`, `headless`, `click_assist`, `native_midi`, `window_width`,
`window_height`, `render_width`, `render_height`, `fullscreen`, `master_volume`,
`music_volume`, `fmv_volume`, `sfx_volume`, `mute` and `click_log`. Relative
paths are resolved against the config file. The sample uses `game/en`, the native
renderer, automatic language selection, `click_assist=1` and `native_midi=0`; set
`click_assist=0` for the original square-only hit test, or `native_midi=1` to try
a native WinMM MIDI device. The host's own default is off for both optional
improvements; the software MIDI synth is the default backend. The launcher uses
dropdowns for both resolutions, draggable sliders for the four volumes, and
clickable toggle rows; Play/Quit are buttons. Keyboard control is still
available: Up/Down selects, Left/Right adjusts, Enter opens a dropdown or
toggles a row, and Esc quits.

The two resolution settings are independent:

- `window_width` / `window_height` set the windowed window size.
- `render_width` / `render_height` set the internal render size. `0x0` renders at
  the window size (the original direct path); a fixed size such as `640x480`,
  `1280x960` or `1920x1440` draws the game into an offscreen color/depth target
  and scales it into the window. If framebuffer objects are unavailable, the host
  logs the fallback and renders at the window size.

`fullscreen=1` (or `--fullscreen`) starts fullscreen; fullscreen uses the desktop
for the window while the render target keeps its selected internal size.
`master_volume`, `music_volume`, `fmv_volume` and `sfx_volume` are 0..100, with
`mute` as the master mute. Music also scales the native WinMM MIDI volume;
software MIDI and movie audio use their own mixer buses. The sound-effect bus is
the default for unspecialised DirectSound buffers and waveOut streams.
`--width`, `--height`, `--render-width`, `--render-height`,
`--fullscreen`/`--windowed`, `--volume`, `--music-volume`, `--fmv-volume`,
`--sfx-volume`, `--mute`/`--unmute` provide direct CLI overrides.

In game, press F1 to open the settings overlay (F1 or Esc closes it). The overlay
is mouse-enabled: click a dropdown field, then an option; click a toggle row; or
drag a slider. The boxed fields are dropdowns and the gold bars are volume
sliders. With the keyboard, Up/Down selects a row, Left/Right adjusts or cycles
it, and Enter/Space opens a dropdown or toggles a row. While a dropdown is open,
Up/Down chooses and Enter selects; Esc cancels just the dropdown. Window
resolution, fullscreen, all volumes, mute and click assist apply live.
Render-resolution changes activate an offscreen target on the next frame. Native
MIDI is saved for the next start because switching an active WinMM device is not
safe. The overlay blocks game input while open and autosaves changes to the
configured legochess.ini (or runs runtime-only when launched without a config).

For a preflight check of the configuration, paths and build options, run:

```powershell
build/host-x64/legochess_recomp.exe --check --config legochess.ini
```

`--check` reports the executable/data paths, window and render settings, all four
volume levels, click-assist/native-MIDI toggles, language, OpenGL and FFmpeg
build state, and returns nonzero if the executable or data directory is missing.

Developer-only test switches, not launcher configuration:
`LEGOCHESS_GL_TEST_HIDDEN=1` hides the OpenGL window for automated runs;
`LEGOCHESS_MEDIA_SKIP=1` makes AVI opens fail so the startup movies are skipped;
`LEGOCHESS_GL_AUTO_MOVIE_WAIT_MS` adjusts how long the auto-profile harness waits
for the startup AVI sequence before injecting input;
`LEGOCHESS_CLICK_ASSIST_TRACE=1` logs each click-assist decision and the
engine-specific board state; `LEGOCHESS_AUDIO_TRACE=1` logs DirectSound buffer
categories, stream bus assignments and the AVI-to-FMV audio handoff; and
`LEGOCHESS_GL_CLICK_SCRIPT=<file>` runs a
developer wait/board/media/move/click/clicknow/key script (coordinates in the
640x480 game space, `key` names such as `f1`, `up`, `right`, `enter` and `esc`)
through SDL input injection; `board` dumps engine-specific board state and
`media 0`/`media 1` turns runtime AVI skipping off/on. With
`LEGOCHESS_GL_AUTO_PROFILE=1` the script starts after the auto profile flow enters
the room; otherwise it starts after `LEGOCHESS_GL_CLICK_SCRIPT_START_MS` (default
6000 ms). `LEGOCHESS_UI_OPEN_OVERLAY=1` opens the F1 overlay at startup,
`LEGOCHESS_UI_TEST_HIDDEN=1` hides the launcher window,
`LEGOCHESS_LAUNCHER_DUMP=<file.bmp>` renders the launcher UI to a BMP and exits
without spawning (used by CTest), and `LEGOCHESS_LAUNCHER_AUTOPLAY=1` skips the UI
wait and attempts to launch for smoke tests. The board/UI global fields in the
generic `--clicklog` stream are the 2.06B addresses; use
`LEGOCHESS_CLICK_ASSIST_TRACE` for engine-specific board state on base hosts.

### Current limitations

- The native renderer handles the KLib polygon slots and the single-triangle
  primitive (slot 0x74). The strip/fan slots 0x78/0x7C are not implemented; they
  were not exercised by the tested menus. Chromakey edge cases and some
  alpha/depth ordering still need validation against more scenes.
- MS ADPCM decoding is implemented for the game's mono and stereo WAVs and
  matches Windows ACM's PCM output. MIDI music is implemented through the
  portable software synth (native WinMM optional), and AVI movie playback is
  implemented on FFmpeg. The startup intro sequence, a Story level intro
  (`L1intro.AVI`), live Quick Play advisor overlays (including their 24-bit
  chromakey path) and movie audio were validated; Story win/lose and outro
  cutscenes still need end-to-end validation.
- Profile creation, camera panning, Story game selection and the Story game
  board have been exercised with synthetic input, and a Quick Play match has
  been entered and played with injected clicks. Piece movement, save/load and
  full keyboard/mouse behavior still need validation. The click issue is not
  input delivery: every click reaches `GetAsyncKeyState`. The game maps the
  cursor to a board square and selects the piece on that square; tall piece
  models cover the square behind them, so clicking a torso can do nothing while
  clicking the base selects the piece. In-match testing confirmed this (a base
  click selected piece `0x1D`; a torso click on the neighboring tall piece left
  it unselected; that piece's base click selected `0x1C`). An optional
  piece-body selection assist is available on the 2.06B and all three 1.0 base
  hosts: `--click-assist` (or `LEGOCHESS_CLICK_ASSIST=1`) redirects an
  empty-tile torso click to the frontmost friendly piece in the same file within
  two ranks. The host default is off; the sample `legochess.ini` enables it.
  Pawn selection and destination clicks are unchanged, so the assist only helps
  select the source piece; target squares behind tall pieces still use the
  original hit test.
- The 2.06B host uses the official 2.06B international executable. The English,
  German and Italian 1.0 base executables can also be lifted and run in separate
  hosts (see [Base 1.0 host](#base-10-host)). The base lifts also carry the
  optional board-selection click assist. The German and Italian base engines pass
  two stale `HeapFree` pointers at the profile-to-room transition; the host now
  safely ignores invalid heap pointers and logs them.
- Click diagnostics: pass `--clicklog <file>`, set `click_log` in
  `legochess.ini`, or set `LEGOCHESS_CLICKLOG` to write raw mouse-button events,
  the button state seen by the game's `GetKeyState`/`GetAsyncKeyState` calls, raw
  and transformed cursor positions, and a few board/UI globals. While logging is
  enabled, F9 marks a click that did not select and F10 marks one that did; those
  keys are consumed by the logger. The optional click assist is the only
  host-side target adjustment and is off unless enabled; otherwise the log
  separates input delivery from the game's own hit-testing and turn state.
- Language selection is automatic from `<game-dir>/extracted.json` (or an
  explicit `--language`/`--langid`); the launcher wrappers read `legochess.ini`
  and use the same config file. A console-less release build still needs work.
- The Linux host builds and has been verified headlessly and under Xvfb/Mesa;
  MIDI music, the startup AVI movie sequence, the launcher UI, the F1 overlay
  with key injection and the live FBO render-target switch were exercised there.
  Full Linux gameplay/audio parity and a packaged distribution still need work.

## Repository layout

```text
CMakeLists.txt              x64 host runtime build (MinGW + SDL2)
extract_game.py             extraction CLI entry point
requirements.txt            setup Python dependencies (pycdlib)
requirements-lift.txt       lift-time Python dependency (capstone)
docs/
  LOCALIZED_TITLES.md       localized product names and sources
  X64_HOST.md               Windows x64 host bring-up findings
legochess_setup/
  builds.py                 known build hashes and localized profile data
  dcl.py                    PKWARE DCL decompressor (zlib blast port via pcrecomp)
  mainz.py                  main.z container reader
  update.py                 embedded ZIP payload reader for the update
  iso.py                    Joliet ISO 9660 access
  cli.py                    extraction/validation orchestration
patches/
  pcrecomp-win64-host.patch pcrecomp runtime changes needed by the host
src/
  host_main.c               x64 host driver
  host_config.c             launcher INI parser/saver
  host_ui.c                 settings launcher and in-game F1 overlay
  renderer_gl.c             native OpenGL renderer and offscreen render targets
  hle_extra.c               game-specific Win32 shims
tools/
  lift_game.py              pcrecomp lifting driver with entry-point recovery
  merge_dispatch.py         merge per-module dispatch tables
tests/                      synthetic-data unit tests; no game files required
third_party/pcrecomp/       pcrecomp submodule, pinned
```

Runtime output:

```text
game/<lang>/                complete installed game data (ignored)
game/<lang>/extracted.json   setup metadata for language auto-selection (ignored)
work/<lang>/original/base/   localized base 1.0 exe and renderer DLLs (ignored)
work/<lang>/original/2.06b/  2.06B exe and renderer DLLs (ignored)
work/<lang>/recomp/          generated main-executable C (ignored)
work/<lang>/recomp_software/ generated software-plugin C (ignored reference, not linked)
work/<lang>/extracted.json   extraction manifest (ignored)
```

## Design notes

- The 2.06B executable lifts with
  [pcrecomp](https://github.com/sp00nznet/pcrecomp). The lift driver adds the
  missing alternate entry points, including ones stored through `lea`, so the
  generated dispatch table covers function-pointer targets inside existing
  bodies. The retail renderer plugins remain analysis references and are not
  linked into the host.
- The native renderer is registered through the game's dynamically loaded KLIB
  plugin interface by the host's virtual `KLIB_OpenGL_PlugIn.dll`. It implements
  the KLib driver slots directly and draws with OpenGL, with no DirectDraw,
  Direct3D or Glide translation layer. Note that the engine's triangle primitive
  (slot 0x74) has a different argument structure from the polygon variants.
- The x64 target uses a based guest-memory model, preserving the original
  32-bit guest addresses inside a 4 GB arena.
- The game's UI text table comes from `_SETUP.LIB`, which is itself an
  InstallShield-compressed archive. This is also where localized setup strings
  come from, so the extraction path is language-specific automatically.
- The setup deliberately excludes the DirectX, Glide and Software renderer
  libraries from the runtime directory, even though they are present on the
  retail discs; the host supplies the OpenGL driver.

## License

The project's own source license is not yet chosen. Third-party notices are in
`THIRD_PARTY_NOTICES.md` and `LICENSES/`.
