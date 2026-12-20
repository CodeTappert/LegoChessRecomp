"""PKWARE DCL "implode" decompression.

This is a Python port of blast.c from zlib's contrib/blast, via pcrecomp's
tools/assets/is3extract.py.  The original notice and the pcrecomp MIT notice
must stay with this file; see LICENSES/blast-zlib.txt and
LICENSES/PCRECOMP_MIT.txt.
"""

# Copyright (C) 2003, 2012, 2013 Mark Adler
# version 1.3, 24 Aug 2013
#
# This software is provided 'as-is', without any express or implied
# warranty.  In no event will the author be held liable for any damages
# arising from the use of this software.
#
# Permission is granted to anyone to use this software for any purpose,
# including commercial applications, and to alter it and redistribute it
# freely, subject to the following restrictions:
#
# 1. The origin of this software must not be misrepresented; you must not
#    claim that you wrote the original software. If you use this software
#    in a product, an acknowledgment in the product documentation would be
#    appreciated but is not required.
# 2. Altered source versions must be plainly marked as such, and must not be
#    misrepresented as being the original software.
# 3. This notice may not be removed or altered from any source distribution.


def _huffman(rep):
    """Expand blast's run-length table into canonical count/symbol tables."""
    lengths = []
    for b in rep:
        lengths += [b & 15] * ((b >> 4) + 1)
    count = [0] * 14
    for n in lengths:
        count[n] += 1
    offs = [0, 0]
    for n in range(1, 13):
        offs.append(offs[n] + count[n])
    symbol = [0] * len(lengths)
    for s, n in enumerate(lengths):
        if n:
            symbol[offs[n]] = s
            offs[n] += 1
    return count, symbol


_LIT = _huffman(bytes([
    11, 124, 8, 7, 28, 7, 188, 13, 76, 4, 10, 8, 12, 10, 12, 10, 8, 23, 8,
    9, 7, 6, 7, 8, 7, 6, 55, 8, 23, 24, 12, 11, 7, 9, 11, 12, 6, 7, 22, 5,
    7, 24, 6, 11, 9, 6, 7, 22, 7, 11, 38, 7, 9, 8, 25, 11, 8, 11, 9, 12,
    8, 12, 5, 38, 5, 38, 5, 11, 7, 5, 6, 21, 6, 10, 53, 8, 7, 24, 10, 27,
    44, 253, 253, 253, 252, 252, 252, 13, 12, 45, 12, 45, 12, 61, 12, 45,
    44, 173]))
_LEN = _huffman(bytes([2, 35, 36, 53, 38, 23]))
_DIST = _huffman(bytes([2, 20, 53, 230, 247, 151, 248]))
_BASE = (3, 2, 4, 5, 6, 7, 8, 9, 10, 12, 16, 24, 40, 72, 136, 264)
_EXTRA = (0, 0, 0, 0, 0, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8)


def explode(src):
    """Decompress one PKWARE DCL stream.  Raises ValueError on bad input."""
    pos = 0
    bitbuf = 0
    bitcnt = 0
    n = len(src)

    def bits(need):
        nonlocal pos, bitbuf, bitcnt
        while bitcnt < need:
            if pos >= n:
                raise ValueError("DCL stream truncated")
            bitbuf |= src[pos] << bitcnt
            pos += 1
            bitcnt += 8
        value = bitbuf & ((1 << need) - 1)
        bitbuf >>= need
        bitcnt -= need
        return value

    def decode(table):
        count, symbol = table
        code = first = index = 0
        for length in range(1, 14):
            code |= bits(1) ^ 1          # DCL stores its codes inverted
            c = count[length]
            if code < first + c:
                return symbol[index + code - first]
            index += c
            first = (first + c) << 1
            code <<= 1
        raise ValueError("bad DCL code")

    literal_mode = bits(8)
    dict_bits = bits(8)
    if literal_mode > 1 or not 4 <= dict_bits <= 6:
        raise ValueError(
            "not a DCL stream (lit=%d, dict=%d)" % (literal_mode, dict_bits)
        )

    out = bytearray()
    while True:
        if bits(1):
            sym = decode(_LEN)
            length = _BASE[sym] + bits(_EXTRA[sym])
            if length == 519:
                return bytes(out)
            shift = 2 if length == 2 else dict_bits
            dist = (decode(_DIST) << shift) + bits(shift) + 1
            if dist > len(out):
                raise ValueError("DCL distance too far back")
            start = len(out) - dist
            for i in range(length):         # may overlap its own output
                out.append(out[start + i])
        else:
            out.append(decode(_LIT) if literal_mode else bits(8))
