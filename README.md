# LEGO Chess — static recompilation

A clean-room host and static-recompilation build pipeline for the 1998 Windows
game LEGO Chess. The goal is a native Windows x64 port with an OpenGL/Vulkan
renderer (no DirectDraw/Direct3D/Glide wrapper), followed by a Linux build.

The repository contains no game data. Users must supply their own ISO and the
official 2.06B update. Extracted data and generated code live in ignored `game/`
and `work/` directories.

## Status

- **M0 implemented:** user-supplied ISO/update extraction and build validation.
  English, German and Italian 1.0 discs are identified by their core-data hashes.
- **x64 host spike:** pcrecomp's portable win32hle runtime builds and runs as a
  64-bit Windows executable with the based guest-memory model. Core world/input/
  sound self-tests pass. See [docs/X64_HOST.md](docs/X64_HOST.md).
- **Game host target:** the generated 2.06B C now links with the x64 runtime
  into a first `legochess_recomp.exe` target (28 MB, MinGW x64). It starts and
  parses its command line; a permissive game boot has not yet been run.
- **Next:** run the first permissive boot, implement/fix the first missing Win32
  imports, and then bring up the software renderer as a correctness reference.
- The shared code target for all three languages is the official 2.06B
  executable. The localized 1.0 executables differ; the 2.06B updater is
  international and installs the same executable/plugins for every language.
  Language differences live in the game data archives (notably `main.z`,
  `tutorial.res` and the `intro/` movies).

## Supported releases

| Language | Official title | Build |
|---|---|---|
| English | LEGO Chess | UK/International 1.0 |
| German | LEGO Schach | 1.0 |
| Italian | LEGO Scacchi | 1.0 |

See [docs/LOCALIZED_TITLES.md](docs/LOCALIZED_TITLES.md) for the names used in
other languages and the sources used to verify them.

## Requirements for this stage

- Python 3.10 or newer
- `pip install -r requirements.txt` (pycdlib)
- A supported LEGO Chess ISO. BIN/CUE images must be converted to ISO first.
- The official 2.06B update installer (`Upgrade206b_int.exe`), or the ZIP that
  contains it. This is the common code baseline for the multilingual build.
- For the host runtime: Git (to initialise the pcrecomp submodule), MinGW-w64
  GCC, CMake 3.24+, Ninja, and SDL2/SDL2_ttf MinGW development packages.

## Setup (extraction stage)

From this directory, use one data/work pair per language so that the language
sets do not overwrite each other:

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

- extracts `main.z`, `pirates.res`, `western.res`, `tutorial.res` and the `intro/`
  movie tree from the ISO;
- verifies the known core-file hashes and reports the detected language/build;
- extracts the localized base `Lego Chess.exe` and three renderer DLLs from
  `main.z` into `work/<lang>/original/base/`;
- if supplied, extracts the 2.06B executable/plugins into
  `work/<lang>/original/2.06b/`, and its `puzzles2.cdf`/registration BMPs into
  `game/<lang>/`;
- writes `work/<lang>/extracted.json` with source hashes and the selected
  baseline.

The command fails closed on an unsupported ISO or update unless
`--allow-unknown-build` is explicitly passed.

## Host runtime build

The Windows host uses the pcrecomp runtime, pinned as a submodule at
`5c61db4c98cded9c79acb5ff98dea9b907527f4b`:

```powershell
git submodule update --init --recursive
```

The runtime build needs MinGW-w64, CMake, Ninja, and the SDL2/SDL2_ttf MinGW
development packages. Tested with SDL2 2.32.10 and SDL2_ttf 2.24.0. With the
SDL2 prefixes extracted on disk:

```powershell
cmake -S . -B build/host-x64 -G Ninja `
  -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_C_COMPILER=gcc `
  "-DCMAKE_PREFIX_PATH=C:\deps\SDL2-2.32.10\x86_64-w64-mingw32;C:\deps\SDL2_ttf-2.24.0\x86_64-w64-mingw32"
cmake --build build/host-x64
ctest --test-dir build/host-x64 --output-on-failure
```

At this stage this produces the reusable `pcrecomp_hle` runtime and four
upstream smoke tests (`win32hle_selftest`, `ddraw_selftest`, `dinput_selftest`,
`dsound_selftest`).

To link the generated game C, run pcrecomp's 32-bit PE pipeline on the user's
2.06B executable and point CMake at the output directory:

```powershell
cmake -S . -B build/host-x64 ... -DLEGOCHESS_RECOMP_DIR=C:\path\to\work\en\recomp
cmake --build build/host-x64 --target legochess_recomp
build/host-x64/legochess_recomp.exe --exe "work/en/original/2.06b/Lego Chess.exe" `
  --data game/en --headless
```

The exact lift command still needs to be wrapped in the setup script. The host
has not yet been run through a game boot.

## Repository layout

```text
CMakeLists.txt              x64 host runtime build (MinGW + SDL2)
extract_game.py             CLI entry point
docs/
  LOCALIZED_TITLES.md       localized product names and sources
  X64_HOST.md               Windows x64 host build findings
legochess_setup/
  builds.py                 known build hashes and localized profile data
  dcl.py                    PKWARE DCL decompressor (zlib blast port via pcrecomp)
  mainz.py                  main.z container reader
  update.py                 embedded ZIP payload reader for the update
  iso.py                    Joliet ISO 9660 access
  cli.py                    extraction/validation orchestration
tests/                      synthetic-data unit tests; no game files required
third_party/pcrecomp/       pcrecomp submodule, pinned
```

Runtime output:

```text
game/<lang>/                extracted assets used by the future host (ignored)
work/<lang>/original/base/   localized base 1.0 exe and renderer DLLs (ignored)
work/<lang>/original/2.06b/  2.06B exe and renderer DLLs (ignored)
work/<lang>/extracted.json   extraction manifest (ignored)
```

## Design notes

- The 2.06B executable and renderer plugins lift with
  [pcrecomp](https://github.com/sp00nznet/pcrecomp). A trial lift completed
  without reported lift failures.
- The renderer is isolated behind the game's dynamically loaded KLIB plugin
  interface. The intended renderer is a new OpenGL backend (Vulkan optional),
  not a Direct3D translation layer.
- The x64 target uses a based guest-memory model, preserving the original
  32-bit guest addresses inside a 4 GB arena. The runtime's x64 Windows build is
  validated, and a first generated-code host executable now links. A successful
  game boot and the import layer are still to come.

## License

The project's own source license is not yet chosen. Third-party notices are in
`THIRD_PARTY_NOTICES.md` and `LICENSES/`.
