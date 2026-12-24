# Windows x64 and Linux host bring-up notes

Date: 2026-12-24  
Base: pcrecomp `5c61db4c98cded9c79acb5ff98dea9b907527f4b` (Git submodule at
`third_party/pcrecomp`) plus `patches/pcrecomp-win64-host.patch`

## Result

The generated 2.06B executable runs with pcrecomp's portable win32hle runtime in
a 64-bit Windows host. The host registers a virtual `KLIB_OpenGL_PlugIn.dll`;
the engine's OpenGL plugin probe succeeds and every render driver slot is served
by the native OpenGL backend. No retail DirectDraw/Direct3D/Glide/software
renderer plugin is installed or loaded in the supported setup.

The English, German and Italian 1.0 base executables also boot and render in
separate host builds (entries `0x004678C0` and `0x00467BD0`; 2,523 and 2,486
lifted functions respectively); see [1.0 base hosts](#10-base-hosts).

The same host source also builds as an x86-64 Linux ELF and runs under Linux;
see [Linux host](#linux-host) below. The platform scripts open a GUI settings
launcher, F1 opens the same controls in game, and the host supports independent
window and internal render resolutions plus master, music, FMV and sounds
volumes. The launcher, mouse/keyboard-driven overlay, render-target switching,
preflight check and launcher-spawn paths were exercised on Windows and
Linux/Xvfb; the CTest suite has nine checks.

The tested English 2.06B boot and menus:

- pass the CD/volume check;
- load all loose `main.z` assets and the UI string table;
- traverse the startup ADPCM path with native MS ADPCM decoding;
- play the startup `lmi.avi` → `krisalis.avi` → `intro.avi` AVI sequence, with
  decoded video frames drawn through the KLib movie slot and audio present in
  the host output mix;
- create a profile and navigate the 3D main-menu room, Story game map and Story
  game board with injected input;
- render the logo, menu UI, 3D room objects and story board correctly.

The main rendering milestone was the KLib triangle primitive at driver slot
0x74. Its argument is not the polygon `[count, vertices]` structure used by
slots 0x54..0x70; it points to a UV array, three vertex pointers and three
per-vertex colours. The engine submits about 1,281 triangles per room frame.
Implementing that primitive filled the missing 3D objects (chair,
doorway/outdoor view, king, chess table, book, globe and story board).

German and Italian data sets are supported by setup and language selection. The
update host has also navigated a German profile into the 3D room. On Linux, the
German (`--language de`, LANGID `0x0407`) and Italian (`--language it`, LANGID
`0x0410`) localized profile screens were captured. The software plugin lift
remains a reference analysis (422 functions) but is not linked into the host.
The default host links the 2,767-function 2.06B executable; the three 1.0 base
hosts link the English 2,523-function and German/Italian 2,486-function
executables.

## 1.0 base hosts

The localized executable extracted from each 1.0 disc's `main.z` is lifted and
linked as its own host. The English release has an entry of `0x004678C0`, an
image span of `0x2F7000` and an image end of `0x6F7000`; its KLib texture-format
table is at `0x006B9B80`. The German and Italian releases have entry
`0x00467BD0`, image span `0x2F9000`, image end `0x6F9000` and their texture-format
table at `0x006BBB40`. The tables are count words followed by 0x38-byte
descriptors; the 2.06B table is at `0x006F38C0`. The host selects the table from
the lifted entry point before the engine starts.

The English lift needs the manual seed `0x00468620`. Stock recovery misses a
`.data` function pointer to this small registration function, and boot stops at
`ICALL: unresolved VA 0x00468620`. With the seed, the English module contains
2,523 functions and 194 recovered seeds. The German and Italian modules lift
without a manual seed and each contain 2,486 functions. The optional
board-selection click assist is injected into all three base modules as well.
The host selects the English or German/Italian board globals from the lifted
entry point. The assist still redirects only source-piece selection; destination
clicks are not changed.

The base profile screen exposed a depth-order difference. Its texture-256 2D
backdrop polygons are interleaved with the 3D feather triangles and share their
1/w depth range. All 1.0 base hosts apply a `+0.001` polygon depth bias (the
2.06B host keeps zero), which keeps the backdrop pass behind the feather and
restores the original profile screen. The English base profile screen, profile
creation, 3D main-menu room and `lmi.avi` intro were validated. The German and
Italian base profile screens, profile creation and 3D rooms were validated
against clean base-only setups built from their ISOs.

The German and Italian 1.0 engines pass two stale pointers to `HeapFree` during
the profile-to-room transition. The host's heap validation now verifies that the
guest header is in mapped guest memory and contains the heap magic before
touching it, so these invalid frees are logged and ignored instead of faulting
the host. The rooms then load and render. The stale frees are still a known
localized-base oddity; longer gameplay validation is outstanding.

## MIDI music

The game's music player drives WINMM's midiStream API. It opens one stream with
`CALLBACK_FUNCTION`, sets the time division with `midiStreamProperty`
(`MIDIPROP_TIMEDIV`, 192), prepares two 0x800-byte `MIDIHDR` buffers, and queues
them with `midiStreamOut`. The valid data length is in `dwBytesRecorded`. The
buffers contain `MIDIEVENT` records (tick deltas, tempo changes and optional
`MEVT_F_CALLBACK` flags), not raw MIDI bytes. The completion and position
callbacks are what keep the game's double buffer refilled.

The host implements the stream functions and the `midiOut*` header helpers. The
portable default backend is `src/midi_soft.c`, a dependency-free 44.1 kHz stereo
software synth mixed through pcrecomp's host audio streams. It parses the
`MIDIEVENT` chunks, tracks tempo/time division, renders notes, controllers and
program changes with a small General MIDI family approximation, emits
`MOM_POSITIONCB` for callback-flagged events, and emits `MOM_DONE` when each
buffer has been consumed. The output is mixed with the game's DirectSound
effects.

A native WinMM output backend is available as an opt-in (`native_midi=1` in
`legochess.ini`, `--native-midi`, or `LEGOCHESS_MIDI_NATIVE=1` when no config key
is present). If the device cannot be opened it falls back to the software synth.
The software path is the default because MIDI devices may enumerate on systems
where they cannot actually be opened. `midi_selftest` checks the stream parser,
timing, callbacks and teardown; the update and all three 1.0 base hosts streamed
music on Windows, and the update host streamed it under Linux/Xvfb.

## AVI movies

The engine's movie player uses the AVIFile/AVIStream API. It opens each file
with `AVIFileOpenA`, enumerates streams through `AVIFileInfoA`,
`AVIFileGetStream` and `AVIStreamInfoA`, reads the audio format and PCM through
`AVIStreamReadFormat` and `AVIStreamRead`, and obtains decompressed video frames
through `AVIStreamGetFrameOpen` and `AVIStreamGetFrame`. `AVIStreamGetFrame`
returns a packed DIB. There are two consumers:

- The full-screen movie player requests a 16-bit BI_RGB RGB555 DIB and hands
  `(movie context, packed DIB, destination RECT)` to KLib driver slot `0x8C`;
  the retail software driver backs that slot with `DrawDibDraw`.
- The advisor portraits request a 24-bit BI_RGB BGR DIB, convert each frame into
  an ARGB4444 texture, and draw it as a 2D quad with blending. Their conversion
  code color-keys pixels equal to `0x00808090` (the RGB555 `0xC212` background
  expanded by plain left shifts).

The host implements this subset in `src/avi_host.c` and `src/hle_extra.c`.
FFmpeg opens the AVI through a custom AVIO context, decodes the video stream to
the packed DIB format requested by `AVIStreamGetFrameOpen` (16-bit RGB555 for
full-screen movies, 24-bit BGR for advisors, with a 32-bit BGRA fallback), and
decodes audio to 16-bit PCM, normalizing 8-bit PCM up to 16-bit. Frames are
bottom-up unless a negative wanted height requests top-down. RGB555 sources
converted to 24/32-bit frames use the original shift-only 5-to-8-bit expansion
instead of swscale's replicated conversion, preserving the engine's
`0x00808090` chromakey. The audio track is decoded once when the file opens and
is then served by `AVIStreamRead` in sample-frame units, matching the engine's
per-video-frame consumption. Video frames are decoded on demand; sequential
requests continue the decoder, while a backward request reopens it. A getter
retains its last frame for repeated requests.

The KLib slot `0x8C` implementation in `src/renderer_gl.c` uploads a 16/24/32-bit
packed DIB to an OpenGL texture and draws it at the destination RECT. It
disables depth testing and blending, does not clear the rest of the frame, and
restores the GL state. The movie loop then calls slot `0x20` to present the
frame, so the engine's black bars and any underlying game scene remain under the
rectangle.

FFmpeg is optional at build time. On Windows, pass
`-DLEGOCHESS_FFMPEG_ROOT=<prefix>`; the post-build step copies the five runtime
DLLs and FFmpeg's license file beside the host. Linux finds the system
`libavformat`, `libavcodec`, `libavutil`, `libswscale` and `libswresample`
development libraries. Without FFmpeg, the host builds with AVI opens failing
and the engine skips movies. `-DLEGOCHESS_WITH_FFMPEG=OFF` forces the
movie-less build even if the libraries are available.

Verified: the 2.06B host played the startup `lmi.avi` (320x240, 280 frames),
`krisalis.avi` (320x240, 38 frames) and `intro.avi` (320x200, 499 frames) in
order; `intro.avi` is letterboxed at `0,40-640,440` and the other two fill the
screen. The English and German 1.0 base hosts also rendered the startup movies
with the requested 16-bit DIBs. On Linux, the 2.06B host rendered startup movie
frames under Xvfb with FFmpeg 6.1.1. A host-audio capture during the Windows
intro was non-silent, confirming the movie soundtrack reaches the output mix.

Live 128x128 advisor overlays (MS Video 1/CRAM, 24-bit BGR requested) were
validated in Quick Play on Windows for the English, German and Italian 1.0 base
hosts and the 2.06B update.
The host initially returned 32-bit frames, then 24-bit frames with swscale's
replicated RGB555 expansion; both left a gray rectangle because the engine's
conversion compares against `0x00808090`. With the shift-only expansion the
gray video backgrounds are keyed out and the board's blue/red portrait
backdrops show through. This keying happens in the game's 24-bit conversion;
the KLib chromakey state bit noted under the native renderer remains
unimplemented for other effects.

Story level intros use the full-screen movie path: the 2.06B update and English
1.0 base hosts both opened `Western/Movies/L1intro.AVI` (320x200, 16-bit) after
selecting the top-right Story-map node and confirming it. The clip played
letterboxed at `0,40-640,440` through KLib slot `0x8C`, then the Story board's
advisor AVIs loaded. The Story map was reached by hovering the room chess table
with a click script, accepting the red-curtain prompt, and selecting the map
node; the startup intros were skipped and in-game media was enabled immediately
before node selection. The English 1.0 base host also opened and rendered the
same `L1intro.AVI` under Linux/Xvfb.

## Linux host

The CMake host target is cross-platform and builds as
`build/linux-x64/legochess_recomp`; the README lists the dependencies and the
`tools/build_linux.sh` helper wraps the same configure/build.

Verified under Alpine 3.20 (musl), GCC 13.2.1, CMake 3.29.3, SDL2 2.28.5,
SDL2_ttf 2.20.2, FFmpeg 6.1.1 and Mesa 24.0.9 llvmpipe under Xvfb:

- all nine CTest checks pass with `SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy`:
  the four runtime tests, `msadpcm_selftest`, `host_config_selftest`,
  `midi_selftest`, `host_check_selftest` and `launcher_ui_selftest`;
- `--headless --opengl` with SDL's dummy video/audio drivers boots the
  user-supplied 2.06B executable and data and runs the startup ACM path with
  native MS ADPCM decoding;
- with Xvfb/GLX, the host creates an OpenGL 4.5 compatibility context, registers
  the native KLib driver at `0x6EA180`, and captures 1280x960 frames;
- English, German and Italian localized profile screens render correctly;
- the German and Italian 1.0 base hosts boot from base-only localized data,
  create a profile and reach their 3D rooms under Xvfb; the same two stale
  HeapFree pointers as on Windows are logged and ignored;
- startup AVI movie frames render correctly under Xvfb with the FFmpeg 6.1.1
  development/runtime libraries;
- the launcher UI renders under Xvfb/dummy video, and its Linux spawn path starts
  the host; the in-game F1 overlay was exercised with injected mouse and keyboard
  input under Xvfb, including dropdown selection, volume-slider changes and
  switching from direct window rendering to a 640x480 render target displayed in
  the 1280x960 window.

The only Linux-specific host fix needed so far was changing the renderer's
debug screenshot/dump paths from `\` to `/`. Full Linux gameplay and packaged
distribution still need work; Story level intro playback was validated on
Windows and Linux/Xvfb, while Story win/lose/outro still need testing.

## Native renderer

- The host creates the SDL/OpenGL window and owns a compatibility-profile
  context (OpenGL 4.6 tested on an AMD Radeon). The engine draws into the
  game's 640x480 coordinate space.
- Window size and internal render size are independent. With
  `render_width`/`render_height` set, the renderer creates an offscreen RGBA
  color texture and 16-bit depth renderbuffer, draws the game into that
  framebuffer, and scales the result to the window on each present. `0x0` keeps
  the original direct-to-window path. The F1 overlay and launcher can change the
  target live; if framebuffer objects are unavailable, the host logs the fallback
  and continues at window size.
- The virtual `KLIB_OpenGL_PlugIn.dll` hook owns driver slot 0, fills the
  engine's mode/driver descriptors itself, and returns success. The retail
  software plugin is not required. A legacy software-plugin comparison path
  remains in the renderer code but is not linked or preloaded by the shipping
  build.
- Textures are decoded from the engine's RGB565 and ARGB4444 TCAs to RGBA8,
  uploaded with linear filtering, and use repeat or clamp-to-edge according to
  the current state's wrap bit.
- Slots 0x54..0x70 are the polygon primitives and take `[count, vertices]`.
  Slot 0x74 is a triangle primitive with a separate structure (UV array,
  three vertex pointers, three colours). Both primitives use the current
  texture bind, per-vertex or constant colour, and alpha-blend state.
- The renderer uses a 16-bit depth buffer. Depth values are derived from the
  engine's `1/w` vertex values using the software driver's transform
  `(0.75 - 0.5/W) / 0.75`, with a corrected orthographic Z sign. The 1.0 base
  engines add a `+0.001` polygon depth bias so the 2D profile backdrop stays
  behind the 3D feather; 2.06B uses zero.
- The texture-format table address is engine-specific: `0x006B9B80` for English
  1.0, `0x006BBB40` for German/Italian 1.0 and `0x006F38C0` for 2.06B.
  `renderer_gl_set_engine_entry` selects it from the lifted entry point.
- Strip/fan slots 0x78 and 0x7C and the chromakey state bit are not yet
  implemented. The tested room and story screens use the polygon and
  single-triangle paths.

## Runtime build and pcrecomp patch

pcrecomp is pinned at a revision that predates the changes needed for lifted
renderer DLLs, MinGW data linkage and safe heap-pointer validation. Those
changes are kept as a reviewable patch:

```powershell
git submodule update --init --recursive
git -C third_party/pcrecomp apply ../../patches/pcrecomp-win64-host.patch
```

The patch makes three kinds of change:

- `RECOMP_WEAK` and `RECOMP_SHARED_DATA` use `__attribute__((selectany))` under
  MinGW/PE. Without it, weak globals were not merged across translation units
  and the first `recomp_resolve` call crashed at the based arena address. The
  host also compiles with `-fdata-sections`.
- `LoadLibraryA` now maps a lifted module at its preferred base, binds its
  imports, records the module and calls its lifted DllMain. `GetProcAddress`
  can resolve native exports of a mapped lifted module. A new
  `hle_module_add_virtual` API registers host-supplied modules such as
  `KLIB_OpenGL_PlugIn.dll`, so the engine's OpenGL plugin probe resolves the
  renderer hook without a real DLL.
- the based heap validator checks that a block header lies in mapped guest
  memory before reading its magic. The German/Italian 1.0 engines pass two stale
  `HeapFree` pointers during the profile-to-room transition; those frees are
  logged and ignored instead of faulting the host, and the rooms render.

The build uses MinGW-w64 GCC 16.1.0, CMake 3.31, Ninja 1.12, SDL2 2.32.10 and
SDL2_ttf 2.24.0. The runtime is compiled with
`-DRECOMP_MEM_BASE=0x100000000000ULL`, the based 4 GB guest-memory arena.

## Launcher, overlay and configuration toggles

`legochess.cmd` (Windows) and `legochess.sh` (Linux) launch the corresponding
host build with the repository-root `legochess.ini` passed as `--config`. Run with
no arguments and the script opens the GUI settings launcher; pass CLI options,
or set `LEGOCHESS_NO_LAUNCHER=1`, to launch directly. `LEGOCHESS_CONFIG` can
select another file. The selected host/edition is still chosen with
`host_windows` / `host_linux` and `exe` / `data`; the launcher configures that
host, and a GUI host/edition picker is not implemented.

`legochess.ini` supports `exe`, `data`, `language` (`auto`, `en`, `de`, `it`),
`opengl`, `headless`, `click_assist`, `native_midi`, `window_width`,
`window_height`, `render_width`, `render_height`, `fullscreen`, `master_volume`,
`music_volume`, `fmv_volume`, `sfx_volume`, `mute` and `click_log`. Relative
paths are resolved against the config file. The sample points at `game/en`,
enables `click_assist`, leaves `native_midi` at 0 and uses a 1280x960 window with
render size 0x0 (match window). The host's built-in default for every optional
improvement is off. New port-side improvements should be added to this
config/CLI toggle surface.

`window_width`/`window_height` set the windowed window size.
`render_width`/`render_height` set the internal render size: `0x0` matches the
window, while a fixed size draws the game into the offscreen target and scales to
the window. `fullscreen` starts in fullscreen; the render target keeps its
selected size. `master_volume`, `music_volume`, `fmv_volume` and `sfx_volume`
(0..100) feed the mixer buses, with `mute` as the master mute. Music covers the
MIDI soundtrack and the Win/Lose cues, FMV covers AVI movie audio, and Sounds is
the default for menu, voice, ambience, board and waveOut audio. Music also scales
the native WinMM MIDI volume. The host also accepts `--width`, `--height`,
`--render-width`, `--render-height`, `--fullscreen`/`--windowed`, `--volume`,
`--music-volume`, `--fmv-volume`, `--sfx-volume` and `--mute`/`--unmute`.

The launcher presents both resolutions as dropdowns, the four volumes as
draggable sliders, and the remaining settings as clickable toggle rows; it still
works from the keyboard and applies its settings when Play starts the selected
host. In game, F1 opens the overlay. The overlay supports the mouse (click a
dropdown field then an option, click a toggle row, drag a slider) as well as the
keyboard: Up/Down selects, Left/Right adjusts or cycles, Enter/Space opens a
dropdown or toggles a row, and F1/Esc closes. With a dropdown open, Up/Down
chooses and Enter selects; Esc closes just the dropdown. Window resolution,
fullscreen, all volumes, mute and click assist apply live; render-target changes
activate on the next frame; native MIDI is saved for the next start. The overlay
consumes game input while open and autosaves changes to the configured file. A
`--check` mode reports the config, executable/data paths,
display/render/audio/toggle settings, language, OpenGL state and FFmpeg build
state, returning nonzero when the executable or data directory is missing.

`LEGOCHESS_CLICK_ASSIST` and `LEGOCHESS_CLICKLOG` remain developer fallbacks
used only when neither a config key nor a CLI option sets the value.
`LEGOCHESS_CLICK_ASSIST_TRACE=1` logs engine-specific click-assist decisions.
`LEGOCHESS_AUDIO_TRACE=1` logs DirectSound buffer categories, host-stream bus
assignments and the AVI movie-audio handoff.
The developer input harness also accepts `LEGOCHESS_GL_CLICK_SCRIPT=<file>`,
which executes `wait`, `board`, `media`, `move`, `click`, `clicknow` and `key`
commands (640x480 game coordinates) through SDL event injection. `key` takes a
name such as `f1`, `up`, `right`, `enter` or `esc`; `board` dumps
engine-specific board state and `media 0`/`media 1` toggles runtime AVI skipping.
It runs after the auto-profile flow when `LEGOCHESS_GL_AUTO_PROFILE=1`, otherwise
after `LEGOCHESS_GL_CLICK_SCRIPT_START_MS` (default 6000 ms). For UI checks,
`LEGOCHESS_UI_OPEN_OVERLAY=1` opens the overlay at startup,
`LEGOCHESS_UI_TEST_HIDDEN=1` hides the launcher window,
`LEGOCHESS_LAUNCHER_DUMP=<file.bmp>` renders the launcher UI and exits, and
`LEGOCHESS_LAUNCHER_AUTOPLAY=1` skips the UI wait and attempts to launch.

## Bring-up findings

- **Renderer registration:** the host registers a virtual
  `KLIB_OpenGL_PlugIn.dll` (module base `0x7A000000`) and resolves its
  `KLIB_OpenGL_HookDll` through the shim registry. The hook owns KLib driver
  slot 0, registers the mode/driver descriptors itself, and returns success.
  The engine still probes for the retail renderer modules, but the
  setup-produced directory omits them; the log shows `not found` for the
  unreferenced retail plugins. `--preload` remains available for debug modules
  but is not needed by the shipping configuration.
- **CD check:** the 2.06B code compares the drive filesystem name with `CDFS`
  and the volume label with `LEGOCHESS`. It only tests bit 0 of
  `GetLogicalDrives` as a gate, so the fake drive mask must set bit 0. `D:` is
  mapped to the extracted data directory.
- **Loose assets:** the retail ISO does not expose the game's asset folders as
  loose files. Setup must extract the game asset entries from `main.z` into the
  runtime directory, omitting the unsupported DirectX, Glide and Software
  renderer plugin DLLs (the localized discs have one extra entry, a copy of the
  Glide plugin, in a `V1 Glide Plugin` folder). Without those assets the game's
  resource loader fails during menu setup.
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
  choose its language. The host defaults to `0x0409` (English) and accepts
  `--language en|de|it` or an explicit `--langid`. If neither option is given,
  it reads `game_build.code` from `extracted.json` in the game data directory;
  setup copies that metadata there, and a directory without it defaults to
  English. The localized data directories also supply the matching `text.txt`,
  `.loc` files, sounds and intro movies.

## Current audio/video/input state

- **ACM:** the game's sound assets are Microsoft ADPCM (tag 2, 4 bits) at 22050
  or 11025 Hz, converting to 16-bit PCM. The host decodes them itself, handling
  mono and stereo, full and partial blocks, and the WAVEFORMATEX coefficient
  table. `acmStreamSize` matches Windows ACM: source mode rounds up to whole
  blocks, destination mode rounds down. All 164 game ADPCM WAVs decoded
  byte-for-byte identically with this decoder and Windows ACM (21,407,980 PCM
  bytes); `msadpcm_selftest` is registered with CTest.
- **MIDI:** the game's MIDI stream is backed by the portable software synth by
  default, with an optional native WinMM backend; see [MIDI music](#midi-music).
  The update and all three 1.0 base hosts streamed music on Windows, and the
  update host streamed it under Linux/Xvfb.
- **AVI:** the engine's AVIFile/AVIStream movie path is implemented on FFmpeg.
  Full-screen movie frames are drawn through KLib slot `0x8C`; advisor frames
  are converted by the engine into ARGB4444 textures; see
  [AVI movies](#avi-movies). The startup intro sequence, a Story level intro
  (`L1intro.AVI`), live Quick Play advisor overlays (including their 24-bit
  chromakey path) and movie audio were validated. Story win/lose and outro
  cutscenes still need end-to-end validation.
- **Input/timers:** the DirectInput HLE and `timeGetSystemTime` shim are enough
  for the tested profile creation, camera panning, Story game map/board and
  Quick Play match navigation with synthetic input. The game's hardware mouse
  path polls `GetAsyncKeyState` for the buttons and takes its screen position
  from two globals filled in from `WM_MOUSEMOVE`. The host coalesces pending
  mouse-move messages and latches a very short button press for one poll. An
  attempt to mirror those position globals directly from the host was removed:
  it made selection unreliable even after a deliberate hover. In-match logging
  shows the remaining click problem is the game's own hit test, not delivery:
  every click was polled by `GetAsyncKeyState`. The board path picks an object
  under the cursor with `sub_0045D8E0`, maps it to board coordinates in
  `sub_00410C90`, and `sub_004104F0` selects the piece at that square, writing
  the selected-piece state at `0x653c44`. Tall piece models overlap the square
  behind their base, so clicking a torso can select nothing while clicking the
  base works. A controlled in-match test confirmed this: a base click at
  `(270,350)` selected piece `0x1D`, the same click deselected it, a torso click
  at `(350,280)` did not select, and the base click at `(350,350)` selected
  `0x1C`. An optional click assist is available with `--click-assist` (or
  `LEGOCHESS_CLICK_ASSIST=1`): it redirects an empty-tile torso click to the
  frontmost friendly piece in the same file within two ranks and reruns the
  normal selection path. The assist is injected into the 2.06B and all three 1.0
  base engines; the host selects the matching 2.06B, English or German/Italian
  board layout from the lifted entry point. The host default is off; the sample
  launcher config enables it. Pawn-row clicks and destination moves were verified
  to stay unchanged; the assist does not help choose a destination square behind
  a tall piece. The lift driver applies the required calls with
  `tools/click_assist_patch.py`. `LEGOCHESS_CLICK_ASSIST_TRACE=1` logs the
  engine-specific board state and every redirect for development. A scripted
  Quick Play torso click at `(350,280)` redirected row 3/col 5 to column 7 and
  selected piece `0x1C` on Windows for 2.06B and all three base engines; the
  English base did the same under Linux/Xvfb. Actual chess gameplay input,
  save/load and full keyboard/mouse coverage still need validation.
- **Click diagnostics:** `--clicklog <file>`, `click_log` in `legochess.ini`,
  or `LEGOCHESS_CLICKLOG` makes the runtime log raw mouse-button events, the
  button state returned by `GetKeyState`/`GetAsyncKeyState`, raw and transformed
  cursor positions, and candidate board/UI globals with millisecond timestamps.
  F9 marks a failed selection, F10 a successful one; the marker keys are
  swallowed while logging. The generic log's board/UI global fields are the
  2.06B addresses; use `LEGOCHESS_CLICK_ASSIST_TRACE=1` for engine-specific board
  state on base hosts. The diagnostic log itself does not change targets; the
  optional click assist is the only host-side target adjustment and is off unless
  enabled.

## Upstream self-test results

The initial portable-host validation on Windows x64 produced:

| Test | Windows x64 result |
|---|---|
| `win32hle_selftest` | all checks passed |
| `ddraw_selftest` | ok |
| `dinput_selftest` | ok |
| `dsound_selftest` (3D gains, SFX/FMV/MUSIC buses, movie-format and stream-bus checks) | ok |
| `msadpcm_selftest` (host audio decoder) | ok |
| `host_config_selftest` (launcher INI/path resolution and save round-trip) | ok |
| `midi_selftest` (software MIDI synth) | ok |
| `host_check_selftest` (built-host `--check` preflight) | ok |
| `launcher_ui_selftest` (launcher UI under dummy video) | ok |
| `host_selftest` (synthetic PE, message loop, WndProc) | runs; final WM_PAINT DIB-blit pixel check fails |
| `gdi_selftest` | fails: no host TrueType font found for Arial; also depends on `/tmp` fixture paths |
| `hle_path_selftest` | fails in `mkdtemp` (POSIX `/tmp` assumptions) |
| `storage_selftest` | fails: tries to create `C:/tmp/...` |

The four upstream runtime tests remain the CTest smoke tests; the host adds
`msadpcm_selftest` for the audio decoder, `host_config_selftest` for INI parsing,
saving and host/edition-line preservation, `midi_selftest` for the software
synth, `host_check_selftest` for the built host's preflight mode and
`launcher_ui_selftest` for launcher rendering under SDL's dummy video driver. All
nine pass on Windows x64 (update, all three 1.0 bases and the no-FFmpeg build) and
on Linux x86-64 (update and all three 1.0 bases). The other listed failures are
host font/fixture issues, not failures of the based memory model or the shim ABI.
AVI movie decoding is covered by the host integration runs described above, and
the F1 overlay/live render-target/key-injection path by the integration runs in
this document, rather than by data-independent CTest checks.

## Next host steps

1. **Renderer fidelity:** implement the strip/fan slots 0x78/0x7C and the
   chromakey state; validate clipping, alpha/depth ordering and filter fidelity
   across all scenes. The unused legacy software-plugin comparison path can be
   retired.
2. **Audio/video:** MIDI music is implemented through the portable software
   synth, AVI movie playback is implemented on FFmpeg, and MS ADPCM sound
   decoding is complete. Validate Story win/lose and outro cutscene overlays and
   audio during live gameplay, and package the FFmpeg runtime libraries with the
   Windows host.
3. **Executable/update/localization support:** the English, German and Italian
   1.0 base executables and the 2.06B international update are supported in
   separate hosts; validate localized/mixed data/executable combinations and
   investigate the localized-base stale HeapFree pointers. The board-selection
   click assist now covers all host engines; destination-click handling remains
   open.
4. **Gameplay and input:** validate chess gameplay, piece movement, save/load
   and full keyboard/mouse behavior; profile creation, menus, camera movement
   and Story game navigation are now exercised. The board-selection assist now
   covers the 2.06B and all three 1.0 base engines; destination-click handling is
   still unchanged and broader click validation is needed.
5. **Linux host:** the target builds, renders the localized profile screens and
   localized base rooms, plays MIDI and startup AVI movies, and now passes the
   launcher-UI and F1-overlay/render-target checks under Xvfb; add a reproducible
   container/CI build and validate full gameplay and audio parity.
6. **Packaging and UI:** the GUI settings launcher, F1 overlay, persisted
   window/render/audio settings and `--check` preflight now exist; automatic
   language selection comes from the manifest copy in the game data directory.
   Add a GUI-subsystem/console-less launcher build, a GUI host/edition picker,
   install integration and optional FFmpeg runtime packaging, while continuing to
   require user-supplied game data. Non-essential port improvements must remain
   explicit config/CLI toggles.
