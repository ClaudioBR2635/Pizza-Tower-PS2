# SPDX-License-Identifier: GPL-3.0-or-later
"""Junta o pacote do jogo (out/pkg, gerado pelo conversor a partir da SUA cópia) num único
.zip, para copiar para o PS3 (HD ou pendrive) como um arquivo só.

O zip sai SEM compressão (store): texturas, áudio e o game.ptp já são comprimidos ou não
ganhariam quase nada, e assim o runtime lê cada arquivo direto de dentro do zip, sem extrair
nada no console. Cabe num pendrive FAT32 enquanto tiver menos de 4 GB (hoje ~2,8 GB).

Fica de fora o que o PS3 não usa e que tem dados do seu PC (pc_gamedir.txt, o caminho da
instalação do jogo, usado só pelo áudio FMOD do PC).

Uso: python tools/make_zip.py [--pkg out/pkg] [--out out/PizzaTower-PS3.zip]
O zip contém dados do jogo: é só para uso próprio, não distribua.
"""
import argparse
import os
import sys
import time
import zipfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))
SKIP = {'pc_gamedir.txt'}
# Comprimidos (deflate) no zip: as texturas DXT são quase todas espaço vazio do atlas e caem
# para ~4% (1,1 GB -> ~50 MB); ler pouco do disco e descomprimir no PS3 (runtime/core/inflate.c)
# é mais rápido que ler a página inteira. QOI, áudio (ADPCM) e PNG já vêm comprimidos: ficam sem.
DEFLATE_EXT = {'.dxt', '.qck', '.ptp', '.ttf', '.otf', '.txt', '.def', '.tsv', '.json', '.vert', '.frag', '.ini'}
FAT32_MAX = 4 * 1024 ** 3 - 1


def make(pkg, out, log=print, progress=None):
    """Junta a pasta `pkg` em `out` (zip sem compressão). progress(bytes_feitos, total)."""
    if not os.path.isfile(os.path.join(pkg, 'game.ptp')):
        raise SystemExit('sem %s/game.ptp: rode antes o conversor (tools/converter/build_pkg.py)' % pkg)
    files = []
    for d, dirs, names in os.walk(pkg):
        dirs.sort()
        for n in sorted(names):
            full = os.path.join(d, n)
            rel = os.path.relpath(full, pkg).replace(os.sep, '/')
            if rel in SKIP:
                continue
            files.append((rel, full))
    total = sum(os.path.getsize(f) for _, f in files)
    log('%d arquivos, %.2f GB' % (len(files), total / 1024 ** 3))
    tmp = out + '.tmp'
    t0 = time.time()
    done = 0
    # game.ptp primeiro (o runtime lê logo na abertura)
    files.sort(key=lambda x: (x[0] != 'game.ptp', x[0]))
    with zipfile.ZipFile(tmp, 'w', compression=zipfile.ZIP_STORED, allowZip64=True) as z:
        for i, (rel, full) in enumerate(files):
            if os.path.splitext(rel)[1].lower() in DEFLATE_EXT:
                z.write(full, rel, compress_type=zipfile.ZIP_DEFLATED, compresslevel=6)
            else:
                z.write(full, rel, compress_type=zipfile.ZIP_STORED)
            done += os.path.getsize(full)
            if progress and (i % 20 == 0 or i == len(files) - 1):
                progress(done, total)
    os.replace(tmp, out)
    size = os.path.getsize(out)
    log('ok: %s (%.2f GB, %.0fs)' % (out, size / 1024 ** 3, time.time() - t0))
    if size > FAT32_MAX:
        log('aviso: mais de 4 GB; não cabe num pendrive FAT32 (o PS3 só lê pendrive FAT32): use o HD')
    return size


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--pkg', default=os.path.join(ROOT, 'out', 'pkg'))
    ap.add_argument('--out', default=os.path.join(ROOT, 'out', 'PizzaTower-PS3.zip'))
    a = ap.parse_args()

    def bar(done, total):
        print('\r%5.1f%%' % (100.0 * done / total), end='', flush=True)
    make(a.pkg, a.out, progress=bar)


if __name__ == '__main__':
    main()
