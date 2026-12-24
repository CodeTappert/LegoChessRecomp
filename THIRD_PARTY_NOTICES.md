# Third-party notices

The project's own source code is licensed under the MIT License; see
[LICENSE](LICENSE). The components below remain under their own licenses and are
not relicensed by this project.

## pcrecomp

[pcrecomp](https://github.com/sp00nznet/pcrecomp) is included as a Git
submodule at `third_party/pcrecomp`, pinned to
`5c61db4c98cded9c79acb5ff98dea9b907527f4b`. Its `runtime/win32hle` and
`runtime/recomp32/recomp_types.h` are compiled into the x64 host. The setup
helpers also reuse its Python PKWARE DCL “explode” port from
`tools/assets/is3extract.py`, and its `LICENSES/blast-zlib.txt` notice.
The host also applies `patches/pcrecomp-win64-host.patch` (preferred-base module
loading, lifted-DLL import/DllMain support, native export lookup, MinGW
`selectany` data linkage, safe validation of guest heap pointers, and the host
SFX/FMV/music audio buses). pcrecomp is MIT licensed; its license text is in
`LICENSES/PCRECOMP_MIT.txt`.

## zlib contrib/blast

The DCL decompressor is a Python port of `blast.c` from zlib's
`contrib/blast`:

> Copyright (C) 2003, 2012, 2013 Mark Adler  
> version 1.3, 24 Aug 2013

The full zlib-style permission notice is in `LICENSES/blast-zlib.txt`.

## QuickBMS format notes

The `main.z` and `.res` container layouts were documented by Luigi Auriemma's
QuickBMS scripts for LEGO Chess. No QuickBMS code is included; the readers in
this project are independent Python implementations written for the setup.

## SDL2 and SDL2_ttf (external dependencies)

The host links against SDL2 and SDL2_ttf supplied by the builder; neither is
included in this repository. SDL2 and SDL2_ttf are zlib-licensed. SDL2_ttf also
relies on FreeType and HarfBuzz, which carry their own license terms.
Redistributors of a built host should include the required SDL license notices.
See the [SDL license](https://github.com/libsdl-org/SDL/blob/main/LICENSE.txt)
and [SDL_ttf license](https://github.com/libsdl-org/SDL_ttf/blob/main/LICENSE.txt).

## FFmpeg (optional)

AVI movie playback can link against a user-supplied FFmpeg development build
(`libavformat`, `libavcodec`, `libavutil`, `libswscale`, `libswresample`). FFmpeg
is not included in this repository. Its license depends on the build
configuration: LGPL builds are possible, while GPL-enabled builds were used for
the Windows bring-up tests. Redistributors must include FFmpeg's license and
notices and comply with its terms. See the
[FFmpeg license](https://ffmpeg.org/legal.html) and
[FFmpeg project](https://ffmpeg.org/).
