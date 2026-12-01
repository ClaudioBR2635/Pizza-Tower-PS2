/* SPDX-License-Identifier: GPL-3.0-or-later
 * Mini-engine de áudio (substitui o FMOD onde ele não existe, ou seja, no PS3).
 * Toca os eventos pré-renderizados pelo conversor (tools/audioconv): out/pkg/audio/index.tsv +
 * NNNN.pta (IMA-ADPCM 32 kHz, introdução + região de loop). Implementa a interface aud_* da
 * plataforma; a saída (48 kHz estéreo s16) vem de plat_audio_open (SDL no PC, libaudio no PS3).
 *
 * Aproximações (docs/audio.md): parâmetros não trocam de variante (só "musicmuffle" vira
 * passa-baixa e "pillarfade" abaixa o volume); 3D medido no FMOD original (atenuação
 * quadrática de ~65 a ~1330 px, pan forte); "stop" sem imediato faz fade de 150 ms. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../platform/platform.h"
#include "../core/common.h"
#include "../core/be.h"
#include "../core/vfs.h"

/* Vorbis (PTV1, sons longos): stb_vorbis (domínio público), decodificando da memória */
#define STB_VORBIS_NO_STDIO
#define STB_VORBIS_NO_PUSHDATA_API
#define STB_VORBIS_HEADER_ONLY
#include "../../_deps/vorbis/stb_vorbis.c"
#define VB_FRAMES 1024

#define OUT_RATE 48000
#define MAX_VOICES 64
#define CACHE_BUDGET (24u << 20)   /* arquivos .pta em memória (LRU) */
#define MAX_BFRAMES 1024

typedef struct {
    char* path;
    char file[16];
    uint8_t oneshot, is3d;
    int state;              /* variante do parâmetro "state" (-1 = sem variante) */
    uint8_t* data;          /* arquivo inteiro, carregado sob demanda */
    uint32_t size, last_use;
    uint32_t rate, frames, loop_s, loop_e, bpb;
    uint16_t ch, bframes;
    uint8_t vorbis;         /* PTV1: data + 32 é um stream Ogg Vorbis */
    volatile uint8_t loading, failed;   /* carregamento em segundo plano */
} Sound;

typedef struct {
    int used, sound, playing, paused, stopping, released, has3d, cur_block, owner;
    double pos;             /* em quadros da fonte */
    float vol, fade, fade_step, x, y, muffle, pillar, lp_l, lp_r;
    int16_t buf[MAX_BFRAMES * 2];
    int16_t pbuf[MAX_BFRAMES * 2];   /* bloco anterior (a interpolação lê os dois lados da borda) */
    int prev_block;
    stb_vorbis* vb;         /* decodificador (só sons Vorbis), aberto para o som vb_snd */
    int vb_snd, vb_pending;  /* pending: voice_dec_prepare vai instalar o decodificador (toca silêncio) */
    uint32_t vb_pos;        /* próximo quadro que o decodificador entrega */
} Voice;

static Sound* g_snd;
static int g_nsnd;
static uint32_t g_cache_used, g_tick;
static Voice g_v[MAX_VOICES];
/* instância (handle h = índice + 1): leve; só ganha uma voz quando começa a tocar */
typedef struct { int snd, base, voice, state; float x, y, muffle, pillar; uint8_t has3d, paused; } Inst;
static Inst* g_inst;
static int g_ninst, g_cap;
static float g_lx, g_ly;
static int g_ok;

/* --------------------------------------------------------------- índice */
/* primeira variante do evento (ordenado por caminho e state) */
static int sound_find(const char* path) {
    int lo = 0, hi = g_nsnd - 1, r = -1;
    while (lo <= hi) {
        int m = (lo + hi) / 2, c = strcmp(g_snd[m].path, path);
        if (!c) { r = m; hi = m - 1; }
        else if (c < 0) lo = m + 1;
        else hi = m - 1;
    }
    return r;
}
/* variante para um valor de state: a de maior state <= v (ou a primeira) */
static int sound_variant(int first, int v) {
    int i, best = first;
    if (first < 0) return -1;
    for (i = first; i < g_nsnd && !strcmp(g_snd[i].path, g_snd[first].path); i++)
        if (g_snd[i].state <= v) best = i;
    return best;
}
static int cmp_snd(const void* a, const void* b) {
    const Sound *x = (const Sound*)a, *y = (const Sound*)b;
    int c = strcmp(x->path, y->path);
    return c ? c : x->state - y->state;
}

static void load_index(void) {
    char p[700], line[1024];
    char* txt;
    const char* cur;
    snprintf(p, sizeof p, "%s/audio/index.tsv", plat_data_dir());
    txt = (char*)vfs_read(p, NULL);
    cur = txt;
    if (!txt) { pt_log("áudio: %s não existe (rode tools/audioconv/build_audio.py); jogo mudo", p); return; }
    if (!vfs_gets(line, sizeof line, &cur)) { free(txt); return; }
    while (vfs_gets(line, sizeof line, &cur)) {
        char* col[8];
        int n = 0;
        char* s = line;
        Sound* d;
        line[strcspn(line, "\r\n")] = 0;
        while (n < 8) { col[n++] = s; s = strchr(s, '\t'); if (!s) break; *s++ = 0; }
        if (n < 4) continue;
        g_snd = (Sound*)pt_realloc(g_snd, sizeof(Sound) * (size_t)(g_nsnd + 1));
        d = &g_snd[g_nsnd++];
        memset(d, 0, sizeof *d);
        d->path = (char*)pt_malloc(strlen(col[0]) + 1);
        strcpy(d->path, col[0]);
        strncpy(d->file, col[1], sizeof d->file - 1);
        d->oneshot = col[2][0] == '1';
        d->is3d = col[3][0] == '1';
        d->state = (n >= 8 && col[7][0]) ? atoi(col[7]) : -1;
    }
    free(txt);
    qsort(g_snd, (size_t)g_nsnd, sizeof(Sound), cmp_snd);
    pt_log("áudio: mini-engine com %d eventos pré-renderizados", g_nsnd);
}

/* libera arquivos não usados por nenhuma voz até caber "need" (chamado com o lock) */
static void cache_evict(uint32_t need) {
    while (g_cache_used + need > CACHE_BUDGET) {
        int i, best = -1, k;
        uint32_t old = 0xFFFFFFFFu;
        for (i = 0; i < g_nsnd; i++) {
            int busy = 0;
            if (!g_snd[i].data || g_snd[i].last_use >= old) continue;
            for (k = 0; k < MAX_VOICES; k++) if (g_v[k].used && g_v[k].sound == i) busy = 1;
            if (!busy) { old = g_snd[i].last_use; best = i; }
        }
        if (best < 0) return;
        free(g_snd[best].data); g_snd[best].data = NULL;
        g_cache_used -= g_snd[best].size;
    }
}

/* pouca memória: solta todos os .pta que nenhuma voz está tocando */
static void cache_release(void) {
    plat_audio_lock();
    cache_evict(CACHE_BUDGET);
    plat_audio_unlock();
}
void aud_cache_release(void) { cache_release(); }   /* sons parados saem da memória */

/* instala o arquivo lido no som (com o lock); 0 se inválido */
static int sound_install(int i, uint8_t* d, size_t n) {
    Sound* s = &g_snd[i];
    if (!d) return 0;
    if (n < 32 || (memcmp(d, "PTA1", 4) && memcmp(d, "PTV1", 4))) { free(d); return 0; }
    if (be_u16(d + 10) > MAX_BFRAMES || be_u16(d + 8) < 1 || be_u16(d + 8) > 2) { free(d); return 0; }
    plat_audio_lock();
    if (s->data) { plat_audio_unlock(); free(d); return 1; }   /* a outra thread chegou antes */
    cache_evict((uint32_t)n);
    s->rate = be_u32(d + 4); s->ch = be_u16(d + 8); s->bframes = be_u16(d + 10);
    s->frames = be_u32(d + 12); s->loop_s = be_u32(d + 16); s->loop_e = be_u32(d + 20); s->bpb = be_u32(d + 24);
    s->vorbis = !memcmp(d, "PTV1", 4);
    if (s->vorbis) s->bframes = VB_FRAMES;
    s->size = (uint32_t)n;
    s->data = d;
    g_cache_used += (uint32_t)n;
    plat_audio_unlock();
    return 1;
}

/* carrega o .pta agora (a leitura do disco acontece fora do lock) */
static int sound_load(int i) {
    Sound* s = &g_snd[i];
    char p[700];
    size_t n = 0;
    s->last_use = ++g_tick;
    if (s->data) return 1;
    snprintf(p, sizeof p, "%s/audio/%s", plat_data_dir(), s->file);
    {
        uint8_t* d = vfs_read(p, &n);   /* antes da chamada: a ordem dos argumentos não é definida */
        return sound_install(i, d, n);
    }
}

/* Efeitos sonoros: o primeiro uso de cada um lia o arquivo na hora (~10-20 ms de busca no HD do
 * PS3, dezenas de vezes por fase). Com a thread, a voz é criada já e começa a tocar quando o
 * arquivo chega (o mixer pula vozes sem dados). Música continua na hora (troca de room). */
#define AQ 128
static PlatMutex* g_aqm;
static int g_aq[AQ], g_aqh, g_aqt;
/* Decodificadores Vorbis a abrir (h, som): stb_vorbis_open_memory lê o setup (dezenas de ms no
 * Cell) e era chamado no frame ao começar a música e ao trocar de variante. */
#define PQ 32
static int g_pq[PQ][2], g_pqh, g_pqt;
int g_aud_music_sync;   /* 1 = música carregada na hora (cenas de abertura: imagem e som juntos) */
static void voice_dec_prepare(int h, int snd);
static void dec_prepare_async(int h, int snd) {
    if (!g_aqm || g_aud_music_sync) { voice_dec_prepare(h, snd); return; }
    plat_mutex_lock(g_aqm);
    if ((g_pqt + 1) % PQ != g_pqh) { g_pq[g_pqt][0] = h; g_pq[g_pqt][1] = snd; g_pqt = (g_pqt + 1) % PQ; snd = -1; }
    plat_mutex_unlock(g_aqm);
    if (snd >= 0) voice_dec_prepare(h, snd);   /* fila cheia */
}
static void aud_loader(void* ud) {
    (void)ud;
    for (;;) {
        int i = -1, ph = 0, ps = -1;
        plat_mutex_lock(g_aqm);
        if (g_aqh != g_aqt) { i = g_aq[g_aqh]; g_aqh = (g_aqh + 1) % AQ; }
        else if (g_pqh != g_pqt) { ph = g_pq[g_pqh][0]; ps = g_pq[g_pqh][1]; g_pqh = (g_pqh + 1) % PQ; }
        plat_mutex_unlock(g_aqm);
        if (ps >= 0) { voice_dec_prepare(ph, ps); continue; }   /* sem os dados, o mixer abre depois */
        if (i < 0) { plat_sleep_us(2000); continue; }
        {
            char p[700];
            size_t n = 0;
            snprintf(p, sizeof p, "%s/audio/%s", plat_data_dir(), g_snd[i].file);
            uint8_t* d = vfs_read_au(p, &n);
            if (!sound_install(i, d, n)) g_snd[i].failed = 1;
            g_snd[i].loading = 0;
        }
    }
}
/* 1 = já carregado; 0 = pedido à thread (ou sem thread: carrega agora) */
static int sound_request(int i) {
    Sound* s = &g_snd[i];
    s->last_use = ++g_tick;
    if (s->data) return 1;
    if (!g_aqm) return sound_load(i);
    if (!strncmp(s->path, "event:/music", 12)) {
        /* música curta (a do ranking, jingles): na hora, para não começar atrasada; as longas (fases,
         * vários MB) vão para a thread. Nas cenas de abertura, todas na hora. */
        char p[700];
        long sz;
        snprintf(p, sizeof p, "%s/audio/%s", plat_data_dir(), s->file);
        sz = vfs_size(p);
        if (g_aud_music_sync || (sz >= 0 && sz <= (1 << 20))) return sound_load(i);
    }
    if (s->failed || s->loading) return 0;
    plat_mutex_lock(g_aqm);
    if ((g_aqt + 1) % AQ != g_aqh) { s->loading = 1; g_aq[g_aqt] = i; g_aqt = (g_aqt + 1) % AQ; }
    plat_mutex_unlock(g_aqm);
    return s->loading ? 0 : sound_load(i);
}
void aud_use_async(int on) {
    if (on && !g_aqm) {
        g_aqm = plat_mutex_create();
        if (!g_aqm || !plat_thread_start(aud_loader, NULL)) { g_aqm = NULL; pt_log("áudio: sem thread de carregamento"); return; }
        pt_log("áudio: efeitos carregados em segundo plano");
    }
}

/* ------------------------------------------------------------- ADPCM */
static const int16_t ima_step[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97,
    107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
    876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428,
    4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350,
    22385, 24623, 27086, 29794, 32767 };
static const int8_t ima_index[16] = { -1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8 };

/* bloco: por canal i16 BE preditor + u8 índice + u8; depois grupos de 8 amostras por canal
 * (4 bytes, nibble baixo primeiro), canais intercalados — igual ao encoder do audioconv */
static void decode_block(const Sound* s, int b, int16_t* out) {
    const uint8_t* p = s->data + 32 + (size_t)b * s->bpb;
    int pred[2], idx[2], c, g, k;
    for (c = 0; c < s->ch; c++) {
        pred[c] = (int16_t)be_u16(p + 4 * c);
        idx[c] = p[4 * c + 2] > 88 ? 88 : p[4 * c + 2];
    }
    p += 4 * s->ch;
    for (g = 0; g < s->bframes; g += 8)
        for (c = 0; c < s->ch; c++, p += 4)
            for (k = 0; k < 8; k++) {
                int code = (k & 1) ? (p[k >> 1] >> 4) : (p[k >> 1] & 15);
                int step = ima_step[idx[c]], diff = step >> 3;
                if (code & 4) diff += step;
                if (code & 2) diff += step >> 1;
                if (code & 1) diff += step >> 2;
                pred[c] += (code & 8) ? -diff : diff;
                if (pred[c] > 32767) pred[c] = 32767;
                if (pred[c] < -32768) pred[c] = -32768;
                idx[c] += ima_index[code];
                if (idx[c] < 0) idx[c] = 0;
                if (idx[c] > 88) idx[c] = 88;
                out[(g + k) * s->ch + c] = (int16_t)pred[c];
            }
}

/* ----------------------------------------------------------------- Vorbis */
static stb_vorbis* dec_open(int snd) {
    const Sound* s = &g_snd[snd];
    int err = 0;
    if (!s->vorbis || !s->data) return NULL;
    return stb_vorbis_open_memory(s->data + 32, (int)s->size - 32, &err, NULL);
}
static void voice_dec_close(Voice* v) {
    if (v->vb) { stb_vorbis_close(v->vb); v->vb = NULL; }
}
/* abre o decodificador fora do lock (o setup custa alguns ms) e instala na voz com o lock */
static void voice_dec_prepare(int h, int snd);
/* bloco b (VB_FRAMES quadros) de um som Vorbis; só faz seek quando a posição não é a seguinte */
static void vorbis_block(Voice* v, const Sound* s, int b) {
    uint32_t want = (uint32_t)b * VB_FRAMES;
    int n = 0;
    if (v->vb_pending) { memset(v->buf, 0, sizeof(int16_t) * VB_FRAMES * s->ch); return; }
    if (v->vb && v->vb_snd != v->sound) voice_dec_close(v);
    if (!v->vb) { v->vb = dec_open(v->sound); v->vb_snd = v->sound; v->vb_pos = 0; }
    if (v->vb) {
        if (v->vb_pos != want) stb_vorbis_seek(v->vb, want);
        while (n < VB_FRAMES) {
            int got = stb_vorbis_get_samples_short_interleaved(v->vb, s->ch, v->buf + n * s->ch, (VB_FRAMES - n) * s->ch);
            if (got <= 0) break;
            n += got;
        }
    }
    if (n < VB_FRAMES) memset(v->buf + n * s->ch, 0, sizeof(int16_t) * (size_t)(VB_FRAMES - n) * s->ch);
    v->vb_pos = want + (uint32_t)n;
}

/* ----------------------------------------------------------------- mixer */
static float sample_at(Voice* v, const Sound* s, uint32_t fr, int c) {
    int b = (int)(fr / s->bframes);
    if (b != v->cur_block) {
        /* Na borda entre dois blocos a interpolação alterna f0 (bloco b) e f1 (bloco b+1). Sem guardar
         * o anterior, cada alternância decodificava de novo; no Vorbis isso era um seek para trás e
         * outro para a frente a cada 32 ms por faixa, com o lock do áudio (o PPU não aguentava). */
        size_t nb = sizeof(int16_t) * (size_t)s->bframes * s->ch;
        if (b == v->prev_block) {
            static int16_t tmp[MAX_BFRAMES * 2];
            memcpy(tmp, v->buf, nb); memcpy(v->buf, v->pbuf, nb); memcpy(v->pbuf, tmp, nb);
            v->prev_block = v->cur_block;
        } else {
            if (v->cur_block >= 0) memcpy(v->pbuf, v->buf, nb);
            v->prev_block = v->cur_block;
            if (s->vorbis) vorbis_block(v, s, b);
            else decode_block(s, b, v->buf);
        }
        v->cur_block = b;
    }
    return v->buf[(fr % s->bframes) * s->ch + (s->ch > 1 ? c : 0)];
}

/* aud_hold_music: amostras (48 kHz) em que as faixas contínuas ficam paradas (com o lock) */
static int g_hold;

static void mix_cb(int16_t* out, int frames, void* ud) {
    static float acc[4096 * 2];
    int i, k, hold;
    (void)ud;
    if (frames > 4096) frames = 4096;
    hold = g_hold < frames ? g_hold : frames;
    g_hold -= hold;
    memset(acc, 0, sizeof(float) * (size_t)frames * 2);
    for (k = 0; k < MAX_VOICES; k++) {
        Voice* v = &g_v[k];
        const Sound* s;
        double step;
        float gl, gr;
        if (!v->used || !v->playing || v->paused) continue;
        s = &g_snd[v->sound];
        if (!s->data) {   /* chegando da thread de carregamento; se falhou, a voz acaba */
            if (s->failed) { v->playing = 0; if (v->released) v->used = 0; }
            continue;
        }
        step = (double)s->rate / OUT_RATE;
        gl = gr = v->vol * (1.0f - 0.8f * v->pillar);
        if (v->has3d && s->is3d) {
            /* curva medida renderizando SFX 3D no FMOD original (docs/audio.md): atenuação
             * "linear ao quadrado" de ~65 a ~1330 px; pan forte pela diferença em x */
            float dx = v->x - g_lx, dy = v->y - g_ly, dist = sqrtf(dx * dx + dy * dy);
            float d = (dist - 65.0f) / (1330.0f - 65.0f), att, r;
            if (d < 0) d = 0;
            if (d > 1) d = 1;
            att = (1 - d) * (1 - d);
            r = dx / 600.0f;
            if (r > 1) r = 1;
            if (r < -1) r = -1;
            gl *= att * (r > 0 ? 1 - 0.9f * r : 1);
            gr *= att * (r < 0 ? 1 + 0.9f * r : 1);
        }
        for (i = s->oneshot ? 0 : hold; i < frames; i++) {   /* música segurada: não avança */
            uint32_t f0 = (uint32_t)v->pos, f1;
            float t = (float)(v->pos - f0), l, r;
            if (f0 >= s->frames) { v->playing = 0; break; }
            f1 = f0 + 1;
            if (s->loop_e > s->loop_s && f1 >= s->loop_e) f1 = s->loop_s;
            if (f1 >= s->frames) f1 = f0;
            l = sample_at(v, s, f0, 0) * (1 - t) + sample_at(v, s, f1, 0) * t;
            r = sample_at(v, s, f0, 1) * (1 - t) + sample_at(v, s, f1, 1) * t;
            if (v->muffle > 0) {   /* passa-baixa de 1 polo (música abafada na pausa) */
                float a = 1.0f - 0.9f * v->muffle;
                v->lp_l += a * (l - v->lp_l); v->lp_r += a * (r - v->lp_r);
                l = v->lp_l; r = v->lp_r;
            }
            acc[2 * i] += l * gl * v->fade;
            acc[2 * i + 1] += r * gr * v->fade;
            if (v->stopping) { v->fade -= v->fade_step; if (v->fade <= 0) { v->fade = 0; v->playing = 0; break; } }
            v->pos += step;
            if (s->loop_e > s->loop_s && v->pos >= s->loop_e) v->pos -= (s->loop_e - s->loop_s);
        }
        if (!v->playing && v->released) { v->used = 0; voice_dec_close(v); }
    }
    for (i = 0; i < frames * 2; i++) {
        float x = acc[i];
        out[i] = (int16_t)(x > 32767 ? 32767 : x < -32768 ? -32768 : x);
    }
}

/* ------------------------------------------------------------ interface */
/* Segura as faixas contínuas (música) por ms: o PS3 chama nas cenas de abertura quando um frame
 * atrasa (ex.: textura carregando), para a música não passar na frente da imagem. */
void aud_hold_music(int ms) {
    if (ms <= 0) return;
    plat_audio_lock();
    g_hold += ms * (OUT_RATE / 1000);
    if (g_hold > 2 * OUT_RATE) g_hold = 2 * OUT_RATE;
    plat_audio_unlock();
}
static Inst* inst_get(int h) { return (h >= 1 && h <= g_ninst) ? &g_inst[h - 1] : NULL; }
static Voice* inst_voice(int h) {
    Inst* in = inst_get(h);
    if (!in || in->voice < 0) return NULL;
    return (g_v[in->voice].used && g_v[in->voice].owner == h) ? &g_v[in->voice] : NULL;
}

/* reserva uma voz (com o lock): livre, ou a mais antiga que já terminou */
static int voice_alloc(int snd, int owner) {
    int k;
    for (k = 0; k < MAX_VOICES; k++) if (!g_v[k].used) break;
    if (k == MAX_VOICES) for (k = 0; k < MAX_VOICES; k++) if (!g_v[k].playing) break;
    if (k == MAX_VOICES) { pt_log_once("vozes", "áudio: mais de %d vozes tocando", MAX_VOICES); return -1; }
    voice_dec_close(&g_v[k]);
    memset(&g_v[k], 0, sizeof(Voice));
    g_v[k].used = 1; g_v[k].sound = snd; g_v[k].vol = 1; g_v[k].fade = 1; g_v[k].cur_block = -1; g_v[k].prev_block = -1; g_v[k].owner = owner;
    return k;
}

int aud_init(int max_channels) {
    (void)max_channels;
    if (g_ok) return 1;
    load_index();
    pt_on_low_memory(cache_release);
    if (!plat_audio_open(mix_cb, NULL)) { pt_log("áudio: saída indisponível; jogo mudo"); }
    g_ok = 1;
    return 1;
}
void aud_shutdown(void) {}
void aud_update(void) {}
int aud_bank_load(const char* path) { (void)path; return 1; }
int aud_bank_load_samples(const char* path) { (void)path; return 1; }

int aud_event_create(const char* path) {
    Inst* in;
    if (g_ninst == g_cap) { g_cap = g_cap ? g_cap * 2 : 256; g_inst = (Inst*)pt_realloc(g_inst, sizeof(Inst) * (size_t)g_cap); }
    in = &g_inst[g_ninst++];
    memset(in, 0, sizeof *in);
    in->base = sound_find(path);
    in->snd = sound_variant(in->base, 0);
    in->voice = -1;
    return g_ninst;
}
void aud_event_oneshot(const char* path, int is3d, double x, double y) {
    int snd = sound_variant(sound_find(path), 0), vi;
    if (snd < 0) return;
    if (!sound_request(snd) && !g_snd[snd].loading && !g_snd[snd].data) return;
    plat_audio_lock();
    vi = voice_alloc(snd, 0);
    if (vi >= 0) {
        Voice* v = &g_v[vi];
        v->has3d = is3d; v->x = (float)x; v->y = (float)y;
        v->playing = 1; v->released = 1;
    }
    plat_audio_unlock();
}
int aud_event_length(const char* path) {
    int snd = sound_variant(sound_find(path), 0);
    if (snd < 0 || !sound_load(snd)) return 0;
    return (int)((double)g_snd[snd].frames * 1000 / g_snd[snd].rate);
}
void aud_inst_start(int h) {
    Inst* in = inst_get(h);
    Voice* v;
    if (!in || in->snd < 0) return;
    if (!sound_request(in->snd) && !g_snd[in->snd].loading && !g_snd[in->snd].data) return;
    if (in->base >= 0 && !g_snd[in->snd].oneshot && g_snd[in->snd].vorbis) {
        /* música com variantes ("state"): pede todas agora (troca de room), não no meio da fase;
         * a que vai tocar primeiro. Com a thread, a voz começa quando os dados chegam. */
        int i;
        sound_request(in->snd);
        for (i = in->base; i < g_nsnd && !strcmp(g_snd[i].path, g_snd[in->base].path); i++) if (i != in->snd) sound_request(i);
        g_snd[in->snd].last_use = ++g_tick;   /* volta a ser a mais recente no LRU */
    }
    plat_audio_lock();
    v = inst_voice(h);
    if (!v) { int vi = voice_alloc(in->snd, h); if (vi >= 0) { in->voice = vi; v = &g_v[vi]; } }
    if (v) {
        v->pos = 0; v->cur_block = -1; v->prev_block = -1; v->playing = 1; v->stopping = 0; v->fade = 1;
        v->has3d = in->has3d; v->x = in->x; v->y = in->y; v->muffle = in->muffle; v->pillar = in->pillar; v->paused = in->paused;
        v->vb_pending = g_snd[in->snd].vorbis;
    }
    plat_audio_unlock();
    dec_prepare_async(h, in->snd);
}
static void voice_dec_prepare(int h, int snd) {
    stb_vorbis* d;
    Voice* v;
    if (snd < 0 || !g_snd[snd].vorbis) return;
    d = dec_open(snd);   /* fora do lock: o mixer segue tocando */
    plat_audio_lock();
    if (!d) { v = inst_voice(h); if (v) v->vb_pending = 0; plat_audio_unlock(); return; }
    v = inst_voice(h);
    if (v && v->sound == snd) {
        stb_vorbis* old = v->vb;
        v->vb = d; v->vb_snd = snd; v->vb_pos = 0; v->cur_block = -1; v->prev_block = -1;
        d = old;
    }
    if (v) v->vb_pending = 0;
    plat_audio_unlock();
    if (d) stb_vorbis_close(d);
}

void aud_inst_stop(int h, int immediate) {
    Voice* v = inst_voice(h);
    if (!v || !v->playing) return;   /* o jogo para ~45 instâncias por frame que nem tocam */
    plat_audio_lock();
    v = inst_voice(h);
    if (v && v->playing) {
        if (immediate) v->playing = 0;
        else { v->stopping = 1; v->fade_step = 1.0f / (0.15f * OUT_RATE); }
    }
    plat_audio_unlock();
}
void aud_inst_release(int h) {
    Inst* in = inst_get(h);
    Voice* v;
    plat_audio_lock();
    v = inst_voice(h);
    if (v) { v->released = 1; v->owner = 0; if (!v->playing) { v->used = 0; voice_dec_close(v); } }
    if (in) in->voice = -1;
    plat_audio_unlock();
}
int aud_inst_playing(int h) { Voice* v = inst_voice(h); return v && v->playing; }
void aud_inst_set_param(int h, const char* name, double val, int ignore_seek) {
    Inst* in = inst_get(h);
    Voice* v = inst_voice(h);
    (void)ignore_seek;
    if (!in) return;
    if (!strcmp(name, "state")) {
        /* troca de variante mantendo a posição (como o FMOD mudando de seção na mesma timeline) */
        int nv = sound_variant(in->base, (int)val);
        /* Título: as luzes acendem (state 0 -> 1) e o FMOD começa a música acesa do começo; as duas
         * versões renderizadas correm em paralelo (escura/acesa), então manter a posição entrava
         * no meio da acesa (medido com tools/tests/vorbis_diff.c). */
        int restart = in->state == 0 && (int)val != 0 && in->base >= 0 && !strcmp(g_snd[in->base].path, "event:/music/title");
        in->state = (int)val;
        if (nv >= 0 && nv != in->snd && sound_load(nv)) {
            in->snd = nv;
            plat_audio_lock();
            v = inst_voice(h);
            if (v) {
                const Sound* s = &g_snd[nv];
                v->sound = nv; v->cur_block = -1; v->prev_block = -1; v->vb_pending = s->vorbis;
                if (restart) v->pos = 0;
                if (v->pos >= s->frames) {
                    if (s->loop_e > s->loop_s) v->pos = s->loop_s; else v->playing = 0;
                }
            }
            plat_audio_unlock();
            dec_prepare_async(h, nv);
        }
        return;
    }
    if (!strcmp(name, "musicmuffle")) { in->muffle = (float)val; if (v) v->muffle = in->muffle; }
    else if (!strcmp(name, "pillarfade")) { in->pillar = (float)val; if (v) v->pillar = in->pillar; }
}
double aud_inst_get_param(int h, const char* name) {
    Inst* in = inst_get(h);
    if (!in) return 0;
    if (!strcmp(name, "state")) return in->state;
    if (!strcmp(name, "musicmuffle")) return in->muffle;
    if (!strcmp(name, "pillarfade")) return in->pillar;
    return 0;
}
void aud_inst_set_paused(int h, int paused) {
    Inst* in = inst_get(h);
    Voice* v = inst_voice(h);
    if (in) in->paused = (uint8_t)paused;
    if (v) v->paused = paused;
}
int aud_inst_get_paused(int h) { Inst* in = inst_get(h); return in && in->paused; }
void aud_inst_set_paused_all(int paused) {
    int k;
    plat_audio_lock();
    for (k = 0; k < MAX_VOICES; k++) if (g_v[k].used) g_v[k].paused = paused;
    for (k = 0; k < g_ninst; k++) g_inst[k].paused = (uint8_t)paused;
    plat_audio_unlock();
}
void aud_inst_set_3d(int h, double x, double y) {
    Inst* in = inst_get(h);
    Voice* v = inst_voice(h);
    if (!in) return;
    in->has3d = 1; in->x = (float)x; in->y = (float)y;
    if (v) { v->has3d = 1; v->x = in->x; v->y = in->y; }
}
void aud_inst_set_timeline(int h, int ms) {
    Voice* v;
    plat_audio_lock();
    v = inst_voice(h);
    if (v) { v->pos = (double)ms * g_snd[v->sound].rate / 1000.0; v->cur_block = -1; v->prev_block = -1; }
    plat_audio_unlock();
}
int aud_inst_get_timeline(int h) { Voice* v = inst_voice(h); return v ? (int)(v->pos * 1000.0 / g_snd[v->sound].rate) : 0; }
void aud_set_global_param(const char* name, double v, int s) { (void)name; (void)v; (void)s; }
double aud_get_global_param(const char* name) { (void)name; return 0; }
void aud_set_listener(int idx, double x, double y) { if (idx == 0) { g_lx = (float)x; g_ly = (float)y; } }
void aud_set_num_listeners(int n) { (void)n; }
