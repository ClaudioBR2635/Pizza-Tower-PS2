# SPDX-License-Identifier: GPL-3.0-or-later
"""Gera pares NOME.raw (deflate puro, como no .zip) + NOME.orig a partir de arquivos do pacote,
para o tools/tests/inflate_test.c. Uso: python tools/tests/inflate_test.py PASTA_SAIDA"""
import glob
import os
import sys
import zlib

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
out = sys.argv[1]
os.makedirs(out, exist_ok=True)
files = sorted(glob.glob(os.path.join(ROOT, 'out', 'pkg', 'tex', '*.dxt')))[::12]
files += sorted(glob.glob(os.path.join(ROOT, 'out', 'pkg', 'tex', '*.qck')))[::40]
files += [os.path.join(ROOT, 'out', 'pkg', 'game.ptp')]
files += sorted(glob.glob(os.path.join(ROOT, 'out', 'pkg', 'datafiles', 'lang', '*.txt')))[:3]
files += sorted(glob.glob(os.path.join(ROOT, 'out', 'pkg', 'audio', '*.pta')))[::200]
names = []
for i, f in enumerate(files):
    d = open(f, 'rb').read()
    level = (1, 6, 9)[i % 3]
    c = zlib.compressobj(level, zlib.DEFLATED, -15)
    raw = c.compress(d) + c.flush()
    n = 't%03d' % i
    open(os.path.join(out, n + '.raw'), 'wb').write(raw)
    open(os.path.join(out, n + '.orig'), 'wb').write(d)
    names.append(n)
print(' '.join(names))
