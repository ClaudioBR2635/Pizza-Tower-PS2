/* SPDX-License-Identifier: GPL-3.0-or-later
 * Troca de paleta por software: o que o shd_pal_swapper do jogo faz, para backends sem shaders
 * (PS3, SDL_Renderer). Com o shader ativo, cada frame de sprite desenhado é trocado por uma cópia
 * recolorida na CPU: cada pixel cuja cor está na coluna 0 da paleta vira a cor da mesma linha na
 * coluna "index". As cores vêm das páginas QOI (exatas), não das texturas da GPU (que podem ser
 * DXT, sem cores exatas). O recurso "pattern" do shader (estampas) não é reproduzido.
 *
 * Desempenho: o QOI só pode ser lido em sequência, e tirar um sprite do meio da página exigia
 * decodificar linhas inteiras de 2048 px (30-50 ms no Cell por quadro novo de animação). Por isso,
 * na primeira vez que uma página é usada, ela é decodificada inteira UMA vez e cada região (TPAG)
 * dela é guardada comprimida separadamente ("página por regiões", RPage, formato simples: índice /
 * repetição / RGBA). Depois disso, recolorir um quadro decodifica só os pixels dele (< 1 ms) e
 * acontece na hora, no próprio frame.
 *
 * Threads (PS3, softpal_use_async(1)): montar a RPage de uma página nova (~100-200 ms) e ler uma
 * paleta nova rodam numa thread; enquanto isso o sprite sai com as cores originais (só na primeira
 * vez de cada página). A thread é a dona de g_q e a única que monta/descarta RPages e paletas;
 * instalar e descartar acontece com g_smtx, e a thread principal só lê os caches com g_smtx.
 * A thread lê o zip pelo próprio arquivo aberto (vfs_read_sp): dividir o da thread principal
 * embaralhava as leituras (seek + read de duas threads) e a falha ficava gravada no cache. */
#include <math.h>
#include "softpal.h"
#include "texmgr.h"
#include "vfs.h"
#include "be.h"
#include "../platform/platform.h"

#define QPAGE_CACHE 4      /* só para as paletas (retângulos pequenos) */
#define CK_ROWS 32
#define REGION_CACHE 192
#define REGION_BUDGET (24u << 20)   /* memória de vídeo das regiões recoloridas */
#define PAL_CACHE 16
#define MAX_PAL 128
#define RP_CACHE 40
#define RP_BUDGET (24u << 20)

/* estado do decodificador QOI do GameMaker no começo de um pixel (ver qoi_gm_decode) */
typedef struct { uint32_t off; int run; uint8_t px[4]; uint8_t index[64][4]; } QoiState;
typedef struct {
    int page, w, h, nck;
    uint32_t last, end;
    uint8_t* file;
    QoiState* ck;     /* ck[k] = estado no começo da linha k*CK_ROWS */
    uint8_t* have;
} QPage;
static QPage g_q[QPAGE_CACHE];

typedef struct {
    int palpage, px, y0, y1, idx, npal; uint32_t last;
    uint32_t key[MAX_PAL], val[MAX_PAL];
    uint8_t hs[256];   /* tabela de espalhamento: k+1 da chave, 0 = vazio */
} PalMap;
static PalMap g_pal[PAL_CACHE];

/* página por regiões: para cada TPAG da página (tp[] em ordem crescente), os pixels dela
 * comprimidos em data + off[i] .. off[i+1] */
typedef struct { int page, n; uint32_t last, bytes; int* tp; uint32_t* off; uint8_t* data; } RPage;
static RPage g_rp[RP_CACHE];
static uint32_t g_rp_bytes;

static struct { int tpag, palpage, index, fail; float uv[4]; uint32_t last, bytes; GfxTex* tex; } g_reg[REGION_CACHE];
static uint32_t g_reg_bytes;
static uint32_t g_tick;      /* LRU de g_q (só quem recolore) */
static uint32_t g_ltick;     /* LRU de g_pal/g_rp (com g_smtx) */
static uint32_t g_rtick;     /* LRU de g_reg (só a thread principal) */

#define NREQ 32
typedef struct { int state, tpag, palpage, idx; float uv[4]; uint8_t* rgba; } Req;   /* 0 livre, 1 na fila, 3 em andamento, 2 pronto */
static Req g_req[NREQ];
static PlatMutex* g_smtx;
static int g_async;
static volatile int g_rel;   /* pouca memória: a thread solta os caches na próxima volta */
static int g_on, g_palpage = -1;
static float g_uv[4], g_index, g_texel[2];

static void LK(void) { if (g_smtx) plat_mutex_lock(g_smtx); }
static void UL(void) { if (g_smtx) plat_mutex_unlock(g_smtx); }
static uint8_t* rd(const char* path, size_t* n) { return g_async ? vfs_read_sp(path, n) : vfs_read(path, n); }

void softpal_begin(void) { g_on = 1; }
void softpal_end(void) { g_on = 0; if (gfx_palswap_supported()) gfx_palswap(NULL, NULL, 0); }

/* parâmetros do shd_pal_swapper para a GPU (gfx_palswap): centros de texel da coluna de chaves e
 * da coluna escolhida, centro da 1a linha, altura de uma linha, número de linhas */
int softpal_gpu_params(int* palpage, float* p, float* nrows) {
    float n;
    int idx = (int)(g_index + 0.5f);
    if (!g_on || g_palpage < 0 || g_texel[0] <= 0 || g_texel[1] <= 0) return 0;
    *palpage = g_palpage;
    p[0] = g_uv[0] + 0.5f * g_texel[0];
    p[1] = g_uv[0] + ((float)idx + 0.5f) * g_texel[0];
    p[2] = g_uv[1] + 0.5f * g_texel[1];
    p[3] = g_texel[1];
    n = (float)ceil((g_uv[3] - g_uv[1]) / g_texel[1] - 0.01f);
    if (n < 0) n = 0;
    if (n > 128) n = 128;
    *nrows = n;
    return 1;
}
int softpal_active(void) { return g_on; }
void softpal_set_uvs(float u0, float v0, float u1, float v1) { g_uv[0] = u0; g_uv[1] = v0; g_uv[2] = u1; g_uv[3] = v1; }
void softpal_set_index(float i) { g_index = i; }
void softpal_set_texel(float tx, float ty) { g_texel[0] = tx; g_texel[1] = ty; }
void softpal_set_palette_page(int page) { g_palpage = page; }

static void rpage_free(RPage* r) {
    g_rp_bytes -= r->bytes;
    free(r->tp); free(r->off); free(r->data);
    memset(r, 0, sizeof *r);
}

/* pouca memória: solta as páginas em cache, menos a que está em uso agora (last == g_tick) */
static void qpage_release_now(void) {
    int i;
    for (i = 0; i < QPAGE_CACHE; i++)
        if (g_q[i].file && g_q[i].last != g_tick) {
            free(g_q[i].file); free(g_q[i].ck); free(g_q[i].have);
            memset(&g_q[i], 0, sizeof g_q[i]);
        }
    LK();
    for (i = 0; i < RP_CACHE; i++) if (g_rp[i].data) rpage_free(&g_rp[i]);
    UL();
}

static void qpage_release(void) {
    if (g_async) { g_rel = 1; return; }
    qpage_release_now();
}

/* arquivo QOI comprimido da página (no cache), com espaço para os pontos de retomada */
static QPage* qpage(int page) {
    static int reg;
    int i, slot = 0;
    char path[600];
    size_t n;
    uint32_t len;
    QPage* q;
    if (!reg) { reg = 1; pt_on_low_memory(qpage_release); }
    for (i = 0; i < QPAGE_CACHE; i++)
        if (g_q[i].file && g_q[i].page == page) { g_q[i].last = ++g_tick; return &g_q[i]; }
    for (i = 1; i < QPAGE_CACHE; i++) if (g_q[i].last < g_q[slot].last) slot = i;
    q = &g_q[slot];
    free(q->file); free(q->ck); free(q->have);
    memset(q, 0, sizeof *q);
    snprintf(path, sizeof path, "%s/tex/%03d.qoi", plat_data_dir(), page);
    q->file = rd(path, &n);
    if (!q->file) return NULL;
    if (n < 12 || memcmp(q->file, "fioq", 4) != 0) { free(q->file); q->file = NULL; return NULL; }
    q->w = q->file[4] | (q->file[5] << 8);
    q->h = q->file[6] | (q->file[7] << 8);
    len = (uint32_t)q->file[8] | ((uint32_t)q->file[9] << 8) | ((uint32_t)q->file[10] << 16) | ((uint32_t)q->file[11] << 24);
    q->end = 12 + len <= n ? 12 + len : (uint32_t)n;
    q->nck = (q->h + CK_ROWS - 1) / CK_ROWS;
    q->ck = (QoiState*)pt_calloc((size_t)q->nck, sizeof(QoiState));
    q->have = (uint8_t*)pt_calloc((size_t)q->nck, 1);
    q->ck[0].off = 12;
    q->ck[0].px[3] = 255;
    q->have[0] = 1;
    {   /* pontos de retomada prontos, gerados pelo texconv (NNN.qck): sem eles, a primeira vez de
         * cada página decodifica do topo até o sprite (até ~400 ms no Cell) */
        uint8_t* c;
        size_t cn;
        snprintf(path, sizeof path, "%s/tex/%03d.qck", plat_data_dir(), page);
        c = rd(path, &cn);
        if (c && cn >= 12 && !memcmp(c, "QCK1", 4) && be_u32(c + 4) == CK_ROWS && (int)be_u32(c + 8) == q->nck &&
            cn >= 12 + (size_t)q->nck * 268) {
            for (i = 0; i < q->nck; i++) {
                const uint8_t* e = c + 12 + (size_t)i * 268;
                q->ck[i].off = be_u32(e);
                q->ck[i].run = (int)be_u32(e + 4);
                memcpy(q->ck[i].px, e + 8, 4);
                memcpy(q->ck[i].index, e + 12, 256);
                q->have[i] = 1;
            }
        }
        free(c);
    }
    q->page = page;
    q->last = ++g_tick;
    return q;
}

/* uma linha de w pixels do QOI do GameMaker a partir do estado s (os opcodes de qoi_gm_decode) */
static void qoi_row(const uint8_t* b, uint32_t end, QoiState* s, int w, uint8_t* row, int x0, int x1) {
    int x;
    uint8_t* px = s->px;
    for (x = 0; x < w; x++) {
        if (s->run > 0) s->run--;
        else if (s->off < end) {
            int b1 = b[s->off++];
            if ((b1 & 0xC0) == 0x00) memcpy(px, s->index[b1 & 63], 4);
            else if ((b1 & 0xE0) == 0x40) s->run = b1 & 0x1F;
            else if ((b1 & 0xE0) == 0x60) { int b2 = b[s->off++]; s->run = (((b1 & 0x1F) << 8) | b2) + 32; }
            else if ((b1 & 0xC0) == 0x80) {
                px[0] = (uint8_t)(px[0] + (((b1 >> 4) & 3) ^ 2) - 2);
                px[1] = (uint8_t)(px[1] + (((b1 >> 2) & 3) ^ 2) - 2);
                px[2] = (uint8_t)(px[2] + ((b1 & 3) ^ 2) - 2);
            } else if ((b1 & 0xE0) == 0xC0) {
                int b2 = b[s->off++];
                px[0] = (uint8_t)(px[0] + ((b1 & 0x1F) ^ 16) - 16);
                px[1] = (uint8_t)(px[1] + ((b2 >> 4) ^ 8) - 8);
                px[2] = (uint8_t)(px[2] + ((b2 & 0x0F) ^ 8) - 8);
            } else if ((b1 & 0xF0) == 0xE0) {
                int b2 = b[s->off], b3 = b[s->off + 1];
                s->off += 2;
                px[0] = (uint8_t)(px[0] + ((((b1 & 0x0F) << 1) | (b2 >> 7)) ^ 16) - 16);
                px[1] = (uint8_t)(px[1] + (((b2 & 0x7C) >> 2) ^ 16) - 16);
                px[2] = (uint8_t)(px[2] + ((((b2 & 0x03) << 3) | ((b3 & 0xE0) >> 5)) ^ 16) - 16);
                px[3] = (uint8_t)(px[3] + ((b3 & 0x1F) ^ 16) - 16);
            } else {
                if (b1 & 8) px[0] = b[s->off++];
                if (b1 & 4) px[1] = b[s->off++];
                if (b1 & 2) px[2] = b[s->off++];
                if (b1 & 1) px[3] = b[s->off++];
            }
            memcpy(s->index[(px[0] ^ px[1] ^ px[2] ^ px[3]) & 63], px, 4);
        }
        if (x >= x0 && x < x1) memcpy(row + (size_t)(x - x0) * 4, px, 4);
    }
}

/* Decodifica o retângulo [x0,x1) x [y0,y1) da página em out (RGBA), a partir do ponto de
 * retomada mais próximo acima de y0. */
static void decode_rect(QPage* q, int x0, int y0, int x1, int y1, uint8_t* out) {
    int k = y0 / CK_ROWS, row, ow = x1 - x0;
    static uint8_t dummy[4];
    QoiState s;
    while (k > 0 && !q->have[k]) k--;
    s = q->ck[k];
    for (row = k * CK_ROWS; row < y1; row++) {
        if (row % CK_ROWS == 0 && !q->have[row / CK_ROWS]) { q->ck[row / CK_ROWS] = s; q->have[row / CK_ROWS] = 1; }
        if (row >= y0) qoi_row(q->file, q->end, &s, q->w, out + (size_t)(row - y0) * ow * 4, x0, x1);
        else qoi_row(q->file, q->end, &s, q->w, dummy, 0, 0);
    }
}

static uint32_t rgba32(const uint8_t* p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }
#define HASH6(c) ((((c) >> 24) ^ ((c) >> 16) ^ ((c) >> 8) ^ (c)) & 63)
#define HASH8(c) ((((c) >> 24) * 3 + ((c) >> 16) * 5 + ((c) >> 8) * 7 + (c) * 11) & 255)

/* ---------------------------------------------------------------- páginas por regiões */
/* formato de uma região (pixels em ordem de linha): 0x00-0x3F índice (tabela de 64 cores),
 * 0x40-0x7F repetição de 1-64 do anterior, 0x80 + RGBA. Começa com anterior = 0 e tabela zerada. */
typedef struct { uint8_t* b; uint32_t n, cap, prev; int run, x0, y0, x1, y1; uint32_t idx[64]; } Enc;
static void enc_put(Enc* e, uint8_t c) {
    if (e->n == e->cap) { e->cap = e->cap ? e->cap * 2 : 1024; e->b = (uint8_t*)pt_realloc(e->b, e->cap); }
    e->b[e->n++] = c;
}
static void enc_flush(Enc* e) { if (e->run) { enc_put(e, (uint8_t)(0x40 | (e->run - 1))); e->run = 0; } }
static void enc_px(Enc* e, uint32_t c) {
    int h;
    if (c == e->prev) { if (++e->run == 64) enc_flush(e); return; }
    enc_flush(e);
    h = HASH6(c);
    if (e->idx[h] == c) enc_put(e, (uint8_t)h);
    else {
        e->idx[h] = c;
        enc_put(e, 0x80); enc_put(e, (uint8_t)(c >> 24)); enc_put(e, (uint8_t)(c >> 16)); enc_put(e, (uint8_t)(c >> 8)); enc_put(e, (uint8_t)c);
    }
    e->prev = c;
}
static void rdec(const uint8_t* b, const uint8_t* end, int npx, uint8_t* out) {
    uint32_t prev = 0, idx[64];
    int i = 0;
    memset(idx, 0, sizeof idx);
#define PUT(c) do { uint8_t* d_ = out + (size_t)i * 4; d_[0] = (uint8_t)((c) >> 24); d_[1] = (uint8_t)((c) >> 16); d_[2] = (uint8_t)((c) >> 8); d_[3] = (uint8_t)(c); i++; } while (0)
    while (i < npx && b < end) {
        int op = *b++;
        if (op < 0x40) prev = idx[op];
        else if (op < 0x80) { int r = (op & 63) + 1; while (r-- > 0 && i < npx) PUT(prev); continue; }
        else { prev = ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16) | ((uint32_t)b[2] << 8) | b[3]; b += 4; idx[HASH6(prev)] = prev; }
        PUT(prev);
    }
#undef PUT
    if (i < npx) memset(out + (size_t)i * 4, 0, (size_t)(npx - i) * 4);
}

/* Cache em disco das páginas separadas (plat_cache_dir()/rpNNN.bin): separar uma página leva
 * 0,3-0,7 s no Cell e, enquanto isso, o sprite sai com as cores originais (amarelo). Lida do HD
 * leva ~20 ms. Cabeçalho: "RPG1", tamanho do .qoi da página, número de regiões, total de bytes
 * (dados de outra conversão não batem e a página é refeita). Endianness nativa (cada máquina o seu). */
static void rp_cache_path(char* p, size_t n, int page) {
    const char* d = plat_cache_dir();
    if (!d) { p[0] = 0; return; }
    snprintf(p, n, "%s/rp%03d.bin", d, page);
}
static int rp_cache_load(int page, uint32_t qsize, int cnt, RPage* r) {
    char path[700];
    FILE* f;
    uint32_t h[4];
    int ok = 0;
    rp_cache_path(path, sizeof path, page);
    if (!path[0] || !(f = fopen(path, "rb"))) return 0;
    if (fread(h, 4, 4, f) == 4 && !memcmp(h, "RPG1", 4) && h[1] == qsize && (int)h[2] == cnt && h[3] < (64u << 20)) {
        r->tp = (int*)pt_malloc(sizeof(int) * (size_t)cnt);
        r->off = (uint32_t*)pt_malloc(sizeof(uint32_t) * (size_t)(cnt + 1));
        r->data = (uint8_t*)pt_malloc(h[3] ? h[3] : 1);
        ok = fread(r->tp, sizeof(int), (size_t)cnt, f) == (size_t)cnt &&
             fread(r->off, sizeof(uint32_t), (size_t)cnt + 1, f) == (size_t)cnt + 1 &&
             fread(r->data, 1, h[3], f) == h[3] && r->off[cnt] == h[3];
        if (!ok) { free(r->tp); free(r->off); free(r->data); memset(r, 0, sizeof *r); }
        else { r->page = page; r->n = cnt; r->bytes = h[3] + (uint32_t)cnt * 8; }
    }
    fclose(f);
    return ok;
}
static void rp_cache_save(const RPage* r, uint32_t qsize) {
    char path[700], tmp[720];
    FILE* f;
    uint32_t h[4];
    int ok;
    rp_cache_path(path, sizeof path, r->page);
    if (!path[0]) return;
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    if (!(f = fopen(tmp, "wb"))) return;
    memcpy(h, "RPG1", 4); h[1] = qsize; h[2] = (uint32_t)r->n; h[3] = r->off[r->n];
    ok = fwrite(h, 4, 4, f) == 4 && fwrite(r->tp, sizeof(int), (size_t)r->n, f) == (size_t)r->n &&
         fwrite(r->off, sizeof(uint32_t), (size_t)r->n + 1, f) == (size_t)r->n + 1 &&
         fwrite(r->data, 1, h[3], f) == h[3];
    fclose(f);
    remove(path);
    if (!ok || rename(tmp, path) != 0) remove(tmp);
}

/* decodifica a página inteira uma vez e separa as regiões (só quem recolore chama) */
static int rpage_build(int page, RPage* r) {
    char path[600];
    size_t n;
    uint8_t *file, *row;
    int w, h, i, y, cnt = 0;
    uint32_t end, len, tot = 0;
    Enc* e;
    QoiState s;
    int64_t t0 = plat_time_us();
    memset(r, 0, sizeof *r);
    for (i = 0; i < g_pkg.ntpag; i++) if (g_pkg.tpag[i].page == page && g_pkg.tpag[i].sw && g_pkg.tpag[i].sh) cnt++;
    if (!cnt) return 0;
    snprintf(path, sizeof path, "%s/tex/%03d.qoi", plat_data_dir(), page);
    {   /* já separada antes (HD): só ler */
        long qs = vfs_size(path);
        int ccnt = 0;
        for (i = 0; i < g_pkg.ntpag; i++) {
            const TpagDef* tp = &g_pkg.tpag[i];
            if (tp->page == page && tp->sw && tp->sh && tp->sx + tp->sw <= (int)g_pkg.tex[page].w && tp->sy + tp->sh <= (int)g_pkg.tex[page].h) ccnt++;
        }
        if (qs > 0 && rp_cache_load(page, (uint32_t)qs, ccnt, r)) {
            pt_log("paleta: página %d lida do cache (%u KB) em %.0f ms", page, r->off[r->n] >> 10, (plat_time_us() - t0) / 1000.0);
            return 1;
        }
    }
    file = rd(path, &n);
    if (!file) return 0;
    if (n < 12 || memcmp(file, "fioq", 4) != 0) { free(file); return 0; }
    w = file[4] | (file[5] << 8); h = file[6] | (file[7] << 8);
    len = (uint32_t)file[8] | ((uint32_t)file[9] << 8) | ((uint32_t)file[10] << 16) | ((uint32_t)file[11] << 24);
    end = 12 + len <= n ? 12 + len : (uint32_t)n;
    r->tp = (int*)pt_malloc(sizeof(int) * (size_t)cnt);
    e = (Enc*)pt_calloc((size_t)cnt, sizeof(Enc));
    cnt = 0;
    for (i = 0; i < g_pkg.ntpag; i++) {
        const TpagDef* tp = &g_pkg.tpag[i];
        if (tp->page != page || !tp->sw || !tp->sh || tp->sx + tp->sw > w || tp->sy + tp->sh > h) continue;
        r->tp[cnt] = i;
        e[cnt].x0 = tp->sx; e[cnt].y0 = tp->sy; e[cnt].x1 = tp->sx + tp->sw; e[cnt].y1 = tp->sy + tp->sh;
        cnt++;
    }
    row = (uint8_t*)pt_malloc((size_t)w * 4);
    memset(&s, 0, sizeof s);
    s.off = 12; s.px[3] = 255;
    for (y = 0; y < h; y++) {
        qoi_row(file, end, &s, w, row, 0, w);
        for (i = 0; i < cnt; i++) {
            Enc* E = &e[i];
            int x;
            if (y < E->y0 || y >= E->y1) continue;
            for (x = E->x0; x < E->x1; x++) enc_px(E, rgba32(row + (size_t)x * 4));
        }
    }
    free(row);
    free(file);
    r->off = (uint32_t*)pt_malloc(sizeof(uint32_t) * (size_t)(cnt + 1));
    for (i = 0; i < cnt; i++) { enc_flush(&e[i]); r->off[i] = tot; tot += e[i].n; }
    r->off[cnt] = tot;
    r->data = (uint8_t*)pt_malloc(tot ? tot : 1);
    for (i = 0; i < cnt; i++) { if (e[i].n) memcpy(r->data + r->off[i], e[i].b, e[i].n); free(e[i].b); }
    free(e);
    r->page = page; r->n = cnt;
    r->bytes = tot + (uint32_t)cnt * 8;
    pt_log("paleta: página %d separada em %d regiões (%u KB) em %.0f ms", page, cnt, tot >> 10, (plat_time_us() - t0) / 1000.0);
    rp_cache_save(r, (uint32_t)n);
    return 1;
}

/* RPage em cache (com g_smtx) ou NULL */
static RPage* rpage_find(int page) {
    int i;
    for (i = 0; i < RP_CACHE; i++) if (g_rp[i].data && g_rp[i].page == page) { g_rp[i].last = ++g_ltick; return &g_rp[i]; }
    return NULL;
}
/* RPage da página, montando se preciso (só quem recolore) */
static RPage* rpage_get(int page) {
    RPage nr, *r;
    int i, slot;
    LK(); r = rpage_find(page); UL();
    if (r) return r;
    if (!rpage_build(page, &nr)) return NULL;
    LK();
    for (;;) {   /* abre espaço: descarta as menos usadas */
        int free_slot = -1;
        slot = -1;
        for (i = 0; i < RP_CACHE; i++) {
            if (!g_rp[i].data) { if (free_slot < 0) free_slot = i; continue; }
            if (slot < 0 || g_rp[i].last < g_rp[slot].last) slot = i;
        }
        if (free_slot >= 0 && g_rp_bytes + nr.bytes <= RP_BUDGET) { slot = free_slot; break; }
        if (slot < 0) { slot = free_slot; break; }
        rpage_free(&g_rp[slot]);
    }
    g_rp[slot] = nr;
    g_rp[slot].last = ++g_ltick;
    g_rp_bytes += nr.bytes;
    r = &g_rp[slot];
    UL();
    return r;
}
/* pixels da região i (índice da TPAG) a partir da RPage; 0 se a TPAG não está nela */
static int rpage_region(const RPage* r, int tpag, uint8_t* out) {
    const TpagDef* tp = &g_pkg.tpag[tpag];
    int lo = 0, hi = r->n - 1;
    while (lo <= hi) {
        int m = (lo + hi) >> 1;
        if (r->tp[m] == tpag) {
            rdec(r->data + r->off[m], r->data + r->off[m + 1], (int)tp->sw * tp->sh, out);
            return 1;
        }
        if (r->tp[m] < tpag) lo = m + 1; else hi = m - 1;
    }
    return 0;
}

/* ---------------------------------------------------------------- paletas */
static int pal_coords(int palpage, const float* puv, int idx, int* px, int* y0, int* y1) {
    int w = (int)g_pkg.tex[palpage].w, h = (int)g_pkg.tex[palpage].h;
    *px = (int)(puv[0] * w); *y0 = (int)(puv[1] * h); *y1 = (int)(puv[3] * h);
    if (*y1 > h) *y1 = h;
    if (*px < 0 || *px + idx >= w || *y1 <= *y0 || *y0 < 0) return 0;
    if (*y1 - *y0 > MAX_PAL) *y1 = *y0 + MAX_PAL;
    return 1;
}
/* paleta em cache (com g_smtx) ou NULL */
static PalMap* pal_find(int palpage, const float* puv, int idx) {
    int px, y0, y1, i;
    if (palpage < 0 || palpage >= g_pkg.ntex || !pal_coords(palpage, puv, idx, &px, &y0, &y1)) return NULL;
    for (i = 0; i < PAL_CACHE; i++)
        if (g_pal[i].npal && g_pal[i].palpage == palpage && g_pal[i].px == px && g_pal[i].y0 == y0 &&
            g_pal[i].y1 == y1 && g_pal[i].idx == idx) { g_pal[i].last = ++g_ltick; return &g_pal[i]; }
    return NULL;
}
/* paleta: coluna px (chaves) e coluna px+idx (destino), uma linha por cor (só quem recolore) */
static const PalMap* palette(int palpage, const float* puv, int idx) {
    static PalMap m;
    PalMap* f;
    QPage* q;
    int px, y0, y1, i, y, slot = 0, cw;
    uint8_t* buf;
    LK(); f = pal_find(palpage, puv, idx); UL();
    if (f) return f;
    if (palpage < 0 || palpage >= g_pkg.ntex || !pal_coords(palpage, puv, idx, &px, &y0, &y1)) return NULL;
    q = qpage(palpage);
    if (!q) return NULL;
    cw = idx + 1;
    buf = (uint8_t*)pt_malloc((size_t)(y1 - y0) * cw * 4);
    decode_rect(q, px, y0, px + cw, y1, buf);
    memset(&m, 0, sizeof m);
    for (y = 0; y < y1 - y0; y++) {
        uint32_t k = rgba32(buf + ((size_t)y * cw) * 4);
        int hh = HASH8(k);
        m.key[m.npal] = k;
        m.val[m.npal] = rgba32(buf + ((size_t)y * cw + idx) * 4);
        while (m.hs[hh] && m.key[m.hs[hh] - 1] != k) hh = (hh + 1) & 255;   /* chave repetida: vale a 1a */
        if (!m.hs[hh]) m.hs[hh] = (uint8_t)(m.npal + 1);
        m.npal++;
    }
    free(buf);
    m.palpage = palpage; m.px = px; m.y0 = y0; m.y1 = y1; m.idx = idx;
    LK();
    for (i = 1; i < PAL_CACHE; i++) if (g_pal[i].last < g_pal[slot].last) slot = i;
    g_pal[slot] = m;
    g_pal[slot].last = ++g_ltick;
    f = &g_pal[slot];
    UL();
    return f;
}

static void recolor(const PalMap* pal, uint8_t* out, int npx) {
    int n;
    uint32_t lastc = 0, lastv = 0;
    int have = 0;
    for (n = 0; n < npx; n++) {
        uint8_t* d = out + (size_t)n * 4;
        uint32_t c, v;
        int hh, k;
        if (!d[3]) continue;
        c = rgba32(d);
        if (have && c == lastc) v = lastv;
        else {
            v = c;
            for (hh = HASH8(c); (k = pal->hs[hh]) != 0; hh = (hh + 1) & 255)
                if (pal->key[k - 1] == c) { v = pal->val[k - 1]; break; }
            lastc = c; lastv = v; have = 1;
        }
        if (v != c) { d[0] = (uint8_t)(v >> 24); d[1] = (uint8_t)(v >> 16); d[2] = (uint8_t)(v >> 8); d[3] = (uint8_t)v; }
    }
}

/* recolore a região da TPAG (RGBA, malloc); NULL se não der (só quem recolore) */
static uint8_t* region_rgba(int tpag_index, int palpage, const float* puv, int idx) {
    const TpagDef* tp = &g_pkg.tpag[tpag_index];
    const PalMap* pal;
    RPage* r;
    uint8_t* out;
    int sw = tp->sw, sh = tp->sh;
    pal = palette(palpage, puv, idx);
    if (!pal || !sw || !sh) return NULL;
    out = (uint8_t*)pt_malloc((size_t)sw * sh * 4);
    r = rpage_get(tp->page);
    if (!r || !rpage_region(r, tpag_index, out)) {   /* fora da página: pelo caminho antigo */
        QPage* q = qpage(tp->page);
        if (!q || tp->sx + sw > q->w || tp->sy + sh > q->h) { free(out); return NULL; }
        decode_rect(q, tp->sx, tp->sy, tp->sx + sw, tp->sy + sh, out);
    }
    recolor(pal, out, sw * sh);
    return out;
}

/* caminho rápido da thread principal: só com a RPage e a paleta já em cache (NULL se faltar) */
static uint8_t* region_fast(int tpag_index, int palpage, const float* puv, int idx) {
    const TpagDef* tp = &g_pkg.tpag[tpag_index];
    uint8_t* out;
    PalMap* pal;
    RPage* r;
    int ok = 0;
    if (!tp->sw || !tp->sh) return NULL;
    out = (uint8_t*)pt_malloc((size_t)tp->sw * tp->sh * 4);
    LK();
    pal = pal_find(palpage, puv, idx);
    r = pal ? rpage_find(tp->page) : NULL;
    if (r && rpage_region(r, tpag_index, out)) { recolor(pal, out, tp->sw * tp->sh); ok = 1; }
    UL();
    if (!ok) { free(out); return NULL; }
    return out;
}

/* guarda no cache de regiões (out NULL = região que não dá para recolorir: lembra para não tentar de novo) */
static GfxTex* region_insert(int tpag_index, int palpage, int idx, const float* puv, const uint8_t* out) {
    const TpagDef* tp = &g_pkg.tpag[tpag_index];
    int i, slot = 0;
    uint32_t need = (uint32_t)tp->sw * tp->sh * 4;
    /* Orçamento em bytes, não só em número: a tela de ranking recolore quadros de 758x474 (1,4 MB
     * cada); 192 deles passavam de 250 MB e a memória de vídeo acabava (aí nem as páginas do
     * cenário cabiam mais). Descarta as menos usadas até caber. */
    for (;;) {
        int lru = -1;
        if (g_reg_bytes + need <= REGION_BUDGET) break;
        for (i = 0; i < REGION_CACHE; i++) if (g_reg[i].tex && (lru < 0 || g_reg[i].last < g_reg[lru].last)) lru = i;
        if (lru < 0) break;
        gfx_tex_destroy(g_reg[lru].tex); g_reg[lru].tex = NULL; g_reg[lru].fail = 0;
        g_reg_bytes -= g_reg[lru].bytes; g_reg[lru].bytes = 0;
    }
    for (i = 1; i < REGION_CACHE; i++) if (g_reg[i].last < g_reg[slot].last) slot = i;
    if (g_reg[slot].tex) { gfx_tex_destroy(g_reg[slot].tex); g_reg_bytes -= g_reg[slot].bytes; }
    g_reg[slot].tex = out ? gfx_tex_create(tp->sw, tp->sh, out) : NULL;
    g_reg[slot].bytes = g_reg[slot].tex ? need : 0;
    g_reg_bytes += g_reg[slot].bytes;
    g_reg[slot].fail = !out;   /* sem memória de vídeo agora não é "impossível": tenta de novo depois */
    g_reg[slot].tpag = tpag_index; g_reg[slot].palpage = palpage; g_reg[slot].index = idx;
    memcpy(g_reg[slot].uv, puv, sizeof g_reg[slot].uv);
    g_reg[slot].last = ++g_rtick;
    return g_reg[slot].tex;
}

/* Ociosa, a thread prepara as outras páginas do grupo de textura da última pedida (o Peppino está
 * espalhado por ~15 páginas do mesmo grupo): assim um movimento novo já sai com as cores certas.
 * Só enquanto cabe no orçamento (não descarta nada) e com uma pausa entre páginas. */
static int g_last_group = -1;
static uint8_t* g_rp_fail;
static int prefetch_one(void) {
    int i, pg = -1;
    if (g_last_group < 0 || !g_rp_fail) return 0;
    LK();
    if (g_rp_bytes + (2u << 20) <= RP_BUDGET)
        for (i = 0; i < g_pkg.ntex && pg < 0; i++)
            if ((int)g_pkg.tex[i].group == g_last_group && !g_rp_fail[i] && !rpage_find(i)) pg = i;
    UL();
    if (pg < 0) return 0;
    if (!rpage_get(pg)) g_rp_fail[pg] = 1;
    return 1;
}

/* thread que recolore: pega pedidos da fila, devolve RGBA pronto */
static void softpal_worker(void* ud) {
    (void)ud;
    g_rp_fail = (uint8_t*)pt_calloc((size_t)g_pkg.ntex, 1);
    for (;;) {
        Req* r = NULL;
        Req job;
        int i;
        uint8_t* out;
        plat_mutex_lock(g_smtx);
        for (i = 0; i < NREQ; i++) if (g_req[i].state == 1) { r = &g_req[i]; r->state = 3; job = *r; break; }
        plat_mutex_unlock(g_smtx);
        if (g_rel) { g_rel = 0; g_tick++; qpage_release_now(); g_last_group = -1; }   /* pouca memória: sem pré-preparo */
        if (!r) {
            if (prefetch_one()) plat_sleep_us(30000);
            else plat_sleep_us(2000);
            continue;
        }
        if (job.tpag >= 0 && job.tpag < g_pkg.ntpag) g_last_group = (int)g_pkg.tex[g_pkg.tpag[job.tpag].page].group;
        out = region_rgba(job.tpag, job.palpage, job.uv, job.idx);
        plat_mutex_lock(g_smtx);
        r->rgba = out;
        r->state = 2;
        plat_mutex_unlock(g_smtx);
    }
}

void softpal_use_async(int on) {
    if (on && !g_smtx) {
        g_smtx = plat_mutex_create();
        if (!g_smtx || !plat_thread_start(softpal_worker, NULL)) { pt_log("paleta: sem thread; recoloração na hora"); g_smtx = NULL; return; }
    }
    g_async = on && g_smtx;
    pt_log("paleta por software: páginas novas preparadas em segundo plano %s", g_async ? "ligado" : "desligado");
}

/* modo assíncrono: recolhe o que a thread terminou e pede a região; NULL = ainda não está pronta
 * (desenha o original). Tudo que fica pronto vai para o cache, mesmo que aquele quadro de animação
 * já tenha passado: antes, resultados não recolhidos ocupavam a fila para sempre e, com ela cheia,
 * nada mais era pedido (o Peppino ficava com as cores originais o tempo todo). */
static GfxTex* region_async(int tpag_index, int idx) {
    static Req got[NREQ];
    int i, fr = -1, ng = 0, pend = 0;
    GfxTex* hit = NULL;
    int found = 0;
    plat_mutex_lock(g_smtx);
    for (i = 0; i < NREQ; i++) if (g_req[i].state == 2) { got[ng++] = g_req[i]; g_req[i].rgba = NULL; g_req[i].state = 0; }
    plat_mutex_unlock(g_smtx);
    for (i = 0; i < ng; i++) {
        GfxTex* t = region_insert(got[i].tpag, got[i].palpage, got[i].idx, got[i].uv, got[i].rgba);
        if (got[i].tpag == tpag_index && got[i].palpage == g_palpage && got[i].idx == idx && !memcmp(got[i].uv, g_uv, sizeof g_uv)) { hit = t; found = 1; }
        free(got[i].rgba);
    }
    if (found) return hit;
    plat_mutex_lock(g_smtx);
    for (i = 0; i < NREQ; i++) {
        Req* r = &g_req[i];
        if (!r->state) { if (fr < 0) fr = i; continue; }
        if (r->tpag == tpag_index && r->palpage == g_palpage && r->idx == idx && !memcmp(r->uv, g_uv, sizeof g_uv)) pend = 1;
    }
    if (!pend && fr >= 0) {
        Req* r = &g_req[fr];
        r->tpag = tpag_index; r->palpage = g_palpage; r->idx = idx;
        memcpy(r->uv, g_uv, sizeof g_uv);
        r->rgba = NULL;
        r->state = 1;
    }
    plat_mutex_unlock(g_smtx);
    return NULL;
}

GfxTex* softpal_region(int tpag_index) {
    const TpagDef* tp = &g_pkg.tpag[tpag_index];
    int i, idx = (int)(g_index + 0.5f);
    uint8_t* out;
    GfxTex* t;
    int64_t t0;
    if (!g_on || g_palpage < 0) return NULL;
    for (i = 0; i < REGION_CACHE; i++)
        if ((g_reg[i].tex || g_reg[i].fail) && g_reg[i].tpag == tpag_index && g_reg[i].palpage == g_palpage && g_reg[i].index == idx &&
            !memcmp(g_reg[i].uv, g_uv, sizeof g_uv)) { g_reg[i].last = ++g_rtick; return g_reg[i].tex; }
    t0 = plat_time_us();
    if (g_async) {   /* página já separada: na hora; senão a thread prepara e o sprite sai sem troca */
        out = region_fast(tpag_index, g_palpage, g_uv, idx);
        if (!out) return region_async(tpag_index, idx);
    } else out = region_rgba(tpag_index, g_palpage, g_uv, idx);
    t = region_insert(tpag_index, g_palpage, idx, g_uv, out);
    free(out);
    t0 = plat_time_us() - t0;
    if (t0 > 10000) pt_log("[lento] paleta por software: sprite %dx%d da página %d em %.0f ms", tp->sw, tp->sh, tp->page, t0 / 1000.0);
    return t;
}

void softpal_flush_regions(void) {
    int i;
    for (i = 0; i < REGION_CACHE; i++) {
        if (g_reg[i].tex) gfx_tex_destroy(g_reg[i].tex);
        g_reg[i].tex = NULL; g_reg[i].fail = 0; g_reg[i].bytes = 0; g_reg[i].tpag = -1;
    }
    g_reg_bytes = 0;
}
