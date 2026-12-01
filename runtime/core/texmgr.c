/* SPDX-License-Identifier: GPL-3.0-or-later
 * Gerenciador de páginas de textura: carrega sob demanda (QOI do GameMaker, ver
 * docs/texture_qoi.md) e descarrega a menos usada recentemente quando passa do orçamento.
 * O mesmo esquema vale para o PS3 (256 MB de VRAM) e para PCs com pouca VRAM. */
#include "texmgr.h"
#include "pkg.h"
#include "be.h"
#include "vfs.h"
#include "../platform/platform.h"

typedef struct {
    GfxTex* tex; uint64_t last_use; int64_t bytes;
    int bg_state;            /* carregamento em segundo plano: 0 nada, 1 pedido, 2 pronto (bg_data) */
    uint8_t* bg_data; size_t bg_size;
    /* versão RGBA exata (troca de paleta na GPU): 0 nada, 1 a thread escrevendo, 2 escrita (falta
     * avisar o backend), 3 pronta, -1 falhou */
    GfxTex* ex; int ex_state, ex_pitch, ex_argb; uint8_t* ex_px; int64_t ex_bytes;
    uint64_t retry;          /* sem memória de vídeo: não tenta de novo antes deste frame */
} Slot;

/* páginas usadas nos últimos N frames nunca são descartadas (evita o vai-e-vem) */
#define PROTECT_FRAMES 180

static Slot* g_slots;
static int64_t g_used, g_budget;
static uint64_t g_tick;
static int g_loads, g_evictions;
static int g_dxt, g_dxt_ok;   /* g_dxt_ok: alguma página DXT já subiu (o backend suporta) */

void tex_use_dxt(int on) { g_dxt = on; }

/* ---- carregamento em segundo plano (PS3): ler uma página .dxt do HD leva ~95 ms, e esperar por
 * ela congelava o jogo sempre que algo novo aparecia. Com isso ligado, a página é pedida a uma
 * thread e o sprite fica uns frames sem aparecer (pop-in) até ela chegar. Nos primeiros frames
 * de cada room (atrás da transição/fade) a carga continua na hora, para o cenário não aparecer
 * faltando. As telas de LOADING do jogo (texture_prefetch) também carregam na hora. */
#define LQ 128
static PlatMutex* g_lmtx;
static int g_lq[LQ], g_lqh, g_lqt;
#define XQ 16
static int g_xq[XQ], g_xqh, g_xqt;   /* páginas exatas a decodificar (prioridade sobre as DXT) */
static int qoi_decode_to(const uint8_t* b, size_t size, uint8_t* dst, int pitch, int argb, int w, int h);
static int g_async, g_grace, g_bg_loads, g_force_sync;

static void loader_main(void* arg) {
    (void)arg;
    for (;;) {
        int page = -1;
        int i, ready = 0;
        plat_mutex_lock(g_lmtx);
        for (i = 0; i < g_pkg.ntex; i++) ready += g_slots[i].bg_state == 2;
        if (g_xqh != g_xqt) { page = g_xq[g_xqh]; g_xqh = (g_xqh + 1) % XQ; }
        plat_mutex_unlock(g_lmtx);
        if (page >= 0) {   /* página exata: QOI decodificado direto na memória da textura */
            char path[512];
            size_t n = 0;
            uint8_t* d;
            Slot* s = &g_slots[page];
            int ok = 0;
            snprintf(path, sizeof path, "%s/tex/%03d.qoi", plat_data_dir(), page);
            d = vfs_read_bg(path, &n);
            if (d) ok = qoi_decode_to(d, n, s->ex_px, s->ex_pitch, s->ex_argb, g_pkg.tex[page].w, g_pkg.tex[page].h);
            free(d);
            plat_mutex_lock(g_lmtx);
            s->ex_state = ok ? 2 : -1;
            plat_mutex_unlock(g_lmtx);
            continue;
        }
        plat_mutex_lock(g_lmtx);
        if (ready < 6 && g_lqh != g_lqt) { page = g_lq[g_lqh]; g_lqh = (g_lqh + 1) % LQ; }   /* no máximo 6 páginas lidas esperando na RAM */
        plat_mutex_unlock(g_lmtx);
        if (page < 0) { plat_sleep_us(2000); continue; }
        {
            char path[512];
            size_t n = 0;
            uint8_t* d;
            snprintf(path, sizeof path, "%s/tex/%03d.dxt", plat_data_dir(), page);
            d = vfs_read_bg(path, &n);
            plat_mutex_lock(g_lmtx);
            g_slots[page].bg_data = d;
            g_slots[page].bg_size = n;
            g_slots[page].bg_state = 2;
            plat_mutex_unlock(g_lmtx);
        }
    }
}
void tex_use_async(int on) {
    if (on && !g_lmtx) {
        g_lmtx = plat_mutex_create();
        if (!g_lmtx || !plat_thread_start(loader_main, NULL)) { pt_log("texturas: sem thread de carregamento"); g_lmtx = NULL; return; }
    }
    g_async = on;
    pt_log("texturas: carregamento em segundo plano %s", on ? "ligado" : "desligado");
}
void tex_room_start(void) { g_grace = 30; }

void tex_init(int64_t budget_bytes) {
    g_slots = (Slot*)pt_calloc((size_t)g_pkg.ntex, sizeof(Slot));
    g_budget = budget_bytes;
    pt_log("texturas: orçamento de %d MB para %d páginas", (int)(budget_bytes >> 20), g_pkg.ntex);
}

/* QOI do GameMaker ("fioq"): opcodes do QOI de 2019, mas as diferenças (DIFF_8/16/24) são
 * números em complemento de dois, não deslocados como no QOI original. Interpretadas com
 * deslocamento, pixels transparentes viravam alfa 240 com cor de lixo ("linhas" nos sprites):
 * medido na página 181, 210 mil pixels de alfa intermediário contra 2,6 mil assim. */
uint8_t* qoi_gm_decode(const uint8_t* b, size_t size, int* ow, int* oh) {
    int w, h;
    uint8_t* out;
    if (size < 12 || memcmp(b, "fioq", 4) != 0) return NULL;
    w = b[4] | (b[5] << 8); h = b[6] | (b[7] << 8);
    out = (uint8_t*)pt_malloc((size_t)w * h * 4);
    qoi_decode_to(b, size, out, w * 4, 0, w, h);
    *ow = w; *oh = h;
    return out;
}

/* decodifica em dst (pitch em bytes; argb = 1 grava A,R,G,B como a RSX quer). 0 se o arquivo não
 * for QOI do tamanho esperado. */
static int qoi_decode_to(const uint8_t* b, size_t size, uint8_t* dst, int pitch, int argb, int ew, int eh) {
    int w, h, x = 0;
    uint32_t len;
    const uint8_t *p, *end;
    uint8_t px[4] = { 0, 0, 0, 255 };
    uint8_t index[64][4];
    uint8_t* row;
    int run = 0;
    size_t i, n;
    if (size < 12 || memcmp(b, "fioq", 4) != 0) return 0;
    w = b[4] | (b[5] << 8); h = b[6] | (b[7] << 8);
    if (w != ew || h != eh) return 0;
    len = (uint32_t)b[8] | ((uint32_t)b[9] << 8) | ((uint32_t)b[10] << 16) | ((uint32_t)b[11] << 24);
    p = b + 12; end = p + len;
    if (end > b + size) end = b + size;
    memset(index, 0, sizeof index);
    n = (size_t)w * (size_t)h;
    row = dst;
    for (i = 0; i < n; i++) {
        if (run > 0) run--;
        else if (p < end) {
            int b1 = *p++;
            if ((b1 & 0xC0) == 0x00) memcpy(px, index[b1 & 63], 4);
            else if ((b1 & 0xE0) == 0x40) run = b1 & 0x1F;
            else if ((b1 & 0xE0) == 0x60) { int b2 = *p++; run = (((b1 & 0x1F) << 8) | b2) + 32; }
            else if ((b1 & 0xC0) == 0x80) {
                px[0] = (uint8_t)(px[0] + (((b1 >> 4) & 3) ^ 2) - 2);
                px[1] = (uint8_t)(px[1] + (((b1 >> 2) & 3) ^ 2) - 2);
                px[2] = (uint8_t)(px[2] + ((b1 & 3) ^ 2) - 2);
            } else if ((b1 & 0xE0) == 0xC0) {
                int b2 = *p++;
                px[0] = (uint8_t)(px[0] + ((b1 & 0x1F) ^ 16) - 16);
                px[1] = (uint8_t)(px[1] + ((b2 >> 4) ^ 8) - 8);
                px[2] = (uint8_t)(px[2] + ((b2 & 0x0F) ^ 8) - 8);
            } else if ((b1 & 0xF0) == 0xE0) {
                int b2 = p[0], b3 = p[1]; p += 2;
                px[0] = (uint8_t)(px[0] + ((((b1 & 0x0F) << 1) | (b2 >> 7)) ^ 16) - 16);
                px[1] = (uint8_t)(px[1] + (((b2 & 0x7C) >> 2) ^ 16) - 16);
                px[2] = (uint8_t)(px[2] + ((((b2 & 0x03) << 3) | ((b3 & 0xE0) >> 5)) ^ 16) - 16);
                px[3] = (uint8_t)(px[3] + ((b3 & 0x1F) ^ 16) - 16);
            } else {
                if (b1 & 8) px[0] = *p++;
                if (b1 & 4) px[1] = *p++;
                if (b1 & 2) px[2] = *p++;
                if (b1 & 1) px[3] = *p++;
            }
            memcpy(index[(px[0] ^ px[1] ^ px[2] ^ px[3]) & 63], px, 4);
        }
        if (argb) { uint8_t* d = row + x * 4; d[0] = px[3]; d[1] = px[0]; d[2] = px[1]; d[3] = px[2]; }
        else memcpy(row + x * 4, px, 4);
        if (++x == w) { x = 0; row += pitch; }
    }
    return 1;
}

static int evict_force(void);
static void evict_until(int64_t need) {
    while (g_used + need > g_budget) {
        int i, best = -1;
        uint64_t oldest = (uint64_t)-1;
        for (i = 0; i < g_pkg.ntex; i++)
            if ((g_slots[i].tex || g_slots[i].ex_state == 3) && g_slots[i].ex_state != 1 && g_slots[i].ex_state != 2 &&
                g_slots[i].last_use < oldest && g_slots[i].last_use + PROTECT_FRAMES <= g_tick) {
                oldest = g_slots[i].last_use; best = i;
            }
        if (best < 0) {   /* tudo em uso recente: estoura o orçamento em vez de recarregar todo frame */
            pt_log_once("texover", "texturas: conjunto de trabalho passou do orçamento (%d MB)", (int)((g_used + need) >> 20));
            return;
        }
        if (g_slots[best].tex) { gfx_tex_destroy(g_slots[best].tex); g_used -= g_slots[best].bytes; g_slots[best].tex = NULL; }
        if (g_slots[best].ex_state == 3) {
            gfx_tex_destroy(g_slots[best].ex); g_used -= g_slots[best].ex_bytes;
            g_slots[best].ex = NULL; g_slots[best].ex_state = 0;
        }
        g_evictions++;
    }
}

/* Memória de vídeo acabou (o conjunto em uso passou do orçamento, protegido, e outras coisas
 * também usam a RSX): descarta a menos usada mesmo que recente, menos as deste frame. Antes o
 * orçamento descia de vez (chegava a 70 MB) e as páginas ficavam indo e voltando. 1 = descartou. */
static int evict_force(void) {
    int i, best = -1;
    for (i = 0; i < g_pkg.ntex; i++)
        if (g_slots[i].tex && g_slots[i].last_use < g_tick && (best < 0 || g_slots[i].last_use < g_slots[best].last_use)) best = i;
    if (best < 0) return 0;
    gfx_tex_destroy(g_slots[best].tex); g_used -= g_slots[best].bytes; g_slots[best].tex = NULL;
    g_evictions++;
    return 1;
}

/* sobe um .dxt já lido (libera file); NULL se não for DXT5 ou o backend não suportar */
static GfxTex* upload_dxt(Slot* s, uint8_t* file, size_t size) {
    if (size > 12 && !memcmp(file, "DXT5", 4)) {
        int w = (int)be_u32(file + 4), h = (int)be_u32(file + 8);
        evict_until((int64_t)w * h);
        s->tex = gfx_tex_create_dxt5(w, h, file + 12);
        if (!s->tex && g_dxt_ok) {
            /* Sem memória de vídeo (o backend suporta DXT): antes isso desligava o DXT de vez e o
             * jogo passava a usar páginas RGBA decodificadas na hora, lento para sempre. Agora
             * descarta mais páginas, tenta de novo e, se ainda faltar, baixa o orçamento. */
            int k = 0;
            pt_log_once("vramfull", "texturas: memória de vídeo cheia com %d MB de páginas; descartando as menos usadas", (int)(g_used >> 20));
            while (!s->tex && k++ < 4 && evict_force()) { gfx_reclaim(); s->tex = gfx_tex_create_dxt5(w, h, file + 12); }
        }
        if (s->tex) {
            s->bytes = (int64_t)w * h;
            g_used += s->bytes;
            g_loads++;
            g_dxt_ok = 1;
        } else if (g_dxt_ok) {
            s->retry = g_tick + 60;
        } else {
            pt_log_once("nodxt", "backend sem DXT5: usando QOI");
            g_dxt = 0;
        }
    }
    free(file);
    return s->tex;
}

/* página que a thread já leu e ninguém pegou: sobe para a RSX (libera a RAM). 1 = subiu uma */
static int pump_one(void) {
    uint8_t* d = NULL;
    size_t n = 0;
    int i, pg = -1;
    if (!g_lmtx) return 0;
    plat_mutex_lock(g_lmtx);
    for (i = 0; i < g_pkg.ntex && pg < 0; i++)
        if (g_slots[i].bg_state == 2 && !g_slots[i].tex) { pg = i; d = g_slots[i].bg_data; n = g_slots[i].bg_size; g_slots[i].bg_data = NULL; g_slots[i].bg_state = 0; }
    plat_mutex_unlock(g_lmtx);
    if (pg < 0) return 0;
    if (d && upload_dxt(&g_slots[pg], d, n)) {
        g_bg_loads++;
        g_slots[pg].last_use = g_tick >= PROTECT_FRAMES ? g_tick - PROTECT_FRAMES : 0;   /* primeira a sair se faltar espaço */
    }
    return 1;
}

static GfxTex* tex_load(int page) {
    Slot* s;
    char path[512];
    uint8_t *file, *rgba;
    size_t size;
    int w, h;
    if (page < 0 || page >= g_pkg.ntex) return NULL;
    s = &g_slots[page];
    s->last_use = g_tick;
    if (s->tex) return s->tex;
    if (g_dxt) {   /* DXT5 pronto do texconv: 1 byte por pixel */
        snprintf(path, sizeof path, "%s/tex/%03d.dxt", plat_data_dir(), page);
        file = vfs_read(path, &size);
        if (file && upload_dxt(s, file, size)) return s->tex;
        if (file && g_dxt_ok) return NULL;   /* sem memória de vídeo: RGBA (4x maior) também não caberia */
    }
    snprintf(path, sizeof path, "%s/tex/%03d.qoi", plat_data_dir(), page);
    file = vfs_read(path, &size);
    if (!file) { pt_log_once(path, "textura ausente: %s", path); return NULL; }
    rgba = qoi_gm_decode(file, size, &w, &h);
    free(file);
    if (!rgba) { pt_log_once(path, "textura inválida: %s", path); return NULL; }
    evict_until((int64_t)w * h * 4);
    s->tex = gfx_tex_create(w, h, rgba);
    free(rgba);
    s->bytes = (int64_t)w * h * 4;
    g_used += s->bytes;
    g_loads++;
    return s->tex;
}

/* versão exata escrita pela thread: avisa o backend e libera o DXT da página (1 = pronta) */
static int ex_ready(int page) {
    Slot* s = &g_slots[page];
    int st;
    if (s->ex_state == 3) return 1;
    plat_mutex_lock(g_lmtx);
    st = s->ex_state;
    plat_mutex_unlock(g_lmtx);
    if (st != 2) return 0;
    gfx_tex_mapped_done(s->ex);
    s->ex_state = 3;
    if (s->tex) { gfx_tex_destroy(s->tex); g_used -= s->bytes; s->tex = NULL; s->bytes = 0; }
    return 1;
}

GfxTex* tex_page_exact(int page) {
    Slot* s;
    int w, h;
    if (page < 0 || page >= g_pkg.ntex) return NULL;
    s = &g_slots[page];
    if (s->ex_state == 3 || (s->ex_state == 2 && ex_ready(page))) { s->last_use = g_tick; return s->ex; }
    if (s->ex_state != 0) return NULL;   /* sendo escrita, ou falhou */
    w = (int)g_pkg.tex[page].w; h = (int)g_pkg.tex[page].h;
    s->last_use = g_tick;
    if (g_async && g_lmtx && (g_xqt + 1) % XQ != g_xqh) {
        uint8_t* px;
        int pitch, argb;
        GfxTex* t;
        evict_until((int64_t)w * h * 4);
        t = gfx_tex_create_mapped(w, h, &px, &pitch, &argb);
        if (t) {
            s->ex = t; s->ex_px = px; s->ex_pitch = pitch; s->ex_argb = argb;
            s->ex_bytes = (int64_t)w * h * 4; g_used += s->ex_bytes;
            plat_mutex_lock(g_lmtx);
            s->ex_state = 1;
            g_xq[g_xqt] = page; g_xqt = (g_xqt + 1) % XQ;
            plat_mutex_unlock(g_lmtx);
            return NULL;
        }
    }
    {   /* sem thread: decodifica agora */
        char path[512];
        size_t n;
        uint8_t *file, *rgba;
        int ww, hh;
        snprintf(path, sizeof path, "%s/tex/%03d.qoi", plat_data_dir(), page);
        file = vfs_read(path, &n);
        rgba = file ? qoi_gm_decode(file, n, &ww, &hh) : NULL;
        free(file);
        if (!rgba) { s->ex_state = -1; return NULL; }
        evict_until((int64_t)ww * hh * 4);
        s->ex = gfx_tex_create(ww, hh, rgba);
        free(rgba);
        if (!s->ex) { s->ex_state = -1; return NULL; }
        s->ex_bytes = (int64_t)ww * hh * 4; g_used += s->ex_bytes;
        s->ex_state = 3;
        if (s->tex) { gfx_tex_destroy(s->tex); g_used -= s->bytes; s->tex = NULL; s->bytes = 0; }
        return s->ex;
    }
}

/* página de textura (carrega na primeira vez); cargas lentas vão para o log com o tempo */
GfxTex* tex_page(int page) {
    int64_t t0;
    GfxTex* t;
    Slot* s;
    if (page < 0 || page >= g_pkg.ntex) return NULL;
    s = &g_slots[page];
    if (s->ex_state >= 2 && ex_ready(page)) { s->last_use = g_tick; return s->ex; }
    if (s->tex) { s->last_use = g_tick; return s->tex; }
    if (s->retry > g_tick) return NULL;
    if (g_async && g_dxt && g_lmtx && !g_force_sync) {
        int st;
        uint8_t* d = NULL;
        size_t n = 0;
        plat_mutex_lock(g_lmtx);
        st = s->bg_state;
        if (st == 2) { d = s->bg_data; n = s->bg_size; s->bg_data = NULL; s->bg_state = 0; }
        else if (st == 0 && !g_grace && (g_lqt + 1) % LQ != g_lqh) { g_lq[g_lqt] = page; g_lqt = (g_lqt + 1) % LQ; s->bg_state = st = 1; }
        plat_mutex_unlock(g_lmtx);
        if (st == 2) {
            s->last_use = g_tick;
            if (d && upload_dxt(s, d, n)) { g_bg_loads++; return s->tex; }
            /* leitura falhou: tenta na hora abaixo */
        } else if (st == 1 && !g_grace) {
            return NULL;   /* chegando: este frame sem o sprite */
        } else if (st == 1) {
            /* começo da room: a página já foi pedida (tex_request); espera a thread em vez de ler de
             * novo aqui (ela leu enquanto a room era criada) */
            int64_t t0w = plat_time_us();
            for (;;) {
                plat_mutex_lock(g_lmtx);
                if (s->bg_state == 2) { d = s->bg_data; n = s->bg_size; s->bg_data = NULL; s->bg_state = 0; st = 2; }
                plat_mutex_unlock(g_lmtx);
                if (st == 2 || plat_time_us() - t0w > 3000000) break;
                if (!pump_one()) plat_sleep_us(1000);   /* sobe as que já chegaram (a thread para com 6 na RAM) */
            }
            if (st == 2) {
                s->last_use = g_tick;
                t0w = plat_time_us() - t0w;
                if (t0w > 20000) pt_log("[lento] textura %d: esperou %.0f ms pela thread", page, t0w / 1000.0);
                if (d && upload_dxt(s, d, n)) { g_bg_loads++; return s->tex; }
            }
        }
    }
    t0 = plat_time_us();
    t = tex_load(page);
    t0 = plat_time_us() - t0;
    if (t0 > 20000) pt_log("[lento] textura %d carregada em %.0f ms (%s)", page, t0 / 1000.0, g_dxt ? "dxt" : "qoi");
    return t;
}

/* texture_prefetch do jogo (telas de LOADING, uma página por frame): carrega já, se couber no
 * orçamento descartando só páginas sem uso recente. A página entra como "sem uso recente": se o
 * jogo pré-carregar mais do que cabe, as mais antigas pré-carregadas saem primeiro. */
void tex_request(int page) {
    Slot* s;
    if (!g_async || !g_dxt || !g_lmtx || page < 0 || page >= g_pkg.ntex) return;
    s = &g_slots[page];
    if (s->tex || s->ex_state == 3) { s->last_use = g_tick; return; }
    plat_mutex_lock(g_lmtx);
    if (s->bg_state == 0 && (g_lqt + 1) % LQ != g_lqh) { g_lq[g_lqt] = page; g_lqt = (g_lqt + 1) % LQ; s->bg_state = 1; }
    plat_mutex_unlock(g_lmtx);
}

void tex_prefetch(int page) {
    Slot* s;
    int64_t need;
    if (page < 0 || page >= g_pkg.ntex) return;
    s = &g_slots[page];
    if (s->tex) return;
    /* Com a thread: pede e segue (a tela de LOADING não espera 60-130 ms por página; o começo da
     * próxima room espera só pelas que usar) */
    if (g_async && g_dxt && g_lmtx) { tex_request(page); return; }
    need = (int64_t)g_pkg.tex[page].w * g_pkg.tex[page].h * (g_dxt ? 1 : 4);
    evict_until(need);
    if (g_used + need > g_budget) { pt_log_once("prefetchfull", "texturas: pré-carga parou no orçamento (%d MB)", (int)(g_budget >> 20)); return; }
    g_force_sync = 1;   /* tela de LOADING: é a hora de carregar, não de pedir em segundo plano */
    if (tex_page(page)) s->last_use = g_tick >= PROTECT_FRAMES ? g_tick - PROTECT_FRAMES : 0;
    g_force_sync = 0;
}
/* texture_flush: descarrega a página (o jogo faz isso com os grupos da área anterior) */
void tex_flush(int page) {
    Slot* s;
    if (page < 0 || page >= g_pkg.ntex) return;
    s = &g_slots[page];
    if (s->ex_state == 3) { gfx_tex_destroy(s->ex); s->ex = NULL; s->ex_state = 0; g_used -= s->ex_bytes; }
    /* Preguiçoso: a página fica, marcada como a primeira a sair quando faltar espaço. O jogo
     * descarrega um grupo e às vezes pede as mesmas páginas logo depois (~2 s de recarga). */
    if (s->tex) s->last_use = 0;
}

void tex_frame_end(void) {
    if (g_grace > 0) g_grace--;
    if (g_lmtx) {   /* páginas que chegaram depois de já carregadas na hora: descarta a cópia */
        int i;
        plat_mutex_lock(g_lmtx);
        for (i = 0; i < g_pkg.ntex; i++)
            if (g_slots[i].bg_state == 2 && g_slots[i].tex) { free(g_slots[i].bg_data); g_slots[i].bg_data = NULL; g_slots[i].bg_state = 0; }
        plat_mutex_unlock(g_lmtx);
        if (!g_grace) pump_one();   /* pedida na troca de room e ainda não usada: sobe uma por frame */
    }
    if (g_tick % 600 == 0 && g_tick) {
        int i, n = 0;
        for (i = 0; i < g_pkg.ntex; i++) if (g_slots[i].tex && g_slots[i].last_use == g_tick) n++;
        pt_log("[tex f%llu] %d MB carregados, %d páginas neste frame, %d cargas (%d em segundo plano), %d descartes",
               (unsigned long long)g_tick, (int)(g_used >> 20), n, g_loads, g_bg_loads, g_evictions);
    }
    g_tick++;
}

void tex_stats(int* loaded_mb, int* loads, int* evictions) {
    *loaded_mb = (int)(g_used >> 20); *loads = g_loads; *evictions = g_evictions;
}

void tex_flush_all(void) {
    int i;
    for (i = 0; i < g_pkg.ntex; i++)
        if (g_slots[i].tex) { gfx_tex_destroy(g_slots[i].tex); g_slots[i].tex = NULL; }
    for (i = 0; i < g_pkg.ntex; i++)
        if (g_slots[i].ex_state == 3) { gfx_tex_destroy(g_slots[i].ex); g_slots[i].ex = NULL; g_slots[i].ex_state = 0; }
    g_used = 0;
    for (i = 0; i < g_pkg.ntex; i++) if (g_slots[i].ex_state == 1 || g_slots[i].ex_state == 2) g_used += g_slots[i].ex_bytes;
}
