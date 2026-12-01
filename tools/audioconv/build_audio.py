# SPDX-License-Identifier: GPL-3.0-or-later
"""Gera o áudio do pacote (out/pkg/audio) para a mini-engine do runtime (PS3), a partir da
instalação do próprio usuário, usando o FMOD Studio dela para renderizar cada evento offline.

Para cada evento: renderiza (parâmetros no padrão), detecta a região de loop
(loopfind.py), recorta introdução + uma volta do loop e grava IMA-ADPCM (PTA1). O índice
out/pkg/audio/index.tsv tem: caminho, arquivo, one-shot, 3D, distância mín/máx, loop, state.

Variantes: para eventos com o parâmetro "state", renderiza state=0..3 (música) ou 0..5 (SFX),
descartando as mudas e as idênticas; a engine troca de variante quando o jogo muda o state.
Outros parâmetros (isnoise, swapmode...) usam o valor padrão.

Uso: python tools/audioconv/build_audio.py [--game PASTA] [--out PASTA] [--only TEXTO]
"""
import argparse
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from loopfind import read_wav, find_loop  # noqa: E402
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from gamedir import require_game  # noqa: E402

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
EXE = os.path.join(ROOT, 'build', 'tools', 'audioconv.exe')
RATE = 32000
# no Windows, não abre uma janela de console para cada chamada do audioconv (conversor com janela)
NOWIN = getattr(subprocess, 'CREATE_NO_WINDOW', 0)


def lead_silence(exe, game, wav, path):
    """amostras de silêncio no começo do render do evento (None se falhou ou ficou mudo)"""
    res = subprocess.run([exe, 'render', game, wav, path, '2.0'], capture_output=True, text=True, creationflags=NOWIN)
    if res.returncode != 0:
        return None
    x = read_wav(wav)
    nz = (abs(x.astype('int32')).max(axis=1) > 8).nonzero()[0]
    return int(nz[0]) if len(nz) else None


def calibrate(exe, game, wav, rows, log):
    """Latência fixa do FMOD no render offline: o evento começa no bloco 0, mas o som só sai
    ~11 blocos de mixagem depois (11264 amostras = 352 ms com o FMOD do jogo). É o valor mais
    frequente do silêncio inicial de vários efeitos sonoros (quase todos começam no instante 0;
    alguns sorteiam variações e saem um pouco antes ou depois). Essa parte é cortada de todo
    som, senão tudo toca atrasado no jogo."""
    leads = []
    for r in rows:
        if r[2] == '1' and r[0].startswith('event:/sfx/') and len(leads) < 16:
            v = lead_silence(exe, game, wav, r[0])
            if v is not None:
                leads.append(v)
    lat = max(set(leads), key=leads.count) if leads else 0
    if lat > RATE:   # mais de 1 s: medição estranha, não corta nada
        lat = 0
    log('latência do FMOD no render: %d amostras (%.0f ms), cortada do começo de todos os sons' % (lat, lat * 1000.0 / RATE))
    return lat


def run(game, out, exe=EXE, tmpdir=None, only='', log=print, progress=None):
    """Renderiza os eventos de `game` para `out` (pasta audio do pacote).
    progress(feitos, total) é chamado a cada evento."""
    os.makedirs(out, exist_ok=True)
    tmpdir = tmpdir or os.path.join(os.path.dirname(os.path.abspath(out)), 'audio_tmp')
    os.makedirs(tmpdir, exist_ok=True)
    lst = os.path.join(tmpdir, 'events.tsv')
    subprocess.run([exe, 'list', game, lst], check=True, capture_output=True, creationflags=NOWIN)
    rows = [l.rstrip('\n').split('\t') for l in open(lst, encoding='utf-8')][1:]
    index = []
    t0 = time.time()
    total_bytes = 0
    fileno = 0
    wav = os.path.join(tmpdir, 'tmp.wav')
    lat = calibrate(exe, game, wav, rows, log)
    for i, r in enumerate(rows):
        if progress:
            progress(i, len(rows))
        path, tl_ms, one, is3d, dmin, dmax = r[0], int(r[1]), r[2] == '1', r[3] == '1', r[4], r[5]
        params = r[6] if len(r) > 6 else ''
        if only and only not in path:
            continue
        maxsec = 30.0 if one else min(tl_ms / 1000.0 + 30.0, 600.0)
        # variantes do parâmetro "state" (o jogo usa 0..5); as mudas ou iguais à anterior são descartadas
        has_state = any(p.split(':')[0] == 'state' for p in params.split(',') if p)
        states = [None] if not has_state else list(range(4 if '/music/' in path else 6))
        sigs = []
        for st in states:
            cmd = [exe, 'render', game, wav, path, '%.1f' % maxsec] + ([] if st is None else ['state=%d' % st])
            res = subprocess.run(cmd, capture_output=True, text=True, creationflags=NOWIN)
            if res.returncode != 0:
                log('falhou: %s %s %s' % (path, st, res.stderr.strip()))
                continue
            nsamp, stopped = (int(v) for v in res.stdout.split())
            x = read_wav(wav)
            amp = abs(x.astype('int32')).max(axis=1)
            nz = (amp > 8).nonzero()[0]
            if len(nz) == 0 and st not in (None, 0):
                continue   # variante muda
            # assinatura: envelope dos primeiros 20 s, para descartar variantes idênticas
            env = abs(x[: RATE * 20].astype('float32')).mean(axis=1)
            env = env[: len(env) - len(env) % 3200].reshape(-1, 3200).mean(axis=1) if len(env) >= 3200 else env
            dup = any(len(e) == len(env) and (abs(e - env).mean() < 2.0) for e in sigs)
            if dup:
                continue
            sigs.append(env)
            loop = None if (one or stopped) else find_loop(x, RATE)
            if loop is None and not one and not stopped and maxsec < 600:
                # sem loop na janela: o som pode ter loop interno mais longo que a linha do tempo
                # do evento (music/tutorial: timeline de 75 s; com 105 s renderizados a música
                # "reiniciava" no meio no jogo). Renderiza até 10 min e procura de novo.
                cmd = [exe, 'render', game, wav, path, '600.0'] + ([] if st is None else ['state=%d' % st])
                res = subprocess.run(cmd, capture_output=True, text=True, creationflags=NOWIN)
                if res.returncode == 0:
                    x = read_wav(wav)
                    nz = (abs(x.astype('int32')).max(axis=1) > 8).nonzero()[0]
                    loop = find_loop(x, RATE)
            if loop:
                start, end, ls, le = 0, loop[1], loop[0], loop[1]
            else:
                end = int(nz[-1]) + 1 if len(nz) else 1
                start, ls, le = 0, 0, 0
                if not one and not stopped:
                    ls, le = 0, end   # contínuo sem loop achado: repete tudo (aproximação)
            # corta a latência do render (os pontos de loop são absolutos no WAV)
            start = min(lat, int(nz[0])) if len(nz) else lat   # nunca corta som de verdade
            end = max(end, start + 1)
            if le > ls:
                ls = max(ls, start)
                if le <= ls:
                    ls, le = start, end
            fname = '%04d.pta' % fileno
            fileno += 1
            subprocess.run([exe, 'encode', wav, os.path.join(out, fname), str(start), str(end), str(ls), str(le)],
                           check=True, capture_output=True, creationflags=NOWIN)
            total_bytes += os.path.getsize(os.path.join(out, fname))
            index.append('\t'.join([path, fname, '1' if one else '0', '1' if is3d else '0', dmin, dmax,
                                    '%d:%d' % (ls - start, le - start) if le > ls else '', '' if st is None else str(st)]))
        if i % 25 == 0:
            log('%d/%d eventos, %d arquivos, %.0f MB, %.0fs' % (i, len(rows), fileno, total_bytes / 2**20, time.time() - t0))
    with open(os.path.join(out, 'index.tsv'), 'w', encoding='utf-8') as fh:
        fh.write('caminho\tarquivo\toneshot\t3d\tdist_min\tdist_max\tloop\tstate\n')
        fh.write('\n'.join(index) + '\n')
    for f in (wav, lst):
        try:
            os.remove(f)
        except OSError:
            pass
    try:
        os.rmdir(tmpdir)
    except OSError:
        pass
    if progress:
        progress(len(rows), len(rows))
    log('áudio: %d eventos, %.0f MB (%.0fs)' % (len(index), total_bytes / 2**20, time.time() - t0))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--game', default='')   # vazio: acha a instalação da Steam
    ap.add_argument('--out', default=os.path.join(ROOT, 'out', 'pkg', 'audio'))
    ap.add_argument('--only', default='')
    a = ap.parse_args()
    run(require_game(a.game), a.out, tmpdir=os.path.join(ROOT, 'out', 'audio_tmp'), only=a.only)


if __name__ == '__main__':
    main()
