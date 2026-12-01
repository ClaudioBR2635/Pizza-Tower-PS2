# SPDX-License-Identifier: GPL-3.0-or-later
"""Detecção de loop em um áudio renderizado offline pelo FMOD (tools/audioconv).

Quando a reprodução passa do fim da região de loop, o FMOD volta ao começo dela, então o
sinal depois do fim repete o sinal depois do começo: x[E + k] == x[S + k]. Achamos o
comprimento L = E - S correlacionando uma janela perto do fim do render com todo o áudio
anterior (FFT, envelope reduzido para ser rápido), refinamos amostra a amostra e depois
procuramos o menor S a partir do qual x[t + L] == x[t] vale até o fim.
Devolve (S, E) em amostras ou None se não houver repetição clara."""
import struct
import numpy as np


def read_wav(path):
    d = open(path, 'rb').read()
    i, ch, data = 12, 2, None
    while i + 8 <= len(d):
        cid, n = d[i:i + 4], struct.unpack_from('<I', d, i + 4)[0]
        if cid == b'fmt ':
            ch = struct.unpack_from('<H', d, i + 10)[0]
        elif cid == b'data':
            data = np.frombuffer(d[i + 8:i + 8 + n], dtype=np.int16)
            break
        i += 8 + n + (n & 1)
    return data.reshape(-1, ch)


def find_loop(x, rate, min_loop_s=2.0, win_s=1.5):
    mono = x.astype(np.float32).mean(axis=1)
    n = len(mono)
    win = int(win_s * rate)
    if n < int((min_loop_s + 2 * win_s + 1) * rate):
        return None
    # 1) busca grossa num sinal decimado (1/16)
    dec = 16
    m = mono[: n - n % dec].reshape(-1, dec).mean(axis=1)
    w = win // dec
    probe = m[-w - int(0.5 * rate / dec): -int(0.5 * rate / dec)]
    pe = len(m) - int(0.5 * rate / dec)          # fim da janela de prova (decimado)
    ps = pe - w
    hay = m[: ps - int(min_loop_s * rate / dec) + w]
    if len(hay) < w * 2 or np.abs(probe).max() < 50:
        return None
    nfft = 1 << int(np.ceil(np.log2(len(hay) + w)))
    corr = np.fft.irfft(np.fft.rfft(hay, nfft) * np.conj(np.fft.rfft(probe, nfft)), nfft)[: len(hay) - w + 1]
    # normalização pela energia de cada janela
    c2 = np.concatenate([[0], np.cumsum(hay.astype(np.float64) ** 2)])
    energy = np.sqrt(np.maximum(c2[w:] - c2[:-w], 1e-9))[: len(corr)]
    score = corr / (energy * np.sqrt((probe.astype(np.float64) ** 2).sum()) + 1e-9)
    q = int(np.argmax(score))
    if score[q] < 0.97:
        return None
    L = (ps - q) * dec
    # 2) refino: L exato em +-dec amostras, pelo erro no trecho final
    seg_end = n - int(0.25 * rate)
    seg = slice(seg_end - win, seg_end)
    best, bestL = None, L
    for dl in range(-2 * dec, 2 * dec + 1):
        LL = L + dl
        a = mono[seg]
        b = mono[seg.start - LL: seg.stop - LL]
        e = float(np.abs(a - b).mean())
        if best is None or e < best:
            best, bestL = e, LL
    L = bestL
    if best > 40:     # erro médio alto demais (em unidades de int16): não é repetição exata
        return None
    # 3) menor S com x[t + L] == x[t] dali em diante
    def start_for(LL):
        diff = np.abs(mono[LL:] - mono[:-LL])
        # S = 1 + última posição "ruim" antes do trecho que repete até o fim
        idx = np.nonzero(diff[: n - LL - int(0.25 * rate)] > 64)[0]
        return int(idx[-1]) + 1 if len(idx) else 0
    S = start_for(L)
    # 4) músicas que repetem uma seção dentro do loop: o período achado pode ser uma fração do
    #    loop de verdade (w1/entrance: 161 s a partir de 213 s, sendo o loop 322 s a partir de
    #    52,5 s). Um múltiplo do período que comece bem mais cedo é o loop verdadeiro; com o
    #    período curto, a música desalinha depois da primeira volta.
    L0, k = L, 2
    while k * L0 < n and k <= 6:
        LL = k * L0
        if n - LL > int(2 * rate):
            # k*L pode errar por algumas amostras: ajusta pelo erro no trecho final
            a = mono[seg]
            LL = min(range(LL - 8, LL + 9), key=lambda c: float(np.abs(a - mono[seg.start - c: seg.stop - c]).mean()))
            SS = start_for(LL)
            if SS + int(1.0 * rate) < S and SS + LL + int(0.5 * rate) < n:
                S, L = SS, LL
        k += 1
    return S, S + L
