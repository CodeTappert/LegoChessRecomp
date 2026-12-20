# Third-party notices

## pcrecomp

[pcrecomp](https://github.com/sp00nznet/pcrecomp) is included as a Git
submodule at `third_party/pcrecomp`, pinned to
`5c61db4c98cded9c79acb5ff98dea9b907527f4b`. Its `runtime/win32hle` and
`runtime/recomp32/recomp_types.h` are compiled into the x64 host. The setup
helpers also reuse its Python PKWARE DCL “explode” port from
`tools/assets/is3extract.py`, and its `LICENSES/blast-zlib.txt` notice.
The host also applies `patches/pcrecomp-win64-host.patch` (preferred-base module
loading, lifted-DLL import/DllMain support, native export lookup, and MinGW
`selectany` data linkage). pcrecomp is MIT licensed; its license text is in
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
