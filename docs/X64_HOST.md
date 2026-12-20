# Windows x64 host bring-up notes

Date: 2026-12-20  
Base: pcrecomp `5c61db4c98cded9c79acb5ff98dea9b907527f4b` (Git submodule at
`third_party/pcrecomp`) plus `patches/pcrecomp-win64-host.patch`

## Result

The generated 2.06B executable and lifted `KLIB_Software_Plugin.dll` now link
with pcrecomp's portable win32hle runtime into a 64-bit Windows host. The
reference boot reaches a stable running state after initialization for the
English, German and Italian game-data sets:

- the CD/volume check passes;
- the renderer plugin is found and its `KLIB_Software_HookDll` export is called;
- all loose `main.z` assets and the UI string table are loaded;
- the 13 startup ADPCM conversions are traversed;
- the previous UI text-table crash is gone and no message box or unresolved
  import was observed in the tested boot.

This is still an intermediate bring-up. The graphics path is the original
software renderer plugin over pcrecomp's HLE DirectDraw; it is not the final
renderer. The tested runs were headless.

At this revision the lift driver generates 2767 functions for the 2.06B
executable and 422 for the software plugin.

## Runtime build and pcrecomp patch

pcrecomp is pinned at a revision that predates the changes needed for lifted
renderer DLLs and MinGW data linkage. Those changes are kept as a reviewable
patch:

```powershell
git submodule update --init --recursive
git -C third_party/pcrecomp apply ../../patches/pcrecomp-win64-host.patch
```

The patch makes two kinds of change:

- `RECOMP_WEAK` and `RECOMP_SHARED_DATA` use `__attribute__((selectany))` under
  MinGW/PE. Without it, weak globals were not merged across translation units
  and the first `recomp_resolve` call crashed at the based arena address. The
  host also compiles with `-fdata-sections`.
- `LoadLibraryA` now maps a lifted module at its preferred base, binds its
  imports, records the module and calls its lifted DllMain. `GetProcAddress`
  can resolve native exports of a mapped lifted module. The game needs this
  when it loads its renderer plugin and calls `KLIB_*_HookDll`.

The build uses MinGW-w64 GCC 16.1.0, CMake 3.31, Ninja 1.12, SDL2 2.32.10 and
SDL2_ttf 2.24.0. The runtime is compiled with
`-DRECOMP_MEM_BASE=0x100000000000ULL`, the based 4 GB guest-memory arena.

## Bring-up findings

- **Plugin preload ordering:** the KLIB plugins are mapped at guest
  `0x10000000`. win32hle's first guest thread would otherwise allocate its
  stack there. The host preloads `KLIB_Software_Plugin.dll` before entering the
  guest, then the guest stack allocates elsewhere (`0x10670000` observed). The
  preload also runs the lifted DllMain.
- **CD check:** the 2.06B code compares the drive filesystem name with `CDFS`
  and the volume label with `LEGOCHESS`. It only tests bit 0 of
  `GetLogicalDrives` as a gate, so the fake drive mask must set bit 0. `D:` is
  mapped to the extracted data directory.
- **Loose assets:** the retail ISO does not expose the game's asset folders as
  loose files. Setup must extract the game asset entries from `main.z` into the
  runtime directory, omitting only the unsupported DirectX/Glide plugin DLLs
  (the localized discs have one extra entry, a copy of the Glide plugin, in a
  `V1 Glide Plugin` folder). Without those assets the game's resource loader
  fails during menu setup.
- **UI text table:** the game loads `text.txt` through its resource loader and
  fills a 290-entry UI string table. Missing `text.txt` left the table null and
  the first menu-text measurement crashed inside the x87 string-width helper.
  The canonical table is stored as `Text.txt` inside the disc's `_SETUP.LIB`
  (itself an InstallShield-compressed archive). Setup now extracts that entry
  as `text.txt`. The English/German/Italian setup libraries contain their
  respective localized text table. This also removes the need for an external
  `text.txt` on alternate-installer ISOs that omitted the loose file.
- **Function-pointer entry points:** the stock function catalog missed the cold
  entry at `0x0045F9E1`, which the game stores through
  `lea eax, [0x0045f9e1]`. The runtime later called it via an indirect call and
  reported an unresolved VA. The lift driver now re-runs pcrecomp's
  `recover_functions` and additionally scans function extents for code pointers
  materialized by `lea`; the 2.06B catalog now includes `0x0045F9E1`,
  `0x0045FB0D` and 124 other recovered entry points. The scan is implemented in
  `tools/lift_game.py`.
- **Language selection:** the 2.06B executable uses `GetSystemDefaultLangID` to
  choose its language. The host shim defaults to `0x0409` (English) and now
  accepts `--language en|de|it` or an explicit `--langid`. The localized data
  directories also supply the matching `text.txt`, `.loc` files, sounds and
  intro movies.

## Current audio/video/input state

- **ACM:** the game's startup sound buffers use a source format of tag 2,
  mono, 4 bits, at 22050 or 11025 Hz, converting to 16-bit PCM. The current
  `acmStream*` shims are a bring-up stub: they report full input/output
  consumption without decoding ADPCM. This lets initialization continue but is
  not real audio; implement 4-bit ADPCM decoding before treating sound as
  supported.
- **MIDI:** the MIDI output shims currently return `MMSYSERR_NODRIVER`, so the
  game runs without music.
- **AVI:** movie initialization is accepted but opening/stream reads fail, so
  intro movies are skipped.
- **Input/timers:** the DirectInput HLE and `timeGetSystemTime` shim are enough
  for the tested boot; interactive input and screen presentation are not yet
  validated.

## Upstream self-test results

The initial portable-host validation on Windows x64 produced:

| Test | Windows x64 result |
|---|---|
| `win32hle_selftest` | all checks passed |
| `ddraw_selftest` | ok |
| `dinput_selftest` | ok |
| `dsound_selftest` | ok |
| `host_selftest` (synthetic PE, message loop, WndProc) | runs; final WM_PAINT DIB-blit pixel check fails |
| `gdi_selftest` | fails: no host TrueType font found for Arial; also depends on `/tmp` fixture paths |
| `hle_path_selftest` | fails in `mkdtemp` (POSIX `/tmp` assumptions) |
| `storage_selftest` | fails: tries to create `C:/tmp/...` |

The four tests registered in CTest remain the runtime smoke tests. The other
failures are host font/fixture issues, not failures of the based memory model or
the shim ABI.

## Next host steps

1. **Native renderer:** implement an OpenGL backend behind the game's KLIB
   renderer interface (the engine already probes for
   `KLIB_OpenGL_PlugIn.dll`). Present frames to a real SDL/OpenGL window and
   then retire the software-plugin/HLE-DirectDraw path.
2. **Audio:** implement real 4-bit ADPCM decoding, MIDI music output and AVI
   intro playback.
3. **Gameplay and input:** validate menus, mouse/keyboard input, chess gameplay,
   save/load and profile handling on the x64 host.
4. **Linux host:** port the host driver and renderer target.
5. **Packaging:** add a launcher that selects the language automatically from the
   extracted manifest, while continuing to require user-supplied game data.
