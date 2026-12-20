# LEGO Chess — static recompilation

A clean-room host and static-recompilation build pipeline for the 1998 Windows
game LEGO Chess. The goal is a native Windows x64 port with an OpenGL/Vulkan
renderer (no DirectDraw/Direct3D/Glide wrapper), followed by a Linux build.

The repository contains no game data. Users must supply their own ISO and the
official 2.06B update. Extracted data and generated code live in ignored `game/`
and `work/` directories.

## Status

- **Setup implemented:** a supported ISO now produces a complete runtime game
  directory. Setup installs every loose asset inside `main.z`, the four core data
  archives, the `intro/` movies, the localized UI text table from the disc's
  `_SETUP.LIB`, and the 2.06B update overlay. English, German and Italian 1.0
  discs are identified by their core-data hashes.
- **Windows x64 host boots:** the generated 2.06B executable and lifted software
  renderer plugin run in the x64 win32hle host. The tested 2.06B boot passes the
  CD check, initializes the renderer and menu assets, loads the UI string table,
  and remains running headless without a message box for all three language data
  sets. No unresolved imports were observed. The host can select the language
  reported by `GetSystemDefaultLangID`.
- **Still intermediate:** the graphics path is the original software renderer
  plugin running over pcrecomp's HLE DirectDraw. It is a bring-up reference, not
  the final renderer. The port still needs a native OpenGL/Vulkan backend, real
  4-bit ADPCM decoding, MIDI music, AVI intro playback, visible screen/input
  validation, and a Linux host.
- The shared code target for all three languages is the official 2.06B
  executable. The localized 1.0 executables differ; 2.06B is international and
  installs the same executable and plugins for every language. Language
  differences live in the game data archives and the localized UI text table.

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
- when supplied, extracts the 2.06B executable/plugins into
  `<work-dir>/original/2.06b/`, and installs the 2.06B executable, the software
  renderer plugin, `puzzles2.cdf` and the registration/scrapbook BMPs into
  `<game-dir>`;
- deliberately leaves the DirectX and Glide plugin DLLs out of `<game-dir>`.
  Those wrappers are not part of the port. Their extracted copies remain under
  `<work-dir>/original/` for reference;
- handles the case difference between the 1.0 `*_PlugIn.dll` and 2.06B
  `*_Plugin.dll` names when overlaying the update;
- writes `<work-dir>/extracted.json` with source hashes, the selected text-table
  hash, asset counts and the selected baseline.

The command fails closed on an unsupported ISO or update unless
`--allow-unknown-build` is explicitly passed. The current host build targets the
2.06B executable; supply `--patch` for a runnable host data directory. The base
1.0 executable is retained for future localized-engine work.

## Host runtime build

The Windows host uses the pcrecomp runtime, pinned as a submodule at
`third_party/pcrecomp` (`5c61db4c98cded9c79acb5ff98dea9b907527f4b`). The host
needs a small runtime patch for lifted renderer DLLs and MinGW data linkage:

```powershell
git submodule update --init --recursive
git -C third_party/pcrecomp apply ../../patches/pcrecomp-win64-host.patch
```

The runtime build needs MinGW-w64, CMake, Ninja, and the SDL2/SDL2_ttf MinGW
development packages. Tested with MinGW-w64 GCC 16.1.0, SDL2 2.32.10 and
SDL2_ttf 2.24.0. With the SDL2 prefixes extracted on disk:

```powershell
cmake -S . -B build/host-x64 -G Ninja `
  -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_C_COMPILER=gcc `
  "-DCMAKE_PREFIX_PATH=C:\deps\SDL2-2.32.10\x86_64-w64-mingw32;C:\deps\SDL2_ttf-2.24.0\x86_64-w64-mingw32"
cmake --build build/host-x64
ctest --test-dir build/host-x64 --output-on-failure
```

That produces the reusable `pcrecomp_hle` runtime and four upstream smoke tests
(`win32hle_selftest`, `ddraw_selftest`, `dinput_selftest`, `dsound_selftest`).

Lift the user-supplied 2.06B executable and software renderer plugin with
pcrecomp's tools. The driver performs pcrecomp's normal discovery plus missing
entry-point recovery. It also scans for function pointers materialized by `lea`,
which the stock recovery pass does not inspect:

```powershell
pip install -r requirements-lift.txt

python tools/lift_game.py --exe "work/en/original/2.06b/Lego Chess.exe" `
  --out work/en/recomp
python tools/lift_game.py --exe "work/en/original/2.06b/KLIB_Software_Plugin.dll" `
  --out work/en/recomp_software
```

The tool writes a `recomp_manifest.json` next to the generated C listing the
source hash, function count and automatically recovered entry points. Link the
generated modules into the host by pointing CMake at both output directories:

```powershell
cmake -S . -B build/host-x64 -G Ninja `
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=gcc `
  "-DCMAKE_PREFIX_PATH=C:\deps\SDL2-2.32.10\x86_64-w64-mingw32;C:\deps\SDL2_ttf-2.24.0\x86_64-w64-mingw32" `
  "-DLEGOCHESS_RECOMP_DIR=C:/path/to/work/en/recomp" `
  "-DLEGOCHESS_EXTRA_RECOMP_DIRS=C:/path/to/work/en/recomp_software"
cmake --build build/host-x64 --target legochess_recomp
```

Run the current bring-up host from the game data directory:

```powershell
build/host-x64/legochess_recomp.exe `
  --exe "game/en/Lego Chess.exe" `
  --data game/en `
  --preload "game/en/KLIB_Software_Plugin.dll" `
  --headless

# German and Italian use the same executable/plugin with localized data.
build/host-x64/legochess_recomp.exe --exe "game/de/Lego Chess.exe" `
  --data game/de --preload "game/de/KLIB_Software_Plugin.dll" `
  --headless --language de
build/host-x64/legochess_recomp.exe --exe "game/it/Lego Chess.exe" `
  --data game/it --preload "game/it/KLIB_Software_Plugin.dll" `
  --headless --language it
```

`--language` accepts `en`, `de` or `it`; `--langid` accepts any 16-bit Windows
LANGID (for example `0x0407`). The host overrides `GetSystemDefaultLangID`
because the 2.06B executable chooses its language from the primary Windows
language.

### Current limitations

- The graphics path still loads the original `KLIB_Software_Plugin.dll` and uses
  pcrecomp's HLE DirectDraw. It is a correctness reference only. The final target
  is a native OpenGL backend behind the game's KLIB renderer interface (the game
  already probes for `KLIB_OpenGL_PlugIn.dll`).
- Audio Compression Manager conversion is a bring-up stub: it reports success
  without decoding 4-bit ADPCM. MIDI has no output device, and AVI intro playback
  deliberately fails so startup can continue. Sound effects/music and intros are
  not yet real.
- The tested boot is headless. Screen presentation and interactive input still
  need validation.
- Language selection is a host option; the extraction manifest records the
  language, but there is no launcher yet that passes it automatically.
- The Linux host target has not been built.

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
work/<lang>/original/base/   localized base 1.0 exe and renderer DLLs (ignored)
work/<lang>/original/2.06b/  2.06B exe and renderer DLLs (ignored)
work/<lang>/recomp/          generated main-executable C (ignored)
work/<lang>/recomp_software/ generated software-plugin C (ignored)
work/<lang>/extracted.json   extraction manifest (ignored)
```

## Design notes

- The 2.06B executable and renderer plugins lift with
  [pcrecomp](https://github.com/sp00nznet/pcrecomp). The lift driver adds the
  missing alternate entry points, including ones stored through `lea`, so the
  generated dispatch table covers function-pointer targets inside existing
  bodies.
- The renderer is isolated behind the game's dynamically loaded KLIB plugin
  interface. The intended renderer is a new OpenGL backend (Vulkan optional),
  not a Direct3D translation layer.
- The x64 target uses a based guest-memory model, preserving the original
  32-bit guest addresses inside a 4 GB arena.
- The game's UI text table comes from `_SETUP.LIB`, which is itself an
  InstallShield-compressed archive. This is also where localized setup strings
  come from, so the extraction path is language-specific automatically.
- The setup deliberately excludes the DirectX and Glide renderer libraries from
  the runtime directory, even though they are present on the retail discs.

## License

The project's own source license is not yet chosen. Third-party notices are in
`THIRD_PARTY_NOTICES.md` and `LICENSES/`.
