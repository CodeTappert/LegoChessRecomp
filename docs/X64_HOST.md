# Windows x64 host bring-up notes

Date: 2026-12-20  
Base: pcrecomp `5c61db4c98cded9c79acb5ff98dea9b907527f4b` (Git submodule at
`third_party/pcrecomp`)

## Result

pcrecomp's portable `runtime/win32hle` already contains a MinGW-w64 POSIX layer
(`runtime/win32hle/win/posix.[ch]` plus stand-in `sys/mman.h`,
`sys/statvfs.h` and `dlfcn.h`). It makes the 32-bit-guest host compile and run
as a **64-bit Windows executable** with a based 4 GB guest memory arena.

The build used:

- MinGW-w64 GCC 16.1.0 (`x86_64-w64-mingw32`), kernel32/user32/gdi32/etc. from
  the Windows SDK-style import libraries
- SDL2 2.32.10 and SDL2_ttf 2.24.0 MinGW development packages
- `-DSDL_MAIN_HANDLED`
- `-DRECOMP_MEM_BASE=0x100000000000ULL`
- include `runtime/win32hle/win`, force-include `runtime/win32hle/win/posix.h`
- SDL's `include/SDL2` directory on the include path (SDL_ttf.h includes
  `SDL.h` directly)

All 30 win32hle core translation units and `win/posix.c` compiled to x64
objects without errors.

## Self-test results

| Test | Windows x64 result |
|---|---|
| `win32hle_selftest` | **all checks passed** |
| `ddraw_selftest` | **ok** |
| `dinput_selftest` | **ok** |
| `dsound_selftest` | **ok** |
| `host_selftest` (synthetic PE, message loop, WndProc) | maps at `0x400000`, binds its import, runs the entry and message loop, WndProc runs; the final WM_PAINT DIB-blit pixel check fails |
| `gdi_selftest` | fails: no host TrueType font found for Arial; also depends on `/tmp` fixture paths |
| `hle_path_selftest` | fails in `mkdtemp` (POSIX `/tmp` assumptions) |
| `storage_selftest` | fails: tries to create `C:/tmp/...` |

The core message/window/shim spine and the DirectDraw/DirectInput/DirectSound
implementations are therefore proven to build and run on Windows x64. The
remaining failures are in host font discovery and tests that assume POSIX
fixture paths, not in the memory model or shim ABI.

## Repository integration

The tested pcrecomp revision is pinned as a Git submodule. The root
`CMakeLists.txt` builds the win32hle runtime as the static library
`pcrecomp_hle` and registers the four passing upstream smoke tests with CTest.
The Windows build is MinGW-w64 only for now; SDL2 and SDL2_ttf development
packages still have to be supplied by the developer.

## Consequences for the port

- The host does not need to be rewritten from scratch for x64. The pcrecomp
  runtime is already built by the project CMake target; the game-specific host
  driver is still to be added.
- The Windows font path needs work: the GDI layer currently looks for TrueType
  fonts by name but does not find `C:\Windows\Fonts\Arial`. A minimal host can
  register the fonts the game supplies, or point the font loader at a known
  font.
- The `/tmp` failures are selftest fixtures, not runtime requirements. The game
  host should not depend on them.
- The final renderer target is still a new OpenGL backend. win32hle's own
  DirectDraw/Direct3D HLE is useful for bring-up and comparison, but must not
  become the shipped graphics path.
- `host_selftest`'s DIB blit failure should be investigated before relying on
  GDI blits for the main UI. The game's in-frame UI is largely drawn through
  the renderer plugin and textures, so this may not block the main view.

## Next host steps

1. Build a minimal host executable that:
   - maps the user's 2.06B image for data/IAT,
   - links the generated C,
   - initializes the Win32 HLE shims,
   - boots to the CRT entry with a mapped data directory.
2. Add missing import shims and use permissive import stubs to find the first
   uncovered APIs.
3. Then replace the renderer plugin path with the OpenGL backend.
