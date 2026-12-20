# Third-party notices

## pcrecomp

The setup helpers reuse the Python PKWARE DCL “explode” port from
[pcrecomp](https://github.com/sp00nznet/pcrecomp), specifically
`tools/assets/is3extract.py`, and its `LICENSES/blast-zlib.txt` notice.
pcrecomp is MIT licensed; its license text is in `LICENSES/PCRECOMP_MIT.txt`.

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
