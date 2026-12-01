/* SPDX-License-Identifier: GPL-3.0-or-later
 * Teste do PTV1: o seek do stb_vorbis cai exatamente na mesma amostra que a decodificação
 * sequencial (o mixer depende disso nos loops e nas trocas de variante).
 * Uso: vorbis_seek_test arquivo.pta */
#define STB_VORBIS_NO_PUSHDATA_API
#include "../../_deps/vorbis/stb_vorbis.c"

static unsigned be32(const unsigned char* p) { return ((unsigned)p[0] << 24) | (p[1] << 16) | (p[2] << 8) | p[3]; }

int main(int argc, char** argv) {
    FILE* f;
    long n;
    unsigned char* d;
    stb_vorbis *a, *b;
    unsigned frames, ls, targets[4];
    int ch, err, t, bad = 0;
    static short x[2048], y[2048];
    if (argc < 2 || !(f = fopen(argv[1], "rb"))) return 2;
    fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
    d = (unsigned char*)malloc((size_t)n);
    fread(d, 1, (size_t)n, f); fclose(f);
    if (memcmp(d, "PTV1", 4)) { printf("não é PTV1\n"); return 2; }
    ch = (d[8] << 8) | d[9]; frames = be32(d + 12); ls = be32(d + 16);
    a = stb_vorbis_open_memory(d + 32, (int)n - 32, &err, NULL);
    printf("canais %d, quadros %u (stream %u), loop %u\n", ch, frames, stb_vorbis_stream_length_in_samples(a), ls);
    targets[0] = 1024 * 37; targets[1] = (ls / 1024) * 1024; targets[2] = (frames / 2048) * 1024; targets[3] = ((frames - 5000) / 1024) * 1024;
    for (t = 0; t < 4; t++) {
        unsigned pos = 0;
        int i, k;
        b = stb_vorbis_open_memory(d + 32, (int)n - 32, &err, NULL);
        stb_vorbis_seek_start(a);
        while (pos + 1024 <= targets[t]) {   /* sequencial até o alvo */
            int got = 0;
            while (got < 1024) { int g = stb_vorbis_get_samples_short_interleaved(a, ch, x + got * ch, (1024 - got) * ch); if (g <= 0) break; got += g; }
            pos += 1024;
        }
        k = 0;
        while (k < 1024) { int g = stb_vorbis_get_samples_short_interleaved(a, ch, x + k * ch, (1024 - k) * ch); if (g <= 0) break; k += g; }
        stb_vorbis_seek(b, targets[t]);
        i = 0;
        while (i < 1024) { int g = stb_vorbis_get_samples_short_interleaved(b, ch, y + i * ch, (1024 - i) * ch); if (g <= 0) break; i += g; }
        {
            int diff = 0, j;
            for (j = 0; j < 1024 * ch; j++) if (abs(x[j] - y[j]) > 1) diff++;
            printf("alvo %u: %s (%d amostras diferentes)\n", targets[t], diff ? "DIFERENTE" : "ok", diff);
            bad |= diff != 0;
        }
        stb_vorbis_close(b);
    }
    return bad;
}
