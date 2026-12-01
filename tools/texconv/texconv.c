/* SPDX-License-Identifier: GPL-3.0-or-later
 * texconv: converte as páginas de textura do pacote (out/pkg/tex/NNN.qoi, QOI do GameMaker)
 * para DXT5/BC3 (out/pkg/tex/NNN.dxt), 4x menor que RGBA8. Usado pelo PS3 (M6).
 *
 * Formato do .dxt: "DXT5" + u32 BE largura + u32 BE altura + blocos BC3 na ordem padrão
 * (16 bytes por bloco 4x4, valores de 16 bits little-endian, como no PC).
 *
 * Encoder: por bloco, eixo principal das cores dos pixels visíveis (alpha > 0) por iteração
 * de potência; extremos projetados; índices pela projeção. Alpha com 8 níveis entre o mínimo
 * e o máximo. Pixels transparentes não influenciam a cor (evita borda escura/colorida).
 *
 * Uso: texconv <pasta tex> [--force]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <dirent.h>
#endif

static unsigned char* read_file(const char* p, size_t* n) {
    FILE* f = fopen(p, "rb");
    unsigned char* b;
    long s;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); s = ftell(f); fseek(f, 0, SEEK_SET);
    b = (unsigned char*)malloc((size_t)s);
    if (fread(b, 1, (size_t)s, f) != (size_t)s) { fclose(f); free(b); return NULL; }
    fclose(f);
    *n = (size_t)s;
    return b;
}

static void be32(unsigned char* p, unsigned v) { p[0] = (unsigned char)(v >> 24); p[1] = (unsigned char)(v >> 16); p[2] = (unsigned char)(v >> 8); p[3] = (unsigned char)v; }

/* QOI do GameMaker (mesma lógica de runtime/core/texmgr.c).
 * Se ck_path != NULL, grava também os pontos de retomada (NNN.qck) usados pela troca de paleta
 * por software do PS3 (runtime/core/softpal.c): o estado do decodificador no começo de cada
 * QCK_ROWS linhas, para o console decodificar só as linhas de um sprite. Formato (big-endian):
 * "QCK1", u32 linhas por ponto, u32 quantidade; por ponto: u32 posição no arquivo, u32 run,
 * px[4], index[64][4] (268 bytes). */
#define QCK_ROWS 32
static unsigned char* qoi_gm_decode(const unsigned char* b, size_t size, int* ow, int* oh, const char* ck_path) {
    FILE* ck = NULL;
    int w, h, run = 0;
    unsigned len;
    const unsigned char *p, *end;
    unsigned char px[4] = { 0, 0, 0, 255 }, index[64][4];
    unsigned char* out;
    size_t i, n;
    if (size < 12 || memcmp(b, "fioq", 4) != 0) return NULL;
    w = b[4] | (b[5] << 8); h = b[6] | (b[7] << 8);
    len = (unsigned)b[8] | ((unsigned)b[9] << 8) | ((unsigned)b[10] << 16) | ((unsigned)b[11] << 24);
    p = b + 12; end = p + len;
    if (end > b + size) end = b + size;
    memset(index, 0, sizeof index);
    n = (size_t)w * (size_t)h;
    out = (unsigned char*)malloc(n * 4);
    if (ck_path && w > 0 && (ck = fopen(ck_path, "wb")) != NULL) {
        unsigned char hd[12];
        memcpy(hd, "QCK1", 4); be32(hd + 4, QCK_ROWS); be32(hd + 8, (unsigned)((h + QCK_ROWS - 1) / QCK_ROWS));
        fwrite(hd, 1, 12, ck);
    }
    for (i = 0; i < n; i++) {
        if (ck && i % ((size_t)w * QCK_ROWS) == 0) {
            unsigned char e[12];
            be32(e, (unsigned)(p - b)); be32(e + 4, (unsigned)run); memcpy(e + 8, px, 4);
            fwrite(e, 1, 12, ck);
            fwrite(index, 1, sizeof index, ck);
        }
        if (run > 0) run--;
        else if (p < end) {
            int b1 = *p++;
            if ((b1 & 0xC0) == 0x00) memcpy(px, index[b1 & 63], 4);
            else if ((b1 & 0xE0) == 0x40) run = b1 & 0x1F;
            else if ((b1 & 0xE0) == 0x60) { int b2 = *p++; run = (((b1 & 0x1F) << 8) | b2) + 32; }
            else if ((b1 & 0xC0) == 0x80) {
                px[0] = (unsigned char)(px[0] + (((b1 >> 4) & 3) ^ 2) - 2);
                px[1] = (unsigned char)(px[1] + (((b1 >> 2) & 3) ^ 2) - 2);
                px[2] = (unsigned char)(px[2] + ((b1 & 3) ^ 2) - 2);
            } else if ((b1 & 0xE0) == 0xC0) {
                int b2 = *p++;
                px[0] = (unsigned char)(px[0] + ((b1 & 0x1F) ^ 16) - 16);
                px[1] = (unsigned char)(px[1] + ((b2 >> 4) ^ 8) - 8);
                px[2] = (unsigned char)(px[2] + ((b2 & 0x0F) ^ 8) - 8);
            } else if ((b1 & 0xF0) == 0xE0) {
                int b2 = p[0], b3 = p[1]; p += 2;
                px[0] = (unsigned char)(px[0] + ((((b1 & 0x0F) << 1) | (b2 >> 7)) ^ 16) - 16);
                px[1] = (unsigned char)(px[1] + (((b2 & 0x7C) >> 2) ^ 16) - 16);
                px[2] = (unsigned char)(px[2] + ((((b2 & 0x03) << 3) | ((b3 & 0xE0) >> 5)) ^ 16) - 16);
                px[3] = (unsigned char)(px[3] + ((b3 & 0x1F) ^ 16) - 16);
            } else {
                if (b1 & 8) px[0] = *p++;
                if (b1 & 4) px[1] = *p++;
                if (b1 & 2) px[2] = *p++;
                if (b1 & 1) px[3] = *p++;
            }
            memcpy(index[(px[0] ^ px[1] ^ px[2] ^ px[3]) & 63], px, 4);
        }
        memcpy(out + i * 4, px, 4);
    }
    if (ck) fclose(ck);
    *ow = w; *oh = h;
    return out;
}

static unsigned short to565(const float* c) {
    int r = (int)(c[0] * 31.0f / 255.0f + 0.5f), g = (int)(c[1] * 63.0f / 255.0f + 0.5f), b = (int)(c[2] * 31.0f / 255.0f + 0.5f);
    if (r < 0) r = 0; if (r > 31) r = 31;
    if (g < 0) g = 0; if (g > 63) g = 63;
    if (b < 0) b = 0; if (b > 31) b = 31;
    return (unsigned short)((r << 11) | (g << 5) | b);
}
static void from565(unsigned short v, float* c) {
    int r = (v >> 11) & 31, g = (v >> 5) & 63, b = v & 31;
    c[0] = (float)((r << 3) | (r >> 2)); c[1] = (float)((g << 2) | (g >> 4)); c[2] = (float)((b << 3) | (b >> 2));
}

static void encode_alpha(const unsigned char blk[16][4], unsigned char* out) {
    int i, mn = 255, mx = 0;
    unsigned long long bits = 0;
    for (i = 0; i < 16; i++) { if (blk[i][3] < mn) mn = blk[i][3]; if (blk[i][3] > mx) mx = blk[i][3]; }
    out[0] = (unsigned char)mx; out[1] = (unsigned char)mn;
    for (i = 0; i < 16; i++) {
        int a = blk[i][3], idx;
        if (mx == mn) idx = 0;
        else {
            /* níveis: 0 = max, 1 = min, 2..7 = interpolados de max para min */
            int t = (int)floor((double)(mx - a) * 7.0 / (mx - mn) + 0.5);   /* 0 (max) .. 7 (min) */
            idx = t == 0 ? 0 : t == 7 ? 1 : t + 1;
        }
        bits |= (unsigned long long)idx << (3 * i);
    }
    for (i = 0; i < 6; i++) out[2 + i] = (unsigned char)(bits >> (8 * i));
}

static void encode_color(const unsigned char blk[16][4], unsigned char* out) {
    float mean[3] = { 0, 0, 0 }, cov[6] = { 0 }, axis[3] = { 1, 1, 1 }, c0[3], c1[3], pal[4][3];
    float tmin = 1e30f, tmax = -1e30f;
    int i, k, n = 0;
    unsigned short e0, e1;
    unsigned bits = 0;
    for (i = 0; i < 16; i++) if (blk[i][3] > 0) { for (k = 0; k < 3; k++) mean[k] += blk[i][k]; n++; }
    if (n == 0) { memset(out, 0, 8); out[0] = 0; return; }   /* bloco todo transparente */
    for (k = 0; k < 3; k++) mean[k] /= n;
    for (i = 0; i < 16; i++) {
        float d[3];
        if (!blk[i][3]) continue;
        for (k = 0; k < 3; k++) d[k] = blk[i][k] - mean[k];
        cov[0] += d[0] * d[0]; cov[1] += d[0] * d[1]; cov[2] += d[0] * d[2];
        cov[3] += d[1] * d[1]; cov[4] += d[1] * d[2]; cov[5] += d[2] * d[2];
    }
    for (k = 0; k < 8; k++) {   /* iteração de potência */
        float x = cov[0] * axis[0] + cov[1] * axis[1] + cov[2] * axis[2];
        float y = cov[1] * axis[0] + cov[3] * axis[1] + cov[4] * axis[2];
        float z = cov[2] * axis[0] + cov[4] * axis[1] + cov[5] * axis[2];
        float m = fmaxf(fabsf(x), fmaxf(fabsf(y), fabsf(z)));
        if (m < 1e-6f) break;
        axis[0] = x / m; axis[1] = y / m; axis[2] = z / m;
    }
    for (i = 0; i < 16; i++) {
        float t;
        if (!blk[i][3]) continue;
        t = (blk[i][0] - mean[0]) * axis[0] + (blk[i][1] - mean[1]) * axis[1] + (blk[i][2] - mean[2]) * axis[2];
        if (t < tmin) tmin = t;
        if (t > tmax) tmax = t;
    }
    {
        float len2 = axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2];
        if (len2 < 1e-12f) len2 = 1;
        for (k = 0; k < 3; k++) { c0[k] = mean[k] + axis[k] * tmax / len2; c1[k] = mean[k] + axis[k] * tmin / len2; }
    }
    e0 = to565(c0); e1 = to565(c1);
    if (e0 < e1) { unsigned short t = e0; e0 = e1; e1 = t; }
    if (e0 == e1) {   /* um só tom: força o modo de 4 cores com todos os índices 0 */
        out[0] = (unsigned char)e0; out[1] = (unsigned char)(e0 >> 8);
        out[2] = (unsigned char)e1; out[3] = (unsigned char)(e1 >> 8);
        out[4] = out[5] = out[6] = out[7] = 0;
        if (e0 == 0) { out[0] = 1; }   /* evita o modo de 3 cores (e0 <= e1) */
        return;
    }
    from565(e0, pal[0]); from565(e1, pal[1]);
    for (k = 0; k < 3; k++) { pal[2][k] = (2 * pal[0][k] + pal[1][k]) / 3; pal[3][k] = (pal[0][k] + 2 * pal[1][k]) / 3; }
    for (i = 0; i < 16; i++) {
        int best = 0, j;
        float bd = 1e30f;
        for (j = 0; j < 4; j++) {
            float dr = blk[i][0] - pal[j][0], dg = blk[i][1] - pal[j][1], db = blk[i][2] - pal[j][2];
            float d = dr * dr * 0.299f + dg * dg * 0.587f + db * db * 0.114f;
            if (d < bd) { bd = d; best = j; }
        }
        bits |= (unsigned)best << (2 * i);
    }
    out[0] = (unsigned char)e0; out[1] = (unsigned char)(e0 >> 8);
    out[2] = (unsigned char)e1; out[3] = (unsigned char)(e1 >> 8);
    out[4] = (unsigned char)bits; out[5] = (unsigned char)(bits >> 8); out[6] = (unsigned char)(bits >> 16); out[7] = (unsigned char)(bits >> 24);
}

static int convert(const char* in, const char* out) {
    size_t n;
    unsigned char* f = read_file(in, &n);
    unsigned char *rgba, *dxt, hdr[12];
    int w, h, bx, by, x, y;
    FILE* o;
    if (!f) return 0;
    {   /* pontos de retomada ao lado: NNN.qck */
        char ckp[1024];
        size_t L = strlen(in);
        snprintf(ckp, sizeof ckp, "%.*s.qck", (int)(L > 4 ? L - 4 : L), in);
        rgba = qoi_gm_decode(f, n, &w, &h, ckp);
    }
    free(f);
    if (!rgba || (w & 3) || (h & 3)) { free(rgba); fprintf(stderr, "%s: tamanho %dx%d não múltiplo de 4\n", in, w, h); return 0; }
    dxt = (unsigned char*)malloc((size_t)(w / 4) * (h / 4) * 16);
    for (by = 0; by < h / 4; by++)
        for (bx = 0; bx < w / 4; bx++) {
            unsigned char blk[16][4];
            unsigned char* d = dxt + ((size_t)by * (w / 4) + bx) * 16;
            for (y = 0; y < 4; y++)
                for (x = 0; x < 4; x++) memcpy(blk[y * 4 + x], rgba + (((size_t)(by * 4 + y) * w) + bx * 4 + x) * 4, 4);
            encode_alpha(blk, d);
            encode_color(blk, d + 8);
        }
    memcpy(hdr, "DXT5", 4);
    hdr[4] = (unsigned char)(w >> 24); hdr[5] = (unsigned char)(w >> 16); hdr[6] = (unsigned char)(w >> 8); hdr[7] = (unsigned char)w;
    hdr[8] = (unsigned char)(h >> 24); hdr[9] = (unsigned char)(h >> 16); hdr[10] = (unsigned char)(h >> 8); hdr[11] = (unsigned char)h;
    o = fopen(out, "wb");
    if (!o) { free(rgba); free(dxt); return 0; }
    fwrite(hdr, 1, 12, o);
    fwrite(dxt, 1, (size_t)(w / 4) * (h / 4) * 16, o);
    fclose(o);
    free(rgba); free(dxt);
    return 1;
}

int main(int argc, char** argv) {
    int i, force = 0, done = 0;
    if (argc < 2) { fprintf(stderr, "uso: texconv <pasta tex> [--force]\n"); return 1; }
    for (i = 2; i < argc; i++) if (!strcmp(argv[i], "--force")) force = 1;
    for (i = 0; i < 4096; i++) {
        char in[1024], out[1024];
        FILE* t;
        snprintf(in, sizeof in, "%s/%03d.qoi", argv[1], i);
        snprintf(out, sizeof out, "%s/%03d.dxt", argv[1], i);
        t = fopen(in, "rb");
        if (!t) { if (i > 0) break; continue; }
        fclose(t);
        if (!force && (t = fopen(out, "rb")) != NULL) { fclose(t); continue; }
        if (convert(in, out)) done++;
        if (done && done % 20 == 0) { printf("%d páginas...\n", done); fflush(stdout); }
    }
    printf("texconv: %d páginas convertidas para DXT5\n", done);
    return 0;
}
