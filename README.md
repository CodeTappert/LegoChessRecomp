# LEGO Chess — static recompilation

A clean-room host and static-recompilation build pipeline for the 1998 Windows
game LEGO Chess. The target is a native Windows x64 port using a native OpenGL
renderer (no DirectDraw/Direct3D/Glide wrapper), with Linux x86-64 as the second
target.

This project was written with the help of AI coding assistants. All changes are
reviewed and tested by the maintainer.

**The repository contains no game data.** No disc image, extracted executable,
game archive, movie, soundtrack, texture, or generated game code is included.
Build everything locally from your own legally obtained ISO (and the official
update for the default 2.06B host).

## Credits

- [pcrecomp](https://github.com/sp00nznet/pcrecomp) by sp00nznet and contributors
  (MIT) provides the static-recompilation runtime, Win32 HLE and lifting tools.
  The host-specific changes are in
  [patches/pcrecomp-win64-host.patch](patches/pcrecomp-win64-host.patch).
- The PKWARE DCL “explode” helper is a Python port of zlib's `contrib/blast` by
  Mark Adler; see [LICENSES/blast-zlib.txt](LICENSES/blast-zlib.txt).
- The `main.z` and `.res` container format notes come from Luigi Auriemma's
  QuickBMS scripts. No QuickBMS code is included; the readers here are
  independent Python implementations.
- SDL2 and SDL2_ttf are external build/runtime dependencies. FFmpeg is an
  optional dependency used for AVI movie playback. None of these dependencies
  is included here.
- LEGO Chess was developed by Krisalis Software and published by LEGO Media.
  LEGO Chess and its assets are the property of their respective rights holders.
  This project is not affiliated with or endorsed by The LEGO Group.

## Supported releases

The setup pipeline verifies the known 1.0 base data and extracts one of the
English, German or Italian releases. The default host uses the official 2.06B
international update on top of a base disc. Separate hosts are available for
unupdated 1.0 base data.

| Release | Input | Executable SHA-256 | Windows host |
|---|---|---|---|
| English 1.0 base (`LEGO Chess`) | base `Lego Chess.exe` | `ecc024efad7bf7e8c6241fa7418945361b5c8e1a69b81a2c16f630a4d5407e32` | `build/host-x64-base` |
| German 1.0 base (`LEGO Schach`) | base `Lego Chess.exe` | `6201cf6ffba68545b6f4e1ba87777d56b1b70d3610df6224fe0dfd26503d1d81` | `build/host-x64-de-base` |
| Italian 1.0 base (`LEGO Scacchi`) | base `Lego Chess.exe` | `9db6f280d024fc944e13d106eeb2cc7b894ebfb266eb6a9e8a31fdd86e1585dd` | `build/host-x64-it-base` |
| Official 2.06B update | updated `Lego Chess.exe` | `b7b3225258f56fd2f1488e2e9452c94c48d838601a8ccf4e37c94c5baeebaf14` | `build/host-x64` |

The hashes identify the executable each host is built from. The setup tool also
verifies the four core game-data files and the update payload; exact hashes and
accepted titles are in [legochess_setup/builds.py](legochess_setup/builds.py).
Localized product names and sources are in
[docs/LOCALIZED_TITLES.md](docs/LOCALIZED_TITLES.md). Linux builds use the
corresponding `build/linux-x64*` directories; see
[docs/BUILD.md](docs/BUILD.md).

## Port features

- `build.ps1` (Windows) and `build.sh` (Linux) run the pcrecomp patch,
  extraction, lifting and host build in one command. `build.ps1` also stages the
  Windows runtime DLLs beside the host.
- Setup extracts known ISO builds, verifies hashes, installs the localized UI
  string table and applies the official 2.06B update.
- The native OpenGL renderer implements the KLib renderer slots without a
  DirectDraw, Direct3D or Glide wrapper. Window size and internal render size are
  independent; a fixed render size uses an offscreen FBO target.
- AVI movies and advisor portraits are decoded with FFmpeg, including the movie
  audio. FFmpeg is optional; without it movies are skipped.
- Music plays through a portable software MIDI synth by default, with an optional
  native WinMM backend. Music, FMV and Sounds have independent volume buses.
- The settings launcher and in-game F1 overlay provide resolution dropdowns,
  draggable volume sliders and toggle switches. Settings persist to
  `legochess.ini`.
- Port improvements are exposed as config/CLI switches: click assist is optional,
  native WinMM MIDI is opt-in, and display/audio settings are user-controlled.
  The software MIDI path and the original square-only hit test remain available.
- Windows x64 and Linux x86-64 hosts are built from the same source. The 2.06B
  update host and the three 1.0 base hosts are supported.
- Validation notes, known limitations and the full test matrix are in
  [docs/X64_HOST.md](docs/X64_HOST.md).

## Requirements

- Windows 10/11 x64 for the primary target, or an x86-64 Linux system.
- PowerShell 7 (`pwsh`) for the Windows build script, or POSIX `sh` for the
  Linux script (Bash is not required).
- Python 3.10 or newer.
- `pip install -r requirements.txt` for extraction (`pycdlib`).
- `pip install -r requirements-lift.txt` for lifting (`capstone` 5.0.7+).
- A legally obtained supported LEGO Chess ISO. BIN/CUE images must be converted
  to ISO first.
- The official 2.06B update (`Upgrade206b_int.exe`, or the ZIP containing it)
  for the default host. Base-only hosts can be built without it.
- Git, MinGW-w64 GCC, CMake 3.24+, Ninja and SDL2/SDL2_ttf MinGW development
  packages for the Windows host.
- FFmpeg 6.1+ development libraries for AVI movie playback. This is optional: the
  host still builds and skips AVI movies without them. A shared FFmpeg build is
  easiest on Windows because its runtime DLLs are copied beside the host.
- Linux packages are listed in [docs/BUILD.md](docs/BUILD.md).

No compiler toolchain, SDL or FFmpeg package is downloaded by this repository.

## Build

Clone the repository and enter it. A Git checkout is required because both
builders initialize and patch the `third_party/pcrecomp` submodule; the scripts
do that initialization automatically if you did not use `--recursive`:

```sh
git clone --recursive https://github.com/CodeTappert/LegoChessRecomp.git
cd LegoChessRecomp
```

A GitHub source ZIP is not sufficient because it does not contain `pcrecomp`.

### Windows

The build is one command. `build.ps1` applies the pcrecomp runtime patch,
extracts your own ISO and update, lifts the game executable, runs CMake/Ninja and
stages the runtime DLLs. It downloads no toolchain or game data. Python packages
and the C/SDL/FFmpeg dependencies still need to be installed first:

```powershell
pip install -r requirements.txt -r requirements-lift.txt
```

Then build the update host:

```powershell
pwsh ./build.ps1 -Language en `
  -Iso "D:\isos\LEGO Chess.iso" `
  -Patch "D:\isos\Upgrade206b_int.exe"
```

Use the matching `-Language` and ISO for German (`de`) or Italian (`it`). For an
unupdated 1.0 base host, add `-Base` and omit `-Patch`:

```powershell
pwsh ./build.ps1 -Language de `
  -Iso "D:\isos\LEGO Schach (Germany).iso" -Base
```

The script auto-detects CMake and Ninja from PATH or Visual Studio Build Tools,
MinGW GCC from PATH, and SDL2/SDL2_ttf/FFmpeg under `C:\deps` or the repository's
parent `tools` directory. Use `-DepsRoot <dir>` if your packages live elsewhere,
or override individual paths with `-Sdl2Prefix`, `-Sdl2TtfPrefix` and
`-FFmpegRoot`. `-NoFFmpeg` builds without movie playback; `-Test` runs the host
CTest checks after the build. `-Clean`, `-SkipExtract` and `-SkipLift` are
available for incremental work.

The update host is written to `build/host-x64`; base hosts use
`build/host-x64-base`, `build/host-x64-de-base` or `build/host-x64-it-base`. The
script stages SDL2, SDL2_ttf, FFmpeg and the MinGW runtime DLLs beside the host
and prints the `legochess.ini` keys and direct run command. `game/`, `work/` and
`build/` are ignored by Git; do not commit them.

### Linux

On x86-64 Linux, install the packages listed in [docs/BUILD.md](docs/BUILD.md)
and the same Python requirements shown above, then run `build.sh` (POSIX `sh`;
Bash is not required):

```sh
./build.sh --language en \
  --iso "/path/LEGO Chess.iso" \
  --patch "/path/Upgrade206b_int.exe"
```

Use `--base` and omit `--patch` for an unupdated 1.0 base host. The script applies
the pcrecomp patch, extracts, lifts, builds and prints the `legochess.ini` keys.
It uses Ninja when available and otherwise CMake's default generator. FFmpeg
development files are required for movies unless `--no-ffmpeg` is passed;
`--deps-root` or the explicit prefix options can point at non-system
dependencies. `--test` runs CTest, and `--clean`, `--skip-extract` and
`--skip-lift` are available for incremental work.

Linux update output is `build/linux-x64`; base hosts use the matching
`build/linux-x64-base`, `build/linux-x64-de-base` or
`build/linux-x64-it-base` directories. The full manual build matrix and all
builder options are in [docs/BUILD.md](docs/BUILD.md).

## Launcher and settings

The platform scripts use the repository-root `legochess.ini`:

- Windows: `legochess.cmd` (default host `build/host-x64/legochess_recomp.exe`).
- Linux: `./legochess.sh` (default host `build/linux-x64/legochess_recomp`).
- With no arguments, the script opens the GUI settings launcher. Set
  `LEGOCHESS_NO_LAUNCHER=1` or pass CLI options to launch directly. The launcher
  starts the host binary selected by the script.
- Pass `--config` to choose another file. The scripts pass `legochess.ini` by
  default; `LEGOCHESS_CONFIG` overrides it. Command-line options override the
  file in direct mode.
- `host_windows` / `host_linux` select the host binary; `exe` and `data` select
  the game executable and data directory. The launcher configures that selected
  host. A GUI host/edition picker is not implemented yet.

Supported `legochess.ini` keys include `exe`, `data`, `language` (`auto`, `en`,
`de`, `it`), `opengl`, `headless`, `click_assist`, `native_midi`,
`window_width`, `window_height`, `render_width`, `render_height`, `fullscreen`,
`master_volume`, `music_volume`, `fmv_volume`, `sfx_volume`, `mute` and
`click_log`. The sample uses `game/en`, the native renderer, automatic language
selection, `click_assist=1` and `native_midi=0`; set `click_assist=0` for the
original square-only hit test, or `native_midi=1` to try a native WinMM MIDI
device.

The launcher presents both resolutions as dropdowns, the four volumes as
draggable sliders and the remaining settings as clickable switch rows. Keyboard
control is also available: Up/Down selects, Left/Right adjusts, Enter opens a
dropdown or toggles a row, and Esc quits. The two resolutions are independent:
`window_width`/`window_height` set the window, while
`render_width`/`render_height` select an offscreen render size (`0x0` matches the
window). If framebuffer objects are unavailable, the host logs the fallback and
renders at the window size.

`master_volume`, `music_volume`, `fmv_volume` and `sfx_volume` are 0..100, with
`mute` as the master mute. Music covers the MIDI soundtrack and Win/Lose cues,
FMV covers AVI movie audio, and Sounds covers other game audio. The host also
accepts `--width`, `--height`, `--render-width`, `--render-height`,
`--fullscreen`/`--windowed`, `--volume`, `--music-volume`, `--fmv-volume`,
`--sfx-volume` and `--mute`/`--unmute`.

In game, F1 opens the settings overlay; F1 or Esc closes it. The overlay is
mouse-enabled: click a dropdown then an option, click a switch row, or drag a
slider. With the keyboard, Up/Down selects, Left/Right adjusts or cycles, and
Enter/Space opens a dropdown or toggles a row. While a dropdown is open, Up/Down
chooses and Enter selects; Esc cancels just the dropdown. Window resolution,
fullscreen, all volumes, mute and click assist apply live. Render-resolution
changes activate on the next frame. Native MIDI is saved for the next start
because switching an active WinMM device is not safe. The overlay blocks game
input while open and autosaves changes to the configured file.

For a preflight check of paths, configuration and build options:

```powershell
build/host-x64/legochess_recomp.exe --check --config legochess.ini
```

## Self-test

Run the repository hygiene check (no game data or binaries, required public
files, `.gitignore` protections and README disclosures):

```powershell
python tools/self_test.py
```

Run the data-independent Python unit tests:

```powershell
python -m unittest discover -s tests
```

The setup and lift tools need the packages listed under Requirements; the unit
tests themselves do not need a game image or those packages. CI runs the
repository self-test, these unit tests and build-script syntax checks; it does
not build the host because that requires the user's lifted game code. After
building a host, the CTest suite can be run with `build.ps1 ... -Test`
(Windows) or `build.sh ... --test` (Linux), or directly:

```powershell
ctest --test-dir build/host-x64 --output-on-failure
```

On Linux use `ctest --test-dir build/linux-x64 --output-on-failure`.

## Repository layout

```text
.github/workflows/ci.yml    script checks, self-test and Python unit tests
build.ps1                   one-command Windows extract/lift/build helper
build.sh                    one-command Linux extract/lift/build helper
CMakeLists.txt              x64 host runtime build
LICENSE                     MIT license for the project's own code
README.md                   this document
THIRD_PARTY_NOTICES.md      third-party credits and notices
extract_game.py             extraction CLI entry point
requirements.txt            setup Python dependencies (pycdlib)
requirements-lift.txt       lift-time Python dependency (capstone 5.0.7+)
docs/
  BUILD.md                  full build matrix, base hosts and Linux notes
  LOCALIZED_TITLES.md       localized product names and sources
  X64_HOST.md               Windows x64/Linux bring-up findings and limitations
legochess_setup/
  builds.py                 known build hashes and localized profile data
  dcl.py                    PKWARE DCL decompressor (zlib blast port via pcrecomp)
  mainz.py                  main.z container reader
  update.py                 embedded ZIP payload reader for the update
  iso.py                    Joliet ISO 9660 access
  cli.py                    extraction/validation orchestration
legochess.cmd               Windows launcher script
legochess.sh                Linux launcher script
legochess.ini               shared launcher configuration
patches/
  pcrecomp-win64-host.patch pcrecomp runtime changes needed by the host
src/
  host_main.c               x64 host driver
  host_config.c             launcher INI parser/saver
  host_ui.c                 settings launcher and in-game F1 overlay
  renderer_gl.c             native OpenGL renderer and offscreen render targets
  hle_extra.c               game-specific Win32 shims
tools/
  build_linux.sh            Linux host build helper
  lift_game.py              pcrecomp lifting driver with entry-point recovery
  merge_dispatch.py         merge per-module dispatch tables
  self_test.py              repository hygiene check
tests/                      synthetic-data unit tests; no game files required
third_party/pcrecomp/       pcrecomp submodule, pinned
```

Runtime output:

```text
game/<lang>/                 complete installed game data (ignored)
game/<lang>/extracted.json   setup metadata for language auto-selection (ignored)
work/<lang>/original/base/   localized base 1.0 exe and renderer DLLs (ignored)
work/<lang>/original/2.06b/  2.06B exe and renderer DLLs (ignored)
work/<lang>/recomp/          generated main-executable C (ignored)
work/<lang>/recomp_software/ generated software-plugin C (ignored reference, not linked)
work/<lang>/extracted.json   extraction manifest (ignored)
```

The build history, detailed validation results and remaining limitations are in
[docs/X64_HOST.md](docs/X64_HOST.md).

## License

The project's own source code is licensed under the MIT License; see
[LICENSE](LICENSE). Third-party components retain their own licenses and
notices, listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) and
[LICENSES/](LICENSES/). LEGO Chess and its assets remain the property of their
respective rights holders; this project is not affiliated with or endorsed by
The LEGO Group.
