/* SPDX-License-Identifier: GPL-3.0-or-later
 * Backend "nulo" (POSIX, sem vídeo nem som): roda a lógica do jogo para testes automáticos.
 * Usado para validar o núcleo em PowerPC64 big-endian no qemu (tools/ps3/test_be.sh), já que
 * o console não tem emulador disponível aqui.
 *   ptrun_null --data DIR --save DIR --frames N [--press FRAME:VK:DUR]... */
#define _POSIX_C_SOURCE 200809L
#include <dirent.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include "../platform.h"
#include "../../core/common.h"
#include "../../core/pkg.h"
#include "../../core/inst.h"
#include "../../core/vm.h"
#include "../../core/game.h"
#include "../../core/draw.h"
#include "../../core/texmgr.h"
#include "../../core/vfs.h"

void input_frame_begin(void);
void builtins_resolve(void);

static char g_data[512] = "out/pkg", g_save[512] = "out/save_null";
static long g_fno;
#define MAX_PRESS 64
static struct { long f; int vk, d; } g_press[MAX_PRESS];
static int g_np;

/* ---- gráficos nulos: guardam só o tamanho ---- */
struct GfxTex { int w, h; };
int gfx_init(int gw, int gh, int ww, int wh, const char* t) { (void)gw; (void)gh; (void)ww; (void)wh; (void)t; return 1; }
void gfx_shutdown(void) {}
GfxTex* gfx_tex_create(int w, int h, const uint8_t* rgba) { GfxTex* t = (GfxTex*)pt_calloc(1, sizeof *t); (void)rgba; t->w = w; t->h = h; return t; }
GfxTex* gfx_tex_create_mapped(int w, int h, uint8_t** pixels, int* pitch, int* argb) {
    (void)w; (void)h; (void)pixels; (void)pitch; (void)argb; return NULL;
}
void gfx_tex_mapped_done(GfxTex* t) { (void)t; }
void gfx_reclaim(void) {}
int gfx_fx_supported(void) { return 0; }
void gfx_fx(const float* k, const float* a, float phase) { (void)k; (void)a; (void)phase; }
int gfx_palswap_supported(void) { return 0; }
void gfx_palswap(GfxTex* pal, const float* p, float nrows) { (void)pal; (void)p; (void)nrows; }
GfxTex* gfx_tex_create_dxt5(int w, int h, const uint8_t* b) { (void)b; return gfx_tex_create(w, h, NULL); }
GfxTex* gfx_target_create(int w, int h) { return gfx_tex_create(w, h, NULL); }
void gfx_tex_destroy(GfxTex* t) { free(t); }
void gfx_tex_size(GfxTex* t, int* w, int* h) { *w = t ? t->w : 0; *h = t ? t->h : 0; }
void gfx_set_target(GfxTex* t) { (void)t; }
void gfx_clear(uint8_t r, uint8_t g, uint8_t b, uint8_t a) { (void)r; (void)g; (void)b; (void)a; }
void gfx_set_blend(int m) { (void)m; }
void gfx_set_clip(int on, int x, int y, int w, int h) { (void)on; (void)x; (void)y; (void)w; (void)h; }
void gfx_triangles(GfxTex* t, const GfxVert* v, int n) { (void)t; (void)v; (void)n; }
void gfx_present(void) {}
void gfx_skip_next_present(void) {}
void gfx_set_transform(const float m[6]) { (void)m; }
void gfx_set_blend_ext(int s, int d) { (void)s; (void)d; }
void gfx_set_blend_enable(int on) { (void)on; }
void gfx_set_colormask(int r, int g, int b, int a) { (void)r; (void)g; (void)b; (void)a; }
void gfx_set_alphatest(int on, float ref) { (void)on; (void)ref; }
void gfx_set_texfilter(int l) { (void)l; }
GfxShader* gfx_shader_create(const char* vs, const char* fs, char* err, int n) { (void)vs; (void)fs; snprintf(err, (size_t)n, "nulo"); return NULL; }
void gfx_shader_use(GfxShader* s) { (void)s; }
int gfx_shader_uniform(GfxShader* s, const char* n) { (void)s; (void)n; return -1; }
int gfx_shader_sampler(GfxShader* s, const char* n) { (void)s; (void)n; return -1; }
void gfx_shader_set_f(int l, int c, const float* v, int n) { (void)l; (void)c; (void)v; (void)n; }
void gfx_shader_set_i(int l, int c, const int* v, int n) { (void)l; (void)c; (void)v; (void)n; }
void gfx_texture_stage(int s, GfxTex* t) { (void)s; (void)t; }
int gfx_read_screen(uint8_t* p) { (void)p; return 0; }

/* ---- entrada roteirizada ---- */
int plat_poll(void) { return 1; }
int plat_key_down(int vk) {
    int i;
    for (i = 0; i < g_np; i++)
        if (g_press[i].vk == vk && g_fno >= g_press[i].f && g_fno < g_press[i].f + g_press[i].d) return 1;
    return 0;
}
int plat_pad_button(int pad, int btn) { (void)pad; (void)btn; return 0; }
double plat_pad_axis(int pad, int axis) { (void)pad; (void)axis; return 0; }
int plat_pad_connected(int pad) { (void)pad; return 0; }
void plat_mouse(double* x, double* y, int* b) { *x = *y = 0; *b = 0; }

/* ---- tempo/arquivos ---- */
int64_t plat_time_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000; }
void plat_sleep_us(int64_t us) { (void)us; }
const char* plat_data_dir(void) { return g_data; }
const char* plat_save_dir(void) { return g_save; }
const char* plat_cache_dir(void) { return NULL; }
void plat_save_changed(void) {}
int plat_dir_list(const char* dir, PlatDirCb cb, void* ud) {
    DIR* d = opendir(dir);
    struct dirent* e;
    if (!d) return 0;
    while ((e = readdir(d)) != NULL) {
        char p[1200];
        struct stat st;
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        cb(e->d_name, stat(p, &st) == 0 && S_ISDIR(st.st_mode), ud);
    }
    closedir(d);
    return 1;
}

struct PlatMutex { pthread_mutex_t m; };
typedef struct { void (*fn)(void*); void* arg; } ThrArg;
static void* thr_entry(void* p) { ThrArg a = *(ThrArg*)p; free(p); a.fn(a.arg); return NULL; }
int plat_thread_start(void (*fn)(void*), void* arg) {
    pthread_t t;
    ThrArg* a = (ThrArg*)pt_malloc(sizeof *a);
    a->fn = fn; a->arg = arg;
    if (pthread_create(&t, NULL, thr_entry, a) != 0) { free(a); return 0; }
    pthread_detach(t);
    return 1;
}
PlatMutex* plat_mutex_create(void) { PlatMutex* m = (PlatMutex*)pt_calloc(1, sizeof *m); pthread_mutex_init(&m->m, NULL); return m; }
void plat_mutex_lock(PlatMutex* m) { pthread_mutex_lock(&m->m); }
void plat_mutex_unlock(PlatMutex* m) { pthread_mutex_unlock(&m->m); }

int main(int argc, char** argv) {
    long max = 600;
    int i;
    char path[600];
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--data") && i + 1 < argc) strncpy(g_data, argv[++i], sizeof g_data - 1);
        else if (!strcmp(argv[i], "--save") && i + 1 < argc) strncpy(g_save, argv[++i], sizeof g_save - 1);
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc) max = atol(argv[++i]);
        else if (!strcmp(argv[i], "--press") && i + 1 < argc && g_np < MAX_PRESS) {
            long f = 0; int vk = 0, d = 2;
            if (sscanf(argv[++i], "%ld:%d:%d", &f, &vk, &d) >= 2) { g_press[g_np].f = f; g_press[g_np].vk = vk; g_press[g_np].d = d; g_np++; }
        }
    }
    mkdir(g_save, 0755);
    snprintf(path, sizeof path, "%s/runtime.log", g_save);
    pt_log_open(path);
    if (!vfs_mount(g_data)) pt_fatal("sem dados do jogo em %s (pasta ou .zip)", g_data);
    snprintf(path, sizeof path, "%s/game.ptp", g_data);
    if (!pkg_load(path)) pt_fatal("sem pacote em %s", path);
    inst_system_init();
    builtins_resolve();
    gfx_init(g_pkg.window_w, g_pkg.window_h, 0, 0, "");
    tex_init((int64_t)256 << 20);
    draw_init(g_pkg.window_w, g_pkg.window_h);
    game_init();
    for (g_fno = 0; g_fno < max && !g_game.quit; g_fno++) {
        input_frame_begin();
        game_step();
    }
    pt_log("fim: %ld frames", g_fno);
    return 0;
}
