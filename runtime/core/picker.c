/* SPDX-License-Identifier: GPL-3.0-or-later
 * Seletor dos dados do jogo (ver picker.h). */
#include "picker.h"
#include "uitext.h"
#include "common.h"
#include "vfs.h"
#include "../platform/platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- fonte 5x7 própria (ASCII 32..95; minúsculas viram maiúsculas) ---- */
#define GW 6
#define GH 8
#define NGLYPH 64
static const char* const k_glyph[NGLYPH] = {
    "....." "....." "....." "....." "....." "....." ".....", /*   */
    "..#.." "..#.." "..#.." "..#.." "..#.." "....." "..#..", /* ! */
    ".#.#." ".#.#." "....." "....." "....." "....." ".....", /* " */
    ".#.#." ".#.#." "#####" ".#.#." "#####" ".#.#." ".#.#.", /* # */
    "..#.." ".####" "#.#.." ".###." "..#.#" "####." "..#..", /* $ */
    "##..." "##..#" "...#." "..#.." ".#..." "#..##" "...##", /* % */
    ".##.." "#..#." "#.#.." ".#..." "#.#.#" "#..#." ".##.#", /* & */
    "..#.." "..#.." "....." "....." "....." "....." ".....", /* ' */
    "...#." "..#.." ".#..." ".#..." ".#..." "..#.." "...#.", /* ( */
    ".#..." "..#.." "...#." "...#." "...#." "..#.." ".#...", /* ) */
    "....." "..#.." "#.#.#" ".###." "#.#.#" "..#.." ".....", /* * */
    "....." "..#.." "..#.." "#####" "..#.." "..#.." ".....", /* + */
    "....." "....." "....." "....." ".##.." "..#.." ".#...", /* , */
    "....." "....." "....." "#####" "....." "....." ".....", /* - */
    "....." "....." "....." "....." "....." ".##.." ".##..", /* . */
    "....." "....#" "...#." "..#.." ".#..." "#...." ".....", /* / */
    ".###." "#...#" "#..##" "#.#.#" "##..#" "#...#" ".###.", /* 0 */
    "..#.." ".##.." "..#.." "..#.." "..#.." "..#.." ".###.", /* 1 */
    ".###." "#...#" "....#" "...#." "..#.." ".#..." "#####", /* 2 */
    "#####" "...#." "..#.." "...#." "....#" "#...#" ".###.", /* 3 */
    "...#." "..##." ".#.#." "#..#." "#####" "...#." "...#.", /* 4 */
    "#####" "#...." "####." "....#" "....#" "#...#" ".###.", /* 5 */
    "..##." ".#..." "#...." "####." "#...#" "#...#" ".###.", /* 6 */
    "#####" "....#" "...#." "..#.." ".#..." ".#..." ".#...", /* 7 */
    ".###." "#...#" "#...#" ".###." "#...#" "#...#" ".###.", /* 8 */
    ".###." "#...#" "#...#" ".####" "....#" "...#." ".##..", /* 9 */
    "....." ".##.." ".##.." "....." ".##.." ".##.." ".....", /* : */
    "....." ".##.." ".##.." "....." ".##.." "..#.." ".#...", /* ; */
    "...#." "..#.." ".#..." "#...." ".#..." "..#.." "...#.", /* < */
    "....." "....." "#####" "....." "#####" "....." ".....", /* = */
    ".#..." "..#.." "...#." "....#" "...#." "..#.." ".#...", /* > */
    ".###." "#...#" "....#" "...#." "..#.." "....." "..#..", /* ? */
    ".###." "#...#" "....#" ".##.#" "#.#.#" "#.#.#" ".###.", /* @ */
    ".###." "#...#" "#...#" "#####" "#...#" "#...#" "#...#", /* A */
    "####." "#...#" "#...#" "####." "#...#" "#...#" "####.", /* B */
    ".###." "#...#" "#...." "#...." "#...." "#...#" ".###.", /* C */
    "###.." "#..#." "#...#" "#...#" "#...#" "#..#." "###..", /* D */
    "#####" "#...." "#...." "####." "#...." "#...." "#####", /* E */
    "#####" "#...." "#...." "####." "#...." "#...." "#....", /* F */
    ".###." "#...#" "#...." "#.###" "#...#" "#...#" ".####", /* G */
    "#...#" "#...#" "#...#" "#####" "#...#" "#...#" "#...#", /* H */
    ".###." "..#.." "..#.." "..#.." "..#.." "..#.." ".###.", /* I */
    "..###" "...#." "...#." "...#." "...#." "#..#." ".##..", /* J */
    "#...#" "#..#." "#.#.." "##..." "#.#.." "#..#." "#...#", /* K */
    "#...." "#...." "#...." "#...." "#...." "#...." "#####", /* L */
    "#...#" "##.##" "#.#.#" "#.#.#" "#...#" "#...#" "#...#", /* M */
    "#...#" "#...#" "##..#" "#.#.#" "#..##" "#...#" "#...#", /* N */
    ".###." "#...#" "#...#" "#...#" "#...#" "#...#" ".###.", /* O */
    "####." "#...#" "#...#" "####." "#...." "#...." "#....", /* P */
    ".###." "#...#" "#...#" "#...#" "#.#.#" "#..#." ".##.#", /* Q */
    "####." "#...#" "#...#" "####." "#.#.." "#..#." "#...#", /* R */
    ".####" "#...." "#...." ".###." "....#" "....#" "####.", /* S */
    "#####" "..#.." "..#.." "..#.." "..#.." "..#.." "..#..", /* T */
    "#...#" "#...#" "#...#" "#...#" "#...#" "#...#" ".###.", /* U */
    "#...#" "#...#" "#...#" "#...#" "#...#" ".#.#." "..#..", /* V */
    "#...#" "#...#" "#...#" "#.#.#" "#.#.#" "#.#.#" ".#.#.", /* W */
    "#...#" "#...#" ".#.#." "..#.." ".#.#." "#...#" "#...#", /* X */
    "#...#" "#...#" ".#.#." "..#.." "..#.." "..#.." "..#..", /* Y */
    "#####" "....#" "...#." "..#.." ".#..." "#...." "#####", /* Z */
    ".###." ".#..." ".#..." ".#..." ".#..." ".#..." ".###.", /* [ */
    "....." "#...." ".#..." "..#.." "...#." "....#" ".....", /* \ */
    ".###." "...#." "...#." "...#." "...#." "...#." ".###.", /* ] */
    "..#.." ".#.#." "#...#" "....." "....." "....." ".....", /* ^ */
    "....." "....." "....." "....." "....." "....." "#####", /* _ */
};

static GfxTex* g_font;
static GfxVert g_vb[6 * 512];
static int g_nvb;

static void font_init(void) {
    uint8_t* px;
    int g, x, y;
    if (g_font) return;
    px = (uint8_t*)pt_calloc((size_t)NGLYPH * GW * GH * 4, 1);
    for (g = 0; g < NGLYPH; g++)
        for (y = 0; y < 7; y++)
            for (x = 0; x < 5; x++)
                if (k_glyph[g][y * 5 + x] == '#') memset(px + ((size_t)y * NGLYPH * GW + (size_t)g * GW + x) * 4, 255, 4);
    g_font = gfx_tex_create(NGLYPH * GW, GH, px);
    free(px);
}
static void font_free(void) { if (g_font) gfx_tex_destroy(g_font); g_font = NULL; }

/* próximo caractere (UTF-8) como índice de glifo; acentos do português viram a letra base */
static int next_glyph(const unsigned char** ps) {
    const unsigned char* s = *ps;
    int c = *s++;
    if (c == 0xC3 && *s) {
        static const char k_base[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYPSAAAAAAACEEEEIIIIDNOOOOO/OUUUUYPY";
        int d = *s++;
        c = (d >= 0x80 && d <= 0xBF) ? k_base[d - 0x80] : '?';
    } else if (c >= 0x80) {
        while ((*s & 0xC0) == 0x80) s++;
        c = '?';
    }
    *ps = s;
    if (c >= 'a' && c <= 'z') c -= 32;
    if (c == '{' || c == '(') c = '(';
    else if (c == '}') c = ')';
    else if (c == '|') c = '!';
    else if (c == '~') c = '-';
    if (c < 32 || c > 95) c = '?';
    return c - 32;
}
static int text_len(const char* s) { int n = 0; const unsigned char* p = (const unsigned char*)s; while (*p) { next_glyph(&p); n++; } return n; }

static void flush(GfxTex* t) { if (g_nvb) gfx_triangles(t, g_vb, g_nvb); g_nvb = 0; }
static void quad(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, uint32_t rgba) {
    GfxVert* v = &g_vb[g_nvb];
    int i;
    v[0].x = x0; v[0].y = y0; v[0].u = u0; v[0].v = v0;
    v[1].x = x1; v[1].y = y0; v[1].u = u1; v[1].v = v0;
    v[2].x = x1; v[2].y = y1; v[2].u = u1; v[2].v = v1;
    v[3] = v[0]; v[4] = v[2];
    v[5].x = x0; v[5].y = y1; v[5].u = u0; v[5].v = v1;
    for (i = 0; i < 6; i++) { v[i].r = (uint8_t)(rgba >> 24); v[i].g = (uint8_t)(rgba >> 16); v[i].b = (uint8_t)(rgba >> 8); v[i].a = (uint8_t)rgba; }
    g_nvb += 6;
}
static void rect(float x, float y, float w, float h, uint32_t rgba) { quad(x, y, x + w, y + h, 0, 0, 0, 0, rgba); flush(NULL); }
static void text(float x, float y, int sc, uint32_t rgba, const char* s) {
    const unsigned char* p = (const unsigned char*)s;
    while (*p) {
        int g = next_glyph(&p);
        if (g_nvb >= (int)(sizeof g_vb / sizeof g_vb[0]) - 6) flush(g_font);
        if (g) quad(x, y, x + GW * sc, y + GH * sc, (float)(g * GW) / (NGLYPH * GW), 0, (float)(g * GW + GW) / (NGLYPH * GW), 1, rgba);
        x += GW * sc;
    }
    flush(g_font);
}
static void text_center(float y, int sc, uint32_t rgba, const char* s) { text((960 - (float)text_len(s) * GW * sc) / 2, y, sc, rgba, s); }

static void begin_frame(void) {
    static const float ident[6] = { 1, 0, 0, 1, 0, 0 };
    font_init();
    gfx_set_target(NULL);
    gfx_shader_use(NULL);
    gfx_set_transform(ident);
    gfx_set_clip(0, 0, 0, 0, 0);
    gfx_set_blend_enable(1);
    gfx_set_blend(GFX_BLEND_NORMAL);
    gfx_set_colormask(1, 1, 1, 1);
    gfx_set_alphatest(0, 0);
    gfx_set_texfilter(0);
    gfx_clear(28, 20, 40, 255);
    rect(0, 0, 960, 6, 0xF0C040FFu);
    rect(0, 534, 960, 6, 0xF0C040FFu);
}
static void end_frame(void (*frame_cb)(void)) {
    static int64_t next;
    int64_t now = plat_time_us();
    if (frame_cb) frame_cb();
    gfx_present();
    /* ~60 Hz também onde o present não espera o vsync */
    if (!next || now - next > 100000) next = now;
    next += 16667;
    now = plat_time_us();
    if (next > now) plat_sleep_us(next - now);
}

/* ---- entrada: controle (qualquer porta), direcional analógico e teclado ---- */
enum { B_UP, B_DOWN, B_LEFT, B_RIGHT, B_OK, B_BACK, B_SELECT, NB };
static int down(int b) {
    int p, r = 0;
    for (p = 0; p < 4 && !r; p++) {
        switch (b) {
        case B_UP: r = plat_pad_button(p, 32781) || plat_pad_axis(p, 32786) < -0.6; break;
        case B_DOWN: r = plat_pad_button(p, 32782) || plat_pad_axis(p, 32786) > 0.6; break;
        case B_LEFT: r = plat_pad_button(p, 32783) || plat_pad_axis(p, 32785) < -0.6; break;
        case B_RIGHT: r = plat_pad_button(p, 32784) || plat_pad_axis(p, 32785) > 0.6; break;
        case B_OK: r = plat_pad_button(p, 32769) || plat_pad_button(p, 32778); break;   /* ✕ ou START */
        case B_BACK: r = plat_pad_button(p, 32770); break;                             /* ○ */
        case B_SELECT: r = plat_pad_button(p, 32777); break;
        }
    }
    if (!r) {
        switch (b) {
        case B_UP: r = plat_key_down(38); break;
        case B_DOWN: r = plat_key_down(40); break;
        case B_LEFT: r = plat_key_down(37) || plat_key_down(33); break;
        case B_RIGHT: r = plat_key_down(39) || plat_key_down(34); break;
        case B_OK: r = plat_key_down(13); break;
        case B_BACK: r = plat_key_down(27) || plat_key_down(8); break;
        case B_SELECT: r = plat_key_down(16); break;
        }
    }
    return r;
}
static int g_held[NB];
/* 1 no quadro em que apertou; nas setas, repete enquanto segura */
static int pressed(int b) {
    int h = g_held[b];
    return h == 1 || (b <= B_RIGHT && h > 20 && h % 4 == 0);
}
static void read_input(void) { int b; for (b = 0; b < NB; b++) g_held[b] = down(b) ? g_held[b] + 1 : 0; }

int picker_splash(int frames, void (*frame_cb)(void)) {
    int i, got = 0;
    for (i = 0; i < frames && !got; i++) {
        if (!plat_poll()) return 0;
        got = down(B_SELECT);
        begin_frame();
        text_center(220, 6, 0xF0C040FFu, "PIZZA TOWER");
        text_center(330, 2, 0xB0A8C0FFu, ut(UT_HOLD_SELECT));
        end_frame(frame_cb);
    }
    return got;
}

void picker_message(const char* msg, void (*frame_cb)(void)) {
    begin_frame();
    text_center(220, 6, 0xF0C040FFu, "PIZZA TOWER");
    text_center(330, 3, 0xFFFFFFFFu, msg);
    end_frame(frame_cb);
}

/* tela de erro fatal: fundo vermelho, o motivo e onde está o log (foto da tela = diagnóstico) */
void picker_error(const char* msg, void (*frame_cb)(void)) {
    char line[80];
    int n = (int)strlen(msg), y = 260;
    begin_frame();
    rect(0, 0, 960, 540, 0x901818FFu);
    text_center(140, 5, 0xFFFFFFFFu, "ERROR");
    while (n > 0 && y < 400) {   /* quebra em linhas de até 60 caracteres */
        int k = n > 60 ? 60 : n;
        if (n > 60) { int j = k; while (j > 20 && msg[j] != ' ') j--; if (j > 20) k = j; }
        snprintf(line, sizeof line, "%.*s", k, msg);
        text_center((float)y, 2, 0xFFFFFFFFu, line);
        msg += k; n -= k;
        while (*msg == ' ') { msg++; n--; }
        y += 28;
    }
    text_center(440, 2, 0xFFD0D0FFu, "Please send a photo of this screen.");
    text_center(470, 2, 0xFFD0D0FFu, "Log: /dev_hdd0/game/PZTW00001/USRDIR/runtime.log");
    end_frame(frame_cb);
}

void picker_progress(const char* line1, const char* line2, double frac, void (*frame_cb)(void)) {
    char pct[16];
    if (frac < 0) frac = 0;
    if (frac > 1) frac = 1;
    begin_frame();
    text_center(150, 6, 0xF0C040FFu, "PIZZA TOWER");
    text_center(250, 3, 0xFFFFFFFFu, line1);
    rect(176, 316, 608, 32, 0xB0A8C0FFu);
    rect(180, 320, 600, 24, 0x281E36FFu);
    rect(180, 320, (float)(600 * frac), 24, 0x60E070FFu);
    snprintf(pct, sizeof pct, "%d%%", (int)(frac * 100 + 0.5));
    text_center(362, 3, 0xFFFFFFFFu, pct);
    if (line2 && line2[0]) text_center(420, 2, 0x9890B0FFu, line2);
    end_frame(frame_cb);
}

/* ---- lista de entradas ---- */
enum { K_USE, K_UP, K_ZIP, K_DIR, K_ROOT };
typedef struct { char name[256]; int kind; } Entry;
#define MAX_ENT 1024
static Entry* g_e;
static int g_ne;
static char g_cur[700];

static int ends_zip(const char* s) {
    size_t n = strlen(s);
    return n > 4 && s[n - 4] == '.' && (s[n - 3] | 32) == 'z' && (s[n - 2] | 32) == 'i' && (s[n - 1] | 32) == 'p';
}
static void add(const char* name, int kind) {
    if (g_ne >= MAX_ENT) return;
    snprintf(g_e[g_ne].name, sizeof g_e[g_ne].name, "%s", name);
    g_e[g_ne].kind = kind;
    g_ne++;
}
static void dir_cb(const char* name, int is_dir, void* ud) {
    (void)ud;
    if (name[0] == '.' || name[0] == '$') return;
    if (is_dir) add(name, K_DIR);
    else if (ends_zip(name)) add(name, K_ZIP);
}
static void exists_cb(const char* n, int d, void* ud) { (void)n; (void)d; (void)ud; }
static int cmp_ent(const void* a, const void* b) {
    const Entry *x = (const Entry*)a, *y = (const Entry*)b;
    const char *p = x->name, *q = y->name;
    if (x->kind != y->kind) return x->kind - y->kind;
    for (; *p && *q; p++, q++) {
        int c = (*p | 32) - (*q | 32);
        if (c) return c;
    }
    return (int)(uint8_t)*p - (int)(uint8_t)*q;
}
static void scan(const char* const* roots, int nroots) {
    int i;
    g_ne = 0;
    if (!g_cur[0]) {
        for (i = 0; i < nroots; i++) if (plat_dir_list(roots[i], exists_cb, NULL)) add(roots[i], K_ROOT);
        return;
    }
    {
        char p[800];
        FILE* f;
        snprintf(p, sizeof p, "%s/game.ptp", g_cur);
        f = fopen(p, "rb");
        if (f) { fclose(f); add(ut(UT_USE_FOLDER), K_USE); }
    }
    add("..", K_UP);
    plat_dir_list(g_cur, dir_cb, NULL);
    qsort(g_e, (size_t)g_ne, sizeof(Entry), cmp_ent);
}

int picker_run(const char* const* roots, int nroots, const char* msg, char* out, int outlen, void (*frame_cb)(void)) {
    int sel = 0, top = 0, done = 0, armed = 0, i;
    char err[300] = "";
    const int rows = 17, row_h = 20, list_y = 128;
    g_e = (Entry*)pt_calloc(MAX_ENT, sizeof(Entry));
    g_cur[0] = 0;
    scan(roots, nroots);
    while (!done) {
        if (!plat_poll()) { free(g_e); font_free(); return 0; }
        read_input();
        if (!armed) {   /* espera soltar o que estava apertado ao abrir (ex.: SELECT) */
            int any = 0, b;
            for (b = 0; b < NB; b++) any |= g_held[b] != 0;
            if (!any) armed = 1;
        } else {
            if (pressed(B_UP) && sel > 0) sel--;
            if (pressed(B_DOWN) && sel < g_ne - 1) sel++;
            if (pressed(B_LEFT)) sel = sel > rows ? sel - rows : 0;
            if (pressed(B_RIGHT)) sel = sel + rows < g_ne ? sel + rows : (g_ne ? g_ne - 1 : 0);
            if (pressed(B_BACK) || (pressed(B_OK) && g_ne && g_e[sel].kind == K_UP)) {
                int was_root = 0;
                for (i = 0; i < nroots; i++) if (!strcmp(g_cur, roots[i])) was_root = 1;
                if (g_cur[0]) {
                    char* sl = strrchr(g_cur, '/');
                    if (was_root || !sl || sl == g_cur) g_cur[0] = 0;
                    else *sl = 0;
                    scan(roots, nroots);
                    sel = top = 0; err[0] = 0;
                }
            } else if (pressed(B_OK) && g_ne) {
                Entry* e = &g_e[sel];
                char p[800];
                if (e->kind == K_ROOT) snprintf(p, sizeof p, "%s", e->name);
                else if (e->kind == K_USE) snprintf(p, sizeof p, "%s", g_cur);
                else snprintf(p, sizeof p, "%s/%s", g_cur, e->name);
                if (e->kind == K_ROOT || e->kind == K_DIR) {
                    snprintf(g_cur, sizeof g_cur, "%s", p);
                    scan(roots, nroots);
                    sel = top = 0; err[0] = 0;
                } else {
                    picker_message(ut(UT_OPENING), frame_cb);
                    if (vfs_mount(p)) { snprintf(out, (size_t)outlen, "%s", p); done = 1; }
                    else if (e->kind == K_ZIP && vfs_error()[0]) snprintf(err, sizeof err, ut(UT_ZIP_ERR), vfs_error());
                    else snprintf(err, sizeof err, "%s", e->kind == K_ZIP ? ut(UT_ZIP_NODATA) : ut(UT_DIR_NODATA));
                }
            }
        }
        if (done) break;
        if (sel < top) top = sel;
        if (sel >= top + rows) top = sel - rows + 1;

        begin_frame();
        text(24, 20, 4, 0xF0C040FFu, "PIZZA TOWER");
        text(24, 60, 2, 0xFFFFFFFFu, msg && msg[0] ? msg : ut(UT_CHOOSE));
        {
            char shown[90];
            const char* c = g_cur[0] ? g_cur : ut(UT_DEVICES);
            int n = text_len(c);
            if (n > 76) snprintf(shown, sizeof shown, "...%s", c + strlen(c) - 73);
            else snprintf(shown, sizeof shown, "%s", c);
            text(24, 96, 2, 0x9890B0FFu, shown);
        }
        if (!g_ne) text(48, (float)list_y, 2, 0x9890B0FFu, g_cur[0] ? ut(UT_EMPTY) : ut(UT_NODEV));
        for (i = top; i < g_ne && i < top + rows; i++) {
            float y = (float)(list_y + (i - top) * row_h);
            uint32_t col = 0xFFFFFFFFu;
            char line[300];
            const Entry* e = &g_e[i];
            if (i == sel) rect(20, y - 2, 920, (float)row_h, 0x584878FFu);
            switch (e->kind) {
            case K_USE: col = 0x60E070FFu; snprintf(line, sizeof line, "%s", e->name); break;
            case K_UP: col = 0x9890B0FFu; snprintf(line, sizeof line, "%s", ut(UT_BACK)); break;
            case K_ZIP: col = 0xF0C040FFu; snprintf(line, sizeof line, "%s", e->name); break;
            default: snprintf(line, sizeof line, "%s/", e->name); break;
            }
            if (text_len(line) > 74) { line[74] = 0; strcat(line, "..."); }
            text(32, y, 2, col, line);
        }
        if (g_ne > rows) {   /* barra de rolagem */
            float h = (float)rows * row_h, bh = h * rows / g_ne;
            rect(936, (float)(list_y - 2), 4, h, 0x40385AFFu);
            rect(936, (float)(list_y - 2) + (h - bh) * (float)top / (float)(g_ne - rows), 4, bh, 0xB0A8C0FFu);
        }
        if (err[0]) text_center(478, 2, 0xFF6060FFu, err);
        text_center(506, 2, 0xB0A8C0FFu, ut(UT_HELP));
        end_frame(frame_cb);
    }
    free(g_e); g_e = NULL;
    picker_message(ut(UT_LOADING), frame_cb);
    font_free();
    return 1;
}
