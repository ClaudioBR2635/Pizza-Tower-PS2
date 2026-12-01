/* SPDX-License-Identifier: GPL-3.0-or-later
 * Descompressor deflate (RFC 1951) para as entradas comprimidas do .zip dos dados
 * (texturas .dxt, pontos .qck, game.ptp, fontes...). Feito para ser rápido no PPU do PS3:
 * buffer de bits de 64 bits, tabela de consulta de 10 bits para os códigos de Huffman (os mais
 * longos, raros, vão pelo caminho canônico) e cópia com memcpy quando a distância permite. */
#include "vfs.h"
#include <string.h>

#define FAST 10
#define FMASK ((1u << FAST) - 1)

typedef struct {
    uint16_t fast[1 << FAST];   /* (símbolo << 4) | tamanho; 0 = código mais longo que FAST */
    short count[16];
    short sym[320];
} Huff;

typedef struct {
    const uint8_t* src;
    size_t slen, spos;
    uint64_t bb;
    int bc, over;
    uint8_t* dst;
    size_t dlen, dpos;
} Inf;

static void refill(Inf* s) {
    while (s->bc <= 56) {
        uint64_t b = 0;
        if (s->spos < s->slen) b = s->src[s->spos++];
        else s->over++;   /* passou do fim: completa com zeros (erro só se esses bits forem usados) */
        s->bb |= b << s->bc;
        s->bc += 8;
    }
}
static unsigned bits(Inf* s, int n) {
    unsigned v;
    if (n == 0) return 0;
    if (s->bc < n) refill(s);
    v = (unsigned)(s->bb & ((1u << n) - 1));
    s->bb >>= n;
    s->bc -= n;
    return v;
}

static int build(Huff* h, const uint8_t* len, int n) {
    short offs[16];
    int code = 0, i, l;
    int next[16];
    memset(h->count, 0, sizeof h->count);
    memset(h->fast, 0, sizeof h->fast);
    for (i = 0; i < n; i++) h->count[len[i]]++;
    h->count[0] = 0;
    offs[1] = 0;
    for (l = 1; l < 15; l++) offs[l + 1] = (short)(offs[l] + h->count[l]);
    for (i = 0; i < n; i++) if (len[i]) h->sym[offs[len[i]]++] = (short)i;
    /* códigos canônicos; deflate guarda os bits do código do mais significativo para o menos,
     * lidos um a um a partir do bit menos significativo do fluxo: a tabela usa o código invertido */
    for (l = 1; l < 16; l++) { next[l] = code; code = (code + h->count[l]) << 1; }
    for (i = 0; i < n; i++) {
        int L = len[i], c, r = 0, k;
        if (!L) continue;
        c = next[L]++;
        if (L > FAST) continue;
        for (k = 0; k < L; k++) r |= ((c >> k) & 1) << (L - 1 - k);
        for (k = r; k < (1 << FAST); k += 1 << L) h->fast[k] = (uint16_t)((i << 4) | L);
    }
    return 0;
}

static int decode(Inf* s, const Huff* h) {
    unsigned e;
    int code = 0, first = 0, index = 0, l;
    if (s->bc < 16) refill(s);
    e = h->fast[s->bb & FMASK];
    if (e) { s->bb >>= e & 15; s->bc -= (int)(e & 15); return (int)(e >> 4); }
    for (l = 1; l < 16; l++) {   /* caminho canônico (códigos > FAST bits) */
        int count = h->count[l];
        code |= (int)(s->bb & 1);
        s->bb >>= 1; s->bc--;
        if (code - count < first) return h->sym[index + (code - first)];
        index += count;
        first = (first + count) << 1;
        code <<= 1;
    }
    return -1;
}

static const short k_lbase[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
static const uint8_t k_lext[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
static const short k_dbase[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
static const uint8_t k_dext[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };

static int codes(Inf* s, const Huff* lc, const Huff* dc) {
    for (;;) {
        int sym = decode(s, lc);
        if (sym < 0 || s->over > 8) return -1;
        if (sym < 256) {
            if (s->dpos >= s->dlen) return -1;
            s->dst[s->dpos++] = (uint8_t)sym;
        } else if (sym == 256) {
            return 0;
        } else {
            size_t len, dist;
            sym -= 257;
            if (sym >= 29) return -1;
            len = (size_t)k_lbase[sym] + bits(s, k_lext[sym]);
            sym = decode(s, dc);
            if (sym < 0 || sym >= 30) return -1;
            dist = (size_t)k_dbase[sym] + bits(s, k_dext[sym]);
            if (dist > s->dpos || s->dpos + len > s->dlen) return -1;
            if (dist >= len) memcpy(s->dst + s->dpos, s->dst + s->dpos - dist, len);
            else { uint8_t* d = s->dst + s->dpos; const uint8_t* f = d - dist; size_t k; for (k = 0; k < len; k++) d[k] = f[k]; }
            s->dpos += len;
        }
    }
}

long vfs_inflate(const uint8_t* src, size_t slen, uint8_t* dst, size_t dlen) {
    static const uint8_t order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
    Inf s;
    Huff lc, dc, cc;   /* ~2,7 KB cada, na pilha: a thread de fundo e a principal podem descomprimir juntas */
    uint8_t len[320];
    int last;
    memset(&s, 0, sizeof s);
    s.src = src; s.slen = slen; s.dst = dst; s.dlen = dlen;
    do {
        int type;
        last = (int)bits(&s, 1);
        type = (int)bits(&s, 2);
        if (type == 0) {   /* bloco sem compressão: volta ao limite de byte */
            unsigned n, nn;
            int drop = s.bc & 7;
            s.bb >>= drop; s.bc -= drop;
            n = bits(&s, 16); nn = bits(&s, 16);
            if ((n ^ 0xFFFF) != nn) return -1;
            /* os bytes inteiros que ainda estão no buffer de bits vêm primeiro */
            while (n && s.bc >= 8) { if (s.dpos >= dlen) return -1; dst[s.dpos++] = (uint8_t)bits(&s, 8); n--; }
            if (s.spos + n > slen || s.dpos + n > dlen) return -1;
            memcpy(dst + s.dpos, src + s.spos, n);
            s.spos += n; s.dpos += n;
        } else if (type == 1) {   /* códigos fixos */
            int i;
            for (i = 0; i < 144; i++) len[i] = 8;
            for (; i < 256; i++) len[i] = 9;
            for (; i < 280; i++) len[i] = 7;
            for (; i < 288; i++) len[i] = 8;
            build(&lc, len, 288);
            for (i = 0; i < 30; i++) len[i] = 5;
            build(&dc, len, 30);
            if (codes(&s, &lc, &dc)) return -1;
        } else if (type == 2) {   /* códigos dinâmicos */
            int nlen = (int)bits(&s, 5) + 257, ndist = (int)bits(&s, 5) + 1, ncode = (int)bits(&s, 4) + 4, i;
            if (nlen > 286 || ndist > 30) return -1;
            memset(len, 0, sizeof len);
            for (i = 0; i < ncode; i++) len[order[i]] = (uint8_t)bits(&s, 3);
            build(&cc, len, 19);
            for (i = 0; i < nlen + ndist;) {
                int sym = decode(&s, &cc), rep, v = 0;
                if (sym < 0) return -1;
                if (sym < 16) { len[i++] = (uint8_t)sym; continue; }
                if (sym == 16) { if (!i) return -1; v = len[i - 1]; rep = 3 + (int)bits(&s, 2); }
                else if (sym == 17) rep = 3 + (int)bits(&s, 3);
                else rep = 11 + (int)bits(&s, 7);
                if (i + rep > nlen + ndist) return -1;
                while (rep--) len[i++] = (uint8_t)v;
            }
            memset(len + nlen + ndist, 0, sizeof len - (size_t)(nlen + ndist));
            build(&lc, len, nlen);
            build(&dc, len + nlen, ndist);
            if (codes(&s, &lc, &dc)) return -1;
        } else return -1;
        if (s.over > 8) return -1;
    } while (!last);
    return (long)s.dpos;
}
