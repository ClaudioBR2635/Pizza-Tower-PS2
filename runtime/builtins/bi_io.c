/* SPDX-License-Identifier: GPL-3.0-or-later
 * Entrada, INI, arquivos de texto, buffers, janela/display e datas.
 * Arquivos: leitura procura primeiro na pasta de saves e depois em <pacote>/datafiles. */
#include "bi.h"
#include "../platform/platform.h"
#include "../core/json.h"
#include "../core/vfs.h"
#include <math.h>
#include <time.h>

#ifdef _WIN32
#include <direct.h>
#define CreateDirectoryCompat(d) _mkdir(d)
#else
#include <sys/stat.h>
#define CreateDirectoryCompat(d) mkdir(d, 0777)
#endif

static char* sdup_any(const char* s) { size_t n = strlen(s); char* p = (char*)pt_malloc(n + 1); memcpy(p, s, n + 1); return p; }

/* ==================================================================== entrada */
#define NPADS 4
#define GP_FIRST 32769
#define GP_COUNT 16
static uint8_t g_kcur[256], g_kprev[256];
static uint8_t g_pcur[NPADS][GP_COUNT], g_pprev[NPADS][GP_COUNT];
static int g_mcur, g_mprev, g_last_key;

void input_frame_begin(void) {
    int k, p, b;
    memcpy(g_kprev, g_kcur, sizeof g_kcur);
    memcpy(g_pprev, g_pcur, sizeof g_pcur);
    g_mprev = g_mcur;
    for (k = 1; k < 256; k++) {
        g_kcur[k] = (uint8_t)plat_key_down(k);
        if (g_kcur[k] && !g_kprev[k]) g_last_key = k;
    }
    for (p = 0; p < NPADS; p++)
        for (b = 0; b < GP_COUNT; b++) g_pcur[p][b] = (uint8_t)plat_pad_button(p, GP_FIRST + b);
    { double x, y; plat_mouse(&x, &y, &g_mcur); }
}
int input_last_key(void) { return g_last_key; }
double input_mouse_x(void) { double x, y; int b; plat_mouse(&x, &y, &b); return x; }
double input_mouse_y(void) { double x, y; int b; plat_mouse(&x, &y, &b); return y; }

static int key_any(const uint8_t* a) { int k; for (k = 1; k < 256; k++) if (a[k]) return 1; return 0; }
static int kstate(int k, int which) {
    if (k == 1) {  /* vk_anykey */
        if (which == 0) return key_any(g_kcur);
        { int i; for (i = 1; i < 256; i++) if (which == 1 ? (g_kcur[i] && !g_kprev[i]) : (!g_kcur[i] && g_kprev[i])) return 1; }
        return 0;
    }
    if (k == 0) return which == 0 ? !key_any(g_kcur) : 0;  /* vk_nokey */
    if (k < 0 || k > 255) return 0;
    if (which == 0) return g_kcur[k];
    if (which == 1) return g_kcur[k] && !g_kprev[k];
    return !g_kcur[k] && g_kprev[k];
}
BI(keyboard_check) { R_BOOL(kstate(AI(argc, argv, 0), 0)); }
BI(keyboard_check_pressed) { R_BOOL(kstate(AI(argc, argv, 0), 1)); }
BI(keyboard_check_released) { R_BOOL(kstate(AI(argc, argv, 0), 2)); }
BI(keyboard_check_direct) { R_BOOL(plat_key_down(AI(argc, argv, 0))); }
BI(keyboard_key_release) { int k = AI(argc, argv, 0); if (k > 0 && k < 256) g_kcur[k] = 0; return v_undef(); }

static int pstate(int pad, int btn, int which) {
    int b = btn - GP_FIRST;
    if (pad < 0 || pad >= NPADS || b < 0 || b >= GP_COUNT) return 0;
    if (which == 0) return g_pcur[pad][b];
    if (which == 1) return g_pcur[pad][b] && !g_pprev[pad][b];
    return !g_pcur[pad][b] && g_pprev[pad][b];
}
BI(gamepad_is_connected) { R_BOOL(plat_pad_connected(AI(argc, argv, 0))); }
BI(gamepad_get_device_count) { UNUSED_ARGS; R_REAL(NPADS); }
BI(gamepad_button_check) { R_BOOL(pstate(AI(argc, argv, 0), AI(argc, argv, 1), 0)); }
BI(gamepad_button_check_pressed) { R_BOOL(pstate(AI(argc, argv, 0), AI(argc, argv, 1), 1)); }
BI(gamepad_button_check_released) { R_BOOL(pstate(AI(argc, argv, 0), AI(argc, argv, 1), 2)); }
/* zona morta por controle (gamepad_set_axis_deadzone; o jogo pede 0,4): dentro dela o eixo vale 0,
 * como no GM. Sem isso, uma inclinação mínima do analógico já contava (pulo carregado ao correr). */
static double g_pad_dz[8];
BI(gamepad_set_axis_deadzone) { int d = AI(argc, argv, 0); if (d >= 0 && d < 8) g_pad_dz[d] = AR(argc, argv, 1); return v_undef(); }
BI(gamepad_axis_value) {
    int d = AI(argc, argv, 0);
    double v = plat_pad_axis(d, AI(argc, argv, 1));
    if (d >= 0 && d < 8 && fabs(v) < g_pad_dz[d]) v = 0;
    R_REAL(v);
}
BI(gamepad_noop) { UNUSED_ARGS; return v_undef(); }

BI(mouse_check_button) { int b = AI(argc, argv, 0); R_BOOL(b == 0 ? !g_mcur : (g_mcur & (1 << (b - 1))) != 0); }
BI(mouse_check_button_pressed) { int b = AI(argc, argv, 0); R_BOOL(b > 0 && (g_mcur & (1 << (b - 1))) && !(g_mprev & (1 << (b - 1)))); }
BI(mouse_check_button_released) { int b = AI(argc, argv, 0); R_BOOL(b > 0 && !(g_mcur & (1 << (b - 1))) && (g_mprev & (1 << (b - 1)))); }
BI(mouse_wheel) { UNUSED_ARGS; R_BOOL(0); }

/* ================================================================= arquivos */
const char* fs_save_dir(void) { return plat_save_dir(); }
/* working_directory / program_directory: arquivos incluídos (somente leitura) */
const char* fs_data_prefix(void) { static char b[600]; snprintf(b, sizeof b, "%s/datafiles/", plat_data_dir()); return b; }
/* game_save_id: saves e config */
const char* fs_save_prefix(void) { static char b[600]; snprintf(b, sizeof b, "%s/", plat_save_dir()); return b; }

/* Resolve um nome do jogo para um caminho real. Nomes que já trazem um dos
 * prefixos acima (ou caminho absoluto) são usados como estão. */
static const char* fs_path(const char* name, int for_write) {
    static char buf[2][1024];
    static int k;
    char* p = buf[k++ & 1];
    FILE* f;
    if (!strncmp(name, fs_data_prefix(), strlen(fs_data_prefix())) || !strncmp(name, fs_save_prefix(), strlen(fs_save_prefix()))
        || name[0] == '/' || (name[0] && name[1] == ':')) {
        snprintf(p, 1024, "%s", name);
        return p;
    }
    snprintf(p, 1024, "%s/%s", plat_save_dir(), name);
    if (for_write) return p;
    f = fopen(p, "rb");
    if (f) { fclose(f); return p; }
    snprintf(p, 1024, "%s/datafiles/%s", plat_data_dir(), name);
    return p;
}

BI(file_exists) { R_BOOL(vfs_exists(fs_path(AS(argc, argv, 0), 0))); }
static void ini_cache_drop(void);
BI(file_delete) { ini_cache_drop(); R_BOOL(remove(fs_path(AS(argc, argv, 0), 1)) == 0); }

#define MAX_TF 32
typedef struct { char* data; long len, pos; int used; } TextFile;
static TextFile g_tf[MAX_TF];
BI(file_text_open_read) {
    size_t n;
    char* d = (char*)vfs_read(fs_path(AS(argc, argv, 0), 0), &n);
    int i;
    if (!d) { pt_log("file_text_open_read: não encontrado '%s'", AS(argc, argv, 0)); R_REAL(-1); }
    for (i = 0; i < MAX_TF && g_tf[i].used; i++) {}
    if (i == MAX_TF) { free(d); R_REAL(-1); }
    g_tf[i].data = d;
    g_tf[i].len = (long)n;
    g_tf[i].pos = 0; g_tf[i].used = 1;
    R_REAL(i);
}
static TextFile* tf(int argc, Value* argv) { int i = AI(argc, argv, 0); return (i >= 0 && i < MAX_TF && g_tf[i].used) ? &g_tf[i] : NULL; }
BI(file_text_read_string) {
    TextFile* t = tf(argc, argv);
    long e;
    if (!t) return v_str("");
    e = t->pos;
    while (e < t->len && t->data[e] != '\n' && t->data[e] != '\r') e++;
    { Value r = v_strn(t->data + t->pos, (int)(e - t->pos)); t->pos = e; return r; }
}
BI(file_text_readln) {
    TextFile* t = tf(argc, argv);
    long s, e;
    if (!t) return v_str("");
    s = t->pos; e = s;
    while (e < t->len && t->data[e] != '\n') e++;
    t->pos = e < t->len ? e + 1 : e;
    if (e > s && t->data[e - 1] == '\r') e--;
    return v_strn(t->data + s, (int)(e - s));
}
BI(file_text_eof) { TextFile* t = tf(argc, argv); R_BOOL(!t || t->pos >= t->len); }
BI(file_text_close) { TextFile* t = tf(argc, argv); if (t) { free(t->data); memset(t, 0, sizeof *t); } return v_undef(); }
/* file_find_*: junta as entradas da pasta de saves e de datafiles que casam com a máscara */
static char** g_found; static int g_nfound, g_ifound, g_capfound;
static char g_find_pat[256]; static int g_find_dirs;
static int wild(const char* p, const char* s) {
    if (!*p) return !*s;
    if (*p == '*') return wild(p + 1, s) || (*s && wild(p, s + 1));
    if (*s && (*p == '?' || ((*p | 32) == (*s | 32)))) return wild(p + 1, s + 1);
    return 0;
}
static void find_cb(const char* name, int is_dir, void* ud) {
    int i;
    (void)ud;
    if (is_dir && !g_find_dirs) return;
    if (!wild(g_find_pat, name)) return;
    for (i = 0; i < g_nfound; i++) if (!strcmp(g_found[i], name)) return;
    if (g_nfound == g_capfound) { g_capfound = g_capfound ? g_capfound * 2 : 32; g_found = (char**)pt_realloc(g_found, sizeof(char*) * (size_t)g_capfound); }
    g_found[g_nfound++] = sdup_any(name);
}
static void find_reset(void) { int i; for (i = 0; i < g_nfound; i++) free(g_found[i]); g_nfound = g_ifound = 0; }
BI(file_find_first) {
    const char* mask = AS(argc, argv, 0);
    const char* slash = strrchr(mask, '/');
    char sub[768] = "", dir[1100];
    find_reset();
    if (!slash) slash = strrchr(mask, '\\');
    if (slash) { snprintf(sub, sizeof sub, "%.*s", (int)(slash - mask), mask); strncpy(g_find_pat, slash + 1, sizeof g_find_pat - 1); }
    else strncpy(g_find_pat, mask, sizeof g_find_pat - 1);
    g_find_dirs = (AI(argc, argv, 1) & 16) != 0;
    /* o jogo pode passar o caminho já com working_directory/game_save_id */
    if (sub[0] && (!strncmp(sub, plat_data_dir(), strlen(plat_data_dir())) || !strncmp(sub, plat_save_dir(), strlen(plat_save_dir()))))
        vfs_list(sub, find_cb, NULL);
    else {
        snprintf(dir, sizeof dir, "%s/%s", plat_save_dir(), sub);
        plat_dir_list(dir, find_cb, NULL);
        snprintf(dir, sizeof dir, "%s/datafiles/%s", plat_data_dir(), sub);
        vfs_list(dir, find_cb, NULL);
    }
    if (g_ifound < g_nfound) return v_str(g_found[g_ifound++]);
    return v_str("");
}
BI(file_find_next) { UNUSED_ARGS; if (g_ifound < g_nfound) return v_str(g_found[g_ifound++]); return v_str(""); }
BI(file_find_close) { UNUSED_ARGS; find_reset(); return v_undef(); }

/* ====================================================================== INI */
typedef struct { char* key; char* val; } IniKey;
typedef struct { char* name; IniKey* keys; int n, cap; } IniSec;
static IniSec* g_ini; static int g_nini, g_capini;
static char g_ini_path[1024];
static int g_ini_open, g_ini_dirty;

static char* sdup(const char* s, int n) { char* p = (char*)pt_malloc((size_t)n + 1); memcpy(p, s, (size_t)n); p[n] = 0; return p; }
static void ini_free(void) {
    int i, k;
    for (i = 0; i < g_nini; i++) {
        for (k = 0; k < g_ini[i].n; k++) { free(g_ini[i].keys[k].key); free(g_ini[i].keys[k].val); }
        free(g_ini[i].keys); free(g_ini[i].name);
    }
    g_nini = 0;
}
static IniSec* ini_sec(const char* name, int create) {
    int i;
    for (i = 0; i < g_nini; i++) if (strcmp(g_ini[i].name, name) == 0) return &g_ini[i];
    if (!create) return NULL;
    if (g_nini == g_capini) { g_capini = g_capini ? g_capini * 2 : 16; g_ini = (IniSec*)pt_realloc(g_ini, sizeof(IniSec) * (size_t)g_capini); }
    memset(&g_ini[g_nini], 0, sizeof(IniSec));
    g_ini[g_nini].name = sdup(name, (int)strlen(name));
    return &g_ini[g_nini++];
}
static IniKey* ini_key(IniSec* s, const char* key, int create) {
    int i;
    if (!s) return NULL;
    for (i = 0; i < s->n; i++) if (strcmp(s->keys[i].key, key) == 0) return &s->keys[i];
    if (!create) return NULL;
    if (s->n == s->cap) { s->cap = s->cap ? s->cap * 2 : 8; s->keys = (IniKey*)pt_realloc(s->keys, sizeof(IniKey) * (size_t)s->cap); }
    s->keys[s->n].key = sdup(key, (int)strlen(key));
    s->keys[s->n].val = sdup("", 0);
    return &s->keys[s->n++];
}
static void trim(const char** s, const char** e) {
    while (*s < *e && (**s == ' ' || **s == '\t')) (*s)++;
    while (*e > *s && ((*e)[-1] == ' ' || (*e)[-1] == '\t' || (*e)[-1] == '\r')) (*e)--;
}
static void ini_parse(const char* text) {
    IniSec* cur = NULL;
    const char* p = text;
    ini_free();
    while (*p) {
        const char* e = strchr(p, '\n');
        const char *a, *b;
        if (!e) e = p + strlen(p);
        a = p; b = e; trim(&a, &b);
        if (b > a && *a == '[') {
            const char* c = memchr(a, ']', (size_t)(b - a));
            if (c) { char* n = sdup(a + 1, (int)(c - a - 1)); cur = ini_sec(n, 1); free(n); }
        } else if (b > a && *a != ';' && *a != '#' && cur) {
            const char* eq = memchr(a, '=', (size_t)(b - a));
            if (eq) {
                const char *ka = a, *kb = eq, *va = eq + 1, *vb = b;
                char* k;
                IniKey* key;
                trim(&ka, &kb); trim(&va, &vb);
                if (vb - va >= 2 && *va == '"' && vb[-1] == '"') { va++; vb--; }
                k = sdup(ka, (int)(kb - ka));
                key = ini_key(cur, k, 1);
                free(k);
                free(key->val); key->val = sdup(va, (int)(vb - va));
            }
        }
        p = *e ? e + 1 : e;
    }
}
static char* ini_serialize(void) {
    size_t cap = 256, len = 0;
    char* out = (char*)pt_malloc(cap);
    int i, k;
#define APPEND(str) do { size_t l_ = strlen(str); while (len + l_ + 1 >= cap) { cap *= 2; out = (char*)pt_realloc(out, cap); } memcpy(out + len, str, l_); len += l_; } while (0)
    for (i = 0; i < g_nini; i++) {
        APPEND("["); APPEND(g_ini[i].name); APPEND("]\r\n");
        for (k = 0; k < g_ini[i].n; k++) { APPEND(g_ini[i].keys[k].key); APPEND("=\""); APPEND(g_ini[i].keys[k].val); APPEND("\"\r\n"); }
    }
    out[len] = 0;
    return out;
#undef APPEND
}
static char* g_ini_cache;
static char g_ini_cpath[700];
static void ini_cache_drop(void) { free(g_ini_cache); g_ini_cache = NULL; }
BI(ini_open) {
    const char* path = fs_path(AS(argc, argv, 0), 0);
    strncpy(g_ini_path, fs_path(AS(argc, argv, 0), 1), sizeof g_ini_path - 1);
    /* o jogo abre o mesmo ini muitas vezes (cada leitura no HD do PS3 ~17 ms): guarda o texto do
     * último arquivo lido; ini_close que grava atualiza a cópia */
    if (strcmp(path, g_ini_cpath) || !g_ini_cache) {
        free(g_ini_cache);
        g_ini_cache = (char*)vfs_read(path, NULL);
        snprintf(g_ini_cpath, sizeof g_ini_cpath, "%s", path);
    }
    ini_parse(g_ini_cache ? g_ini_cache : "");
    g_ini_open = 1; g_ini_dirty = 0;
    return v_undef();
}
BI(ini_open_from_string) { ini_parse(AS(argc, argv, 0)); g_ini_path[0] = 0; g_ini_open = 1; g_ini_dirty = 0; return v_undef(); }
BI(ini_close) {
    char* s = ini_serialize();
    Value r = v_str(s);
    UNUSED_ARGS;
    if (g_ini_path[0] && g_ini_dirty) {
        FILE* f = fopen(g_ini_path, "wb");
        if (f) { fwrite(s, 1, strlen(s), f); fclose(f); plat_save_changed(); }
        else pt_log("ini_close: não consegui gravar %s", g_ini_path);
        free(g_ini_cache); g_ini_cache = NULL;   /* relê na próxima abertura */
    }
    free(s);
    ini_free();
    g_ini_open = 0;
    return r;
}
BI(ini_read_string) {
    IniKey* k = ini_key(ini_sec(AS(argc, argv, 0), 0), AS(argc, argv, 1), 0);
    return k ? v_str(k->val) : v_copy(AV(argc, argv, 2));
}
BI(ini_read_real) {
    IniKey* k = ini_key(ini_sec(AS(argc, argv, 0), 0), AS(argc, argv, 1), 0);
    if (!k) R_REAL(AR(argc, argv, 2));
    R_REAL(atof(k->val));
}
BI(ini_write_string) {
    IniKey* k = ini_key(ini_sec(AS(argc, argv, 0), 1), AS(argc, argv, 1), 1);
    const char* v = AS(argc, argv, 2);
    free(k->val); k->val = sdup(v, (int)strlen(v));
    g_ini_dirty = 1;
    return v_undef();
}
BI(ini_write_real) {
    IniKey* k = ini_key(ini_sec(AS(argc, argv, 0), 1), AS(argc, argv, 1), 1);
    char buf[64];
    double d = AR(argc, argv, 2);
    if (d == floor(d) && fabs(d) < 1e15) snprintf(buf, sizeof buf, "%.0f", d); else snprintf(buf, sizeof buf, "%.6f", d);
    free(k->val); k->val = sdup(buf, (int)strlen(buf));
    g_ini_dirty = 1;
    return v_undef();
}
BI(ini_section_exists) { R_BOOL(ini_sec(AS(argc, argv, 0), 0) != NULL); }
BI(ini_section_delete) {
    IniSec* s = ini_sec(AS(argc, argv, 0), 0);
    int k;
    if (!s) return v_undef();
    for (k = 0; k < s->n; k++) { free(s->keys[k].key); free(s->keys[k].val); }
    free(s->keys); free(s->name);
    memmove(s, s + 1, sizeof(IniSec) * (size_t)(g_nini - (s - g_ini) - 1));
    g_nini--;
    g_ini_dirty = 1;
    return v_undef();
}

/* ================================================================== buffers */
#define MAX_BUF 64
typedef struct { uint8_t* d; int size, pos, type, align, used; } Buf;
static Buf g_buf[MAX_BUF];
enum { B_FIXED = 0, B_GROW = 1, B_WRAP = 2, B_FAST = 3 };
static Buf* bf(int argc, Value* argv) { int i = AI(argc, argv, 0); return (i >= 0 && i < MAX_BUF && g_buf[i].used) ? &g_buf[i] : NULL; }
static int tsz(int t) { switch (t) { case 1: case 2: case 10: return 1; case 3: case 4: case 7: return 2; case 9: case 12: return 8; case 11: case 13: return 0; default: return 4; } }
static int bufnew(int size, int type, int align) {
    int i;
    for (i = 0; i < MAX_BUF && g_buf[i].used; i++) {}
    if (i == MAX_BUF) return -1;
    g_buf[i].d = (uint8_t*)pt_calloc((size_t)(size > 0 ? size : 1), 1);
    g_buf[i].size = size; g_buf[i].pos = 0; g_buf[i].type = type; g_buf[i].align = align > 0 ? align : 1; g_buf[i].used = 1;
    return i;
}
static int ensure(Buf* b, int need) {
    if (need <= b->size) return 1;
    if (b->type != B_GROW) return 0;
    { int ns = b->size ? b->size : 64; while (ns < need) ns *= 2; b->d = (uint8_t*)pt_realloc(b->d, (size_t)ns); memset(b->d + b->size, 0, (size_t)(ns - b->size)); b->size = ns; }
    return 1;
}
/* GM grava little-endian; mantemos LE nos dados dos saves para compatibilidade */
static void put(Buf* b, int at, int t, Value v) {
    uint8_t* p;
    int n = tsz(t);
    if (t == 11 || t == 13) {
        GMString* s = v_to_gms(v);
        int len = s->len + (t == 11 ? 1 : 0);
        if (ensure(b, at + len)) { memcpy(b->d + at, s->s, (size_t)len); }
        v_decref(v_str_take(s));
        return;
    }
    if (!ensure(b, at + n)) return;
    p = b->d + at;
    switch (t) {
    case 1: case 2: case 10: p[0] = (uint8_t)v_to_int64(v); break;
    case 3: case 4: case 7: { uint16_t x = (uint16_t)v_to_int64(v); p[0] = (uint8_t)x; p[1] = (uint8_t)(x >> 8); break; }
    case 5: case 6: { uint32_t x = (uint32_t)v_to_int64(v); int i; for (i = 0; i < 4; i++) p[i] = (uint8_t)(x >> (8 * i)); break; }
    case 8: { float f = (float)v_to_real(v); uint32_t x; int i; memcpy(&x, &f, 4); for (i = 0; i < 4; i++) p[i] = (uint8_t)(x >> (8 * i)); break; }
    case 9: { double d = v_to_real(v); uint64_t x; int i; memcpy(&x, &d, 8); for (i = 0; i < 8; i++) p[i] = (uint8_t)(x >> (8 * i)); break; }
    case 12: { uint64_t x = (uint64_t)v_to_int64(v); int i; for (i = 0; i < 8; i++) p[i] = (uint8_t)(x >> (8 * i)); break; }
    }
}
static Value get(Buf* b, int at, int* adv, int t) {
    const uint8_t* p = b->d + at;
    int n = tsz(t);
    uint64_t x = 0;
    int i;
    if (t == 11 || t == 13) {
        int e = at;
        while (e < b->size && b->d[e]) e++;
        *adv = e - at + (t == 11 ? 1 : 0);
        return v_strn((const char*)p, e - at);
    }
    *adv = n;
    if (at + n > b->size) return v_undef();
    for (i = 0; i < n; i++) x |= (uint64_t)p[i] << (8 * i);
    switch (t) {
    case 1: case 10: return v_real((double)(uint8_t)x);
    case 2: return v_real((double)(int8_t)x);
    case 3: return v_real((double)(uint16_t)x);
    case 4: return v_real((double)(int16_t)x);
    case 5: return v_real((double)(uint32_t)x);
    case 6: return v_real((double)(int32_t)x);
    case 8: { uint32_t u = (uint32_t)x; float f; memcpy(&f, &u, 4); return v_real(f); }
    case 9: { double d; memcpy(&d, &x, 8); return v_real(d); }
    case 12: return v_int64((int64_t)x);
    }
    return v_real(0);
}
BI(buffer_create) { R_REAL(bufnew(AI(argc, argv, 0), AI(argc, argv, 1), AI(argc, argv, 2))); }
BI(buffer_delete) { Buf* b = bf(argc, argv); if (b) { free(b->d); memset(b, 0, sizeof *b); } return v_undef(); }
BI(buffer_write) {
    Buf* b = bf(argc, argv);
    int t = AI(argc, argv, 1);
    if (!b) R_REAL(-1);
    if (b->align > 1 && tsz(t) > 0) b->pos = (b->pos + b->align - 1) / b->align * b->align;
    put(b, b->pos, t, AV(argc, argv, 2));
    if (t == 11 || t == 13) { GMString* s = v_to_gms(AV(argc, argv, 2)); b->pos += s->len + (t == 11); v_decref(v_str_take(s)); }
    else b->pos += tsz(t);
    R_REAL(0);
}
BI(buffer_read) {
    Buf* b = bf(argc, argv);
    int t = AI(argc, argv, 1), adv = 0;
    Value r;
    if (!b) return v_undef();
    if (b->align > 1 && tsz(t) > 0) b->pos = (b->pos + b->align - 1) / b->align * b->align;
    r = get(b, b->pos, &adv, t);
    b->pos += adv;
    return r;
}
BI(buffer_poke) { Buf* b = bf(argc, argv); if (b) put(b, AI(argc, argv, 1), AI(argc, argv, 2), AV(argc, argv, 3)); return v_undef(); }
BI(buffer_seek) {
    Buf* b = bf(argc, argv);
    int base = AI(argc, argv, 1), off = AI(argc, argv, 2);
    if (!b) return v_undef();
    b->pos = (base == 0 ? 0 : base == 1 ? b->pos : b->size) + off;
    if (b->pos < 0) b->pos = 0;
    return v_undef();
}
BI(buffer_tell) { Buf* b = bf(argc, argv); R_REAL(b ? b->pos : -1); }
BI(buffer_get_size) { Buf* b = bf(argc, argv); R_REAL(b ? b->size : 0); }
BI(buffer_get_address) { Buf* b = bf(argc, argv); return v_ptr(b ? b->d : NULL); }
BI(buffer_resize) { Buf* b = bf(argc, argv); int n = AI(argc, argv, 1); if (b && n > 0) { int t = b->type; b->type = B_GROW; ensure(b, n); b->type = t; b->size = n; } return v_undef(); }
BI(buffer_fill) {
    Buf* b = bf(argc, argv);
    int off = AI(argc, argv, 1), t = AI(argc, argv, 2), size = AI(argc, argv, 4), n = tsz(t), i;
    if (!b || n <= 0) return v_undef();
    for (i = off; i + n <= off + size && i + n <= b->size; i += n) put(b, i, t, AV(argc, argv, 3));
    return v_undef();
}
BI(buffer_copy) {
    Buf* s = bf(argc, argv);
    int so = AI(argc, argv, 1), n = AI(argc, argv, 2), di = AI(argc, argv, 3), dof = AI(argc, argv, 4);
    Buf* d = (di >= 0 && di < MAX_BUF && g_buf[di].used) ? &g_buf[di] : NULL;
    if (!s || !d || n <= 0 || so + n > s->size || !ensure(d, dof + n)) return v_undef();
    memmove(d->d + dof, s->d + so, (size_t)n);
    return v_undef();
}
BI(buffer_save) {
    Buf* b = bf(argc, argv);
    FILE* f;
    if (!b) return v_undef();
    ini_cache_drop();
    f = fopen(fs_path(AS(argc, argv, 1), 1), "wb");
    if (f) { fwrite(b->d, 1, (size_t)b->size, f); fclose(f); plat_save_changed(); }
    else pt_log("buffer_save: não consegui gravar %s", fs_path(AS(argc, argv, 1), 1));
    return v_undef();
}
BI(buffer_load) {
    size_t n;
    uint8_t* d = vfs_read(fs_path(AS(argc, argv, 0), 0), &n);
    int id;
    if (!d) R_REAL(-1);
    id = bufnew((int)n, B_GROW, 1);
    if (id >= 0) memcpy(g_buf[id].d, d, n);
    free(d);
    R_REAL(id);
}
/* ---- saves assíncronos: executados na hora; o evento Async Save/Load dispara no próximo frame ---- */
static char g_group[128];
static int g_group_on, g_async_next = 1;
#define MAX_ASYNC 64
static struct { int id, status; } g_async[MAX_ASYNC];
static int g_nasync;
static double g_async_load = -1;

static const char* async_path(const char* name, int for_write) {
    static char b[1100];
    char dir[1100];
    if (!g_group_on || !g_group[0]) return fs_path(name, for_write);
    snprintf(dir, sizeof dir, "%s/%s", plat_save_dir(), g_group);
    CreateDirectoryCompat(dir);
    snprintf(b, sizeof b, "%s/%s", dir, name);
    return b;
}
static int async_queue(int status) {
    int id = g_async_next++;
    if (g_nasync < MAX_ASYNC) { g_async[g_nasync].id = id; g_async[g_nasync].status = status; g_nasync++; }
    return id;
}
static int g_group_status = 1;
BI(buffer_async_group_begin) { strncpy(g_group, AS(argc, argv, 0), sizeof g_group - 1); g_group_on = 1; g_group_status = 1; return v_undef(); }
BI(buffer_async_group_end) { UNUSED_ARGS; g_group_on = 0; R_REAL(async_queue(g_group_status)); }
BI(buffer_save_async) {
    Buf* b = bf(argc, argv);
    int off = AI(argc, argv, 2), size = AI(argc, argv, 3);
    FILE* f;
    int ok = 0;
    if (b) {
        if (size <= 0 || off + size > b->size) size = b->size - off;
        ini_cache_drop();
        f = fopen(async_path(AS(argc, argv, 1), 1), "wb");
        if (f) { ok = fwrite(b->d + off, 1, (size_t)size, f) == (size_t)size; fclose(f); }
        if (ok) plat_save_changed();
        else pt_log("buffer_save_async: não consegui gravar %s", async_path(AS(argc, argv, 1), 1));
    }
    if (!ok) g_group_status = 0;
    if (g_group_on) R_REAL(0);
    R_REAL(async_queue(ok));
}
BI(buffer_load_async) {
    Buf* b = bf(argc, argv);
    int off = AI(argc, argv, 2), ok = 0;
    FILE* f = fopen(async_path(AS(argc, argv, 1), 0), "rb");
    if (f && b) {
        long n;
        fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
        if (ensure(b, off + (int)n) || b->type == B_GROW) {
            if (off + n > b->size) { int t = b->type; b->type = B_GROW; ensure(b, off + (int)n); b->type = t; }
            ok = fread(b->d + off, 1, (size_t)n, f) == (size_t)n;
        }
    }
    if (f) fclose(f);
    if (!ok) g_group_status = 0;
    if (g_group_on) R_REAL(0);
    R_REAL(async_queue(ok));
}
double async_load_value(void) { return g_async_load; }
/* chamado pelo loop no começo do frame */
void async_dispatch(void) {
    int i, n = g_nasync;
    for (i = 0; i < n; i++) {
        Value a[3], m = builtin_call(builtin_find("ds_map_create"), 0, NULL);
        a[0] = m; a[1] = v_str("id"); a[2] = v_real(g_async[i].id);
        v_decref(builtin_call(builtin_find("ds_map_set"), 3, a)); v_decref(a[1]);
        a[1] = v_str("status"); a[2] = v_bool(g_async[i].status);
        v_decref(builtin_call(builtin_find("ds_map_set"), 3, a)); v_decref(a[1]);
        g_async_load = v_to_real(m);
        event_run_all(EV_OTHER, OTHER_ASYNC_SAVELOAD);
        v_decref(builtin_call(builtin_find("ds_map_destroy"), 1, &m));
        g_async_load = -1;
    }
    memmove(g_async, g_async + n, sizeof(g_async[0]) * (size_t)(g_nasync - n));
    g_nasync -= n;
}

/* ============================================================ janela/display */
BI(window_get_width) { UNUSED_ARGS; R_REAL(g_pkg.window_w); }
BI(window_get_height) { UNUSED_ARGS; R_REAL(g_pkg.window_h); }
BI(window_get_x) { UNUSED_ARGS; R_REAL(0); }
BI(window_get_y) { UNUSED_ARGS; R_REAL(0); }
BI(window_get_fullscreen) { UNUSED_ARGS; R_BOOL(0); }
BI(window_has_focus) { UNUSED_ARGS; R_BOOL(1); }
BI(window_get_caption) { UNUSED_ARGS; return v_str(g_pkg.game_name); }
BI(window_get_cursor) { UNUSED_ARGS; R_REAL(0); }
BI(window_handle) { UNUSED_ARGS; return v_ptr(NULL); }
BI(window_mouse_get_x) { UNUSED_ARGS; R_REAL(input_mouse_x()); }
BI(window_mouse_get_y) { UNUSED_ARGS; R_REAL(input_mouse_y()); }
BI(window_noop) { UNUSED_ARGS; return v_undef(); }
BI(display_get_width) { UNUSED_ARGS; R_REAL(1280); }
BI(display_get_height) { UNUSED_ARGS; R_REAL(720); }
BI(display_get_dpi_x) { UNUSED_ARGS; R_REAL(96); }
BI(display_mouse_get_x) { UNUSED_ARGS; R_REAL(input_mouse_x()); }
BI(display_mouse_get_y) { UNUSED_ARGS; R_REAL(input_mouse_y()); }
BI(device_mouse_x_to_gui) { UNUSED_ARGS; R_REAL(input_mouse_x()); }
BI(device_mouse_y_to_gui) { UNUSED_ARGS; R_REAL(input_mouse_y()); }

/* ==================================================================== datas */
/* GM: dias desde 30/12/1899 */
BI(json_parse) { return json_parse_text(AS(argc, argv, 0)); }
BI(json_stringify) { return json_stringify_value(AV(argc, argv, 0)); }
BI(date_current_datetime) { UNUSED_ARGS; R_REAL((double)time(NULL) / 86400.0 + 25569.0); }
static struct tm dt(int argc, Value* argv) {
    time_t t = (time_t)((AR(argc, argv, 0) - 25569.0) * 86400.0 + 0.5);
    struct tm r;
    struct tm* p = gmtime(&t);
    if (p) r = *p; else memset(&r, 0, sizeof r);
    return r;
}
BI(date_get_year) { R_REAL(dt(argc, argv).tm_year + 1900); }
BI(date_get_month) { R_REAL(dt(argc, argv).tm_mon + 1); }
BI(date_get_day) { R_REAL(dt(argc, argv).tm_mday); }
BI(date_get_minute) { R_REAL(dt(argc, argv).tm_min); }
BI(date_get_second) { R_REAL(dt(argc, argv).tm_sec); }

const BuiltinEntry bi_io_tab[] = {
    REG(keyboard_check), REG(keyboard_check_pressed), REG(keyboard_check_released), REG(keyboard_check_direct),
    REG(keyboard_key_release),
    REG(gamepad_is_connected), REG(gamepad_get_device_count), REG(gamepad_button_check),
    REG(gamepad_button_check_pressed), REG(gamepad_button_check_released), REG(gamepad_axis_value),
    REG(gamepad_set_axis_deadzone), REGN("gamepad_set_vibration", gamepad_noop),
    REG(mouse_check_button), REG(mouse_check_button_pressed), REG(mouse_check_button_released),
    REGN("mouse_wheel_up", mouse_wheel), REGN("mouse_wheel_down", mouse_wheel),
    REG(file_exists), REG(file_delete), REG(file_text_open_read), REG(file_text_read_string), REG(file_text_readln),
    REG(file_text_eof), REG(file_text_close), REG(file_find_first), REG(file_find_next), REG(file_find_close),
    REG(ini_open), REG(ini_open_from_string), REG(ini_close), REG(ini_read_string), REG(ini_read_real),
    REG(ini_write_string), REG(ini_write_real), REG(ini_section_exists), REG(ini_section_delete),
    REG(buffer_create), REG(buffer_delete), REG(buffer_write), REG(buffer_read), REG(buffer_poke), REG(buffer_seek),
    REG(buffer_tell), REG(buffer_get_size), REG(buffer_get_address), REG(buffer_resize), REG(buffer_fill),
    REG(buffer_copy), REG(buffer_save), REG(buffer_load),
    REG(buffer_save_async), REG(buffer_load_async), REG(buffer_async_group_begin), REG(buffer_async_group_end),
    REG(window_get_width), REG(window_get_height), REG(window_get_x), REG(window_get_y), REG(window_get_fullscreen),
    REG(window_has_focus), REG(window_get_caption), REG(window_get_cursor), REG(window_handle),
    REG(window_mouse_get_x), REG(window_mouse_get_y),
    REGN("window_set_fullscreen", window_noop), REGN("window_set_size", window_noop),
    REGN("window_set_position", window_noop), REGN("window_center", window_noop),
    REGN("window_set_cursor", window_noop), REGN("window_set_rectangle", window_noop),
    REG(display_get_width), REG(display_get_height), REG(display_get_dpi_x), REGN("display_reset", window_noop),
    REG(display_mouse_get_x), REG(display_mouse_get_y), REG(device_mouse_x_to_gui), REG(device_mouse_y_to_gui),
    REG(json_parse), REG(json_stringify), REG(date_current_datetime), REG(date_get_year), REG(date_get_month), REG(date_get_day), REG(date_get_minute),
    REG(date_get_second),
    { NULL, NULL }
};
