/* SPDX-License-Identifier: GPL-3.0-or-later
 * Compara duas variantes PTV1 de um evento (ex.: state 0 e state 1 da música) em janelas de 0,5 s:
 * energia de cada uma e da diferença. Serve para ver onde a versão de outro "state" se separa da
 * primeira (seção nova) e como é a estrutura (escuro/aceso no título).
 * Uso: vorbis_diff a.pta b.pta */
#define STB_VORBIS_NO_PUSHDATA_API
#include "../../_deps/vorbis/stb_vorbis.c"
#include <math.h>

static unsigned char* load(const char* p, long* n) {
    FILE* f = fopen(p, "rb");
    unsigned char* d;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET);
    d = (unsigned char*)malloc((size_t)*n);
    fread(d, 1, (size_t)*n, f); fclose(f);
    return d;
}

int main(int argc, char** argv) {
    long na, nb;
    unsigned char *da, *db;
    stb_vorbis *a, *b;
    int err, ch, rate, win, w = 0;
    static short x[32000 * 2], y[32000 * 2];
    if (argc < 3 || !(da = load(argv[1], &na)) || !(db = load(argv[2], &nb))) return 2;
    a = stb_vorbis_open_memory(da + 32, (int)na - 32, &err, NULL);
    b = stb_vorbis_open_memory(db + 32, (int)nb - 32, &err, NULL);
    if (!a || !b) return 3;
    ch = a->channels; rate = (int)a->sample_rate; win = rate / 2;
    for (;;) {
        int ga = 0, gb = 0, i;
        double ea = 0, eb = 0, ed = 0;
        while (ga < win) { int g = stb_vorbis_get_samples_short_interleaved(a, ch, x + ga * ch, (win - ga) * ch); if (g <= 0) break; ga += g; }
        while (gb < win) { int g = stb_vorbis_get_samples_short_interleaved(b, ch, y + gb * ch, (win - gb) * ch); if (g <= 0) break; gb += g; }
        if (ga <= 0 && gb <= 0) break;
        for (i = ga; i < win; i++) memset(x + i * ch, 0, sizeof(short) * ch);
        for (i = gb; i < win; i++) memset(y + i * ch, 0, sizeof(short) * ch);
        for (i = 0; i < win * ch; i++) { double p = x[i], q = y[i]; ea += p * p; eb += q * q; ed += (p - q) * (p - q); }
        printf("%7.1f s  a %6.0f  b %6.0f  dif %6.0f\n", w * 0.5, sqrt(ea / (win * ch)), sqrt(eb / (win * ch)), sqrt(ed / (win * ch)));
        w++;
    }
    return 0;
}
