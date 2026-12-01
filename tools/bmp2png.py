# SPDX-License-Identifier: GPL-3.0-or-later
"""Converte as capturas BMP do runtime (--shot) em PNG. Uso: python tools/bmp2png.py a.bmp [b.bmp ...]"""
import struct, sys, zlib

def bmp2png(src, dst):
    b = open(src, 'rb').read()
    off = struct.unpack_from('<I', b, 10)[0]
    w, h = struct.unpack_from('<ii', b, 18)
    stride = (w * 4 + 3) & ~3
    flip = h > 0
    h = abs(h)
    rows = []
    for y in range(h):
        o = off + (h - 1 - y if flip else y) * stride
        r = b[o:o + w * 4]
        px = bytearray(w * 3)
        px[0::3] = r[2::4]; px[1::3] = r[1::4]; px[2::3] = r[0::4]
        rows.append(b'\0' + bytes(px))
    ch = lambda t, d: struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
    open(dst, 'wb').write(b'\x89PNG\r\n\x1a\n' + ch(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0))
                          + ch(b'IDAT', zlib.compress(b''.join(rows))) + ch(b'IEND', b''))

for a in sys.argv[1:]:
    bmp2png(a, a[:-4] + '.png')
