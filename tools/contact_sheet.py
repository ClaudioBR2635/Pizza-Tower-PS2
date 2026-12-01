# SPDX-License-Identifier: GPL-3.0-or-later
"""Junta várias capturas BMP do runtime (--shot) numa grade PNG reduzida (depuração).
Uso: python tools/contact_sheet.py saida.png [--cols 4] [--scale 2] a.bmp b.bmp ..."""
import argparse
import struct
import zlib


def read_bmp(path):
    b = open(path, 'rb').read()
    off = struct.unpack_from('<I', b, 10)[0]
    w, h = struct.unpack_from('<ii', b, 18)
    flip = h > 0
    h = abs(h)
    rows = []
    for y in range(h):
        o = off + (h - 1 - y if flip else y) * w * 4
        rows.append(b[o:o + w * 4])
    return w, h, rows


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('out')
    ap.add_argument('files', nargs='+')
    ap.add_argument('--cols', type=int, default=4)
    ap.add_argument('--scale', type=int, default=2, help='divisor de tamanho')
    a = ap.parse_args()
    imgs = [read_bmp(f) for f in a.files]
    w, h = imgs[0][0] // a.scale, imgs[0][1] // a.scale
    cols = min(a.cols, len(imgs))
    nrows = (len(imgs) + cols - 1) // cols
    W, H = w * cols, h * nrows
    canvas = [bytearray(W * 3) for _ in range(H)]
    for i, (iw, ih, rows) in enumerate(imgs):
        cx, cy = (i % cols) * w, (i // cols) * h
        for y in range(h):
            src = rows[y * a.scale]
            line = canvas[cy + y]
            for x in range(w):
                p = (x * a.scale) * 4
                line[(cx + x) * 3:(cx + x) * 3 + 3] = bytes((src[p + 2], src[p + 1], src[p]))
    raw = b''.join(b'\0' + bytes(r) for r in canvas)

    def chunk(t, d):
        return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
    png = b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', W, H, 8, 2, 0, 0, 0)) + \
        chunk(b'IDAT', zlib.compress(raw, 6)) + chunk(b'IEND', b'')
    open(a.out, 'wb').write(png)


if __name__ == '__main__':
    main()
