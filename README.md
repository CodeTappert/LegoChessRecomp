# LEGO Chess — static recompilation

A clean-room host and static-recompilation build pipeline for the 1998 Windows
game LEGO Chess. The goal is a native Windows x64 port with an OpenGL/Vulkan
renderer (no DirectDraw/Direct3D/Glide wrapper), followed by a Linux build.

The repository contains no game data. Users must supply their own ISO and the
official 2.06B update. Extracted data and generated lifted code live in ignored
`game/` and `work/` directories.

## Status

- **M0 (in progress):** user-supplied ISO/patch extraction and build validation.
  English 1.0 and the international 2.06B update are supported. The extractor
  can also unpack the base executable/renderer DLLs from `main.z` for lifting.
- **Next:** x64 based-memory host, import layer, first message pump, then the
  software renderer as a correctness reference.
- German and Italian ISOs are planned additional target profiles. They are not
  supported until their hashes and layouts have been tested.

## Requirements for this stage

- Python 3.10 or newer
- `pip install -r requirements.txt` (pycdlib)
- The user's own LEGO Chess ISO
- The official 2.06B update installer (`Upgrade206b_int.exe`), or the ZIP that
  contains it

The original English ISO is the UK/International English release. The official
2.06B update is the recommended code baseline; without it the setup selects the
base 1.0 executable from `main.z`.

## Setup (extraction stage)

From this directory:

```powershell
pip install -r requirements.txt
python extract_game.py --iso "D:\path\LEGO Chess.iso" `
  --patch "D:\path\Upgrade206b_int.exe"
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
- verifies known core-file hashes and reports the detected build;
- extracts base `Lego Chess.exe` and the three renderer DLLs from `main.z` into
  `work/original/base/`;
- if supplied, extracts the 2.06B executable/plugins into
  `work/original/2.06b/`, and its `puzzles2.cdf`/registration BMPs into `game/`;
- writes `work/extracted.json` with source hashes and the selected baseline.

The command fails closed on an unsupported ISO or update unless
`--allow-unknown-build` is explicitly passed.

## Repository layout

```text
extract_game.py             CLI entry point
legochess_setup/
  builds.py                 known build hashes and localized profile data
  dcl.py                    PKWARE DCL decompressor (zlib blast port via pcrecomp)
  mainz.py                  main.z container reader
  update.py                 embedded ZIP payload reader for the update
  iso.py                    Joliet ISO 9660 access
  cli.py                    extraction/validation orchestration
tests/                      synthetic-data unit tests; no game files required
```

Runtime output:

```text
game/                       extracted assets used by the future host (ignored)
work/original/base/         base 1.0 exe and renderer DLLs (ignored)
work/original/2.06b/        2.06B exe and renderer DLLs (ignored)
work/extracted.json         extraction manifest (ignored)
```

## Design notes

- The base game executable can be lifted with
  [pcrecomp](https://github.com/sp00nznet/pcrecomp). A trial lift of the 2.06B
  executable and its renderer plugins completed without reported lift failures.
- The renderer is isolated behind the game's dynamically loaded KLIB plugin
  interface. The intended renderer is a new OpenGL backend (Vulkan optional),
  not a Direct3D translation layer.
- The x64 target will use a based guest-memory model, preserving the original
  32-bit guest addresses inside a 4 GB arena. The host and import layer are not
  implemented yet.

## License

The project's own source license is not yet chosen. Third-party notices are in
`THIRD_PARTY_NOTICES.md` and `LICENSES/`.
