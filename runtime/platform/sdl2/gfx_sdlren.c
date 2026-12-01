/* SPDX-License-Identifier: GPL-3.0-or-later
 * Backend gráfico alternativo do PC: SDL_Renderer (Direct3D/software). Sem shaders.
 * Útil em máquinas sem OpenGL 2.1; compile com "build_pc.bat sdlren". */
#define SDL_MAIN_HANDLED
#include <SDL.h>
#include "../platform.h"
#include "../../core/common.h"
#include "gfx_sdl.h"

struct GfxTex { SDL_Texture* t; int w, h; };

static SDL_Window* g_win;
static SDL_Renderer* g_ren;
static SDL_Texture* g_screen;
static int g_gw, g_gh;
static SDL_BlendMode g_sdl_blend = SDL_BLENDMODE_BLEND;
static float g_m[6] = { 1, 0, 0, 1, 0, 0 };

SDL_Window* gfx_sdl_window(void) { return g_win; }

/* Batcher: triângulos seguidos com a mesma textura e o mesmo blend viram uma única
 * chamada SDL_RenderGeometry. Qualquer mudança de estado esvazia o lote antes. */
#define BATCH_MAX (6 * 4096)
static SDL_Vertex g_bv[BATCH_MAX];
static int g_bn;
static SDL_Texture* g_btex;
static SDL_BlendMode g_bblend;
static void flush(void) {
    if (!g_bn) return;
    if (g_btex) { if (SDL_SetTextureBlendMode(g_btex, g_bblend) != 0) SDL_SetTextureBlendMode(g_btex, SDL_BLENDMODE_BLEND); }
    else SDL_SetRenderDrawBlendMode(g_ren, g_bblend);
    SDL_RenderGeometry(g_ren, g_btex, g_bv, g_bn, NULL, 0);
    g_bn = 0;
}

int gfx_init(int game_w, int game_h, int win_w, int win_h, const char* title) {
    Uint32 flags = SDL_WINDOW_RESIZABLE;
    if (getenv("PT_HEADLESS")) flags |= SDL_WINDOW_HIDDEN;
    g_gw = game_w; g_gh = game_h;
    g_win = SDL_CreateWindow(title, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, win_w, win_h, flags);
    if (!g_win) { pt_log("SDL_CreateWindow: %s", SDL_GetError()); return 0; }
    g_ren = SDL_CreateRenderer(g_win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_TARGETTEXTURE);
    if (!g_ren) {
        pt_log("renderer acelerado indisponível (%s); usando software", SDL_GetError());
        g_ren = SDL_CreateRenderer(g_win, -1, SDL_RENDERER_SOFTWARE | SDL_RENDERER_TARGETTEXTURE);
    }
    if (!g_ren) { pt_log("SDL_CreateRenderer: %s", SDL_GetError()); return 0; }
    {
        SDL_RendererInfo info;
        SDL_GetRendererInfo(g_ren, &info);
        pt_log("renderer: %s (textura máx %dx%d), sem shaders", info.name, info.max_texture_width, info.max_texture_height);
    }
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");  /* só a tela final usa filtro linear */
    g_screen = SDL_CreateTexture(g_ren, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_TARGET, game_w, game_h);
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
    SDL_SetRenderTarget(g_ren, g_screen);
    return 1;
}

void gfx_shutdown(void) {
    if (g_screen) SDL_DestroyTexture(g_screen);
    if (g_ren) SDL_DestroyRenderer(g_ren);
    if (g_win) SDL_DestroyWindow(g_win);
}

GfxTex* gfx_tex_create(int w, int h, const uint8_t* rgba) {
    GfxTex* t = (GfxTex*)pt_calloc(1, sizeof(GfxTex));
    t->t = SDL_CreateTexture(g_ren, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STATIC, w, h);
    if (!t->t) { pt_log_once("texfail", "SDL_CreateTexture falhou: %s", SDL_GetError()); free(t); return NULL; }
    t->w = w; t->h = h;
    if (rgba) SDL_UpdateTexture(t->t, NULL, rgba, w * 4);
    SDL_SetTextureBlendMode(t->t, SDL_BLENDMODE_BLEND);
    return t;
}
GfxTex* gfx_tex_create_mapped(int w, int h, uint8_t** pixels, int* pitch, int* argb) {
    (void)w; (void)h; (void)pixels; (void)pitch; (void)argb; return NULL;
}
void gfx_tex_mapped_done(GfxTex* t) { (void)t; }
void gfx_reclaim(void) {}
int gfx_fx_supported(void) { return 0; }
void gfx_fx(const float* k, const float* a, float phase) { (void)k; (void)a; (void)phase; }
int gfx_palswap_supported(void) { return 0; }
void gfx_palswap(GfxTex* pal, const float* p, float nrows) { (void)pal; (void)p; (void)nrows; }
GfxTex* gfx_tex_create_dxt5(int w, int h, const uint8_t* b) { (void)w; (void)h; (void)b; return NULL; }
GfxTex* gfx_target_create(int w, int h) {
    GfxTex* t = (GfxTex*)pt_calloc(1, sizeof(GfxTex));
    SDL_Texture* prev;
    flush();
    prev = SDL_GetRenderTarget(g_ren);
    t->t = SDL_CreateTexture(g_ren, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_TARGET, w, h);
    if (!t->t) { pt_log_once("tgtfail", "surface falhou: %s", SDL_GetError()); free(t); return NULL; }
    t->w = w; t->h = h;
    SDL_SetTextureBlendMode(t->t, SDL_BLENDMODE_BLEND);
    SDL_SetRenderTarget(g_ren, t->t);
    SDL_SetRenderDrawColor(g_ren, 0, 0, 0, 0);
    SDL_RenderClear(g_ren);
    SDL_SetRenderTarget(g_ren, prev);
    return t;
}
void gfx_tex_destroy(GfxTex* t) { if (t) { flush(); SDL_DestroyTexture(t->t); free(t); } }
void gfx_tex_size(GfxTex* t, int* w, int* h) { *w = t ? t->w : 0; *h = t ? t->h : 0; }
void gfx_set_target(GfxTex* t) { flush(); SDL_SetRenderTarget(g_ren, t ? t->t : g_screen); }
void gfx_clear(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    flush();
    SDL_SetRenderDrawBlendMode(g_ren, SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(g_ren, r, g, b, a);
    SDL_RenderClear(g_ren);
}
void gfx_set_blend(int mode) {
    switch (mode) {
    case GFX_BLEND_ADD: g_sdl_blend = SDL_BLENDMODE_ADD; break;
    case GFX_BLEND_SUBTRACT:
        g_sdl_blend = SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_SRC_ALPHA, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_REV_SUBTRACT,
                                                 SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD);
        break;
    case GFX_BLEND_MAX:
        g_sdl_blend = SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_SRC_ALPHA, SDL_BLENDFACTOR_ONE_MINUS_SRC_COLOR, SDL_BLENDOPERATION_ADD,
                                                 SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD);
        break;
    default: g_sdl_blend = SDL_BLENDMODE_BLEND;
    }
}
static SDL_BlendFactor sdl_factor(int f) {
    switch (f) {
    case 1: return SDL_BLENDFACTOR_ZERO; case 2: return SDL_BLENDFACTOR_ONE;
    case 3: return SDL_BLENDFACTOR_SRC_COLOR; case 4: return SDL_BLENDFACTOR_ONE_MINUS_SRC_COLOR;
    case 5: case 11: return SDL_BLENDFACTOR_SRC_ALPHA; case 6: return SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    case 7: return SDL_BLENDFACTOR_DST_ALPHA; case 8: return SDL_BLENDFACTOR_ONE_MINUS_DST_ALPHA;
    case 9: return SDL_BLENDFACTOR_DST_COLOR; case 10: return SDL_BLENDFACTOR_ONE_MINUS_DST_COLOR;
    }
    return SDL_BLENDFACTOR_ONE;
}
void gfx_set_blend_ext(int src, int dst) {
    g_sdl_blend = SDL_ComposeCustomBlendMode(sdl_factor(src), sdl_factor(dst), SDL_BLENDOPERATION_ADD,
                                             sdl_factor(src), sdl_factor(dst), SDL_BLENDOPERATION_ADD);
}
void gfx_set_blend_enable(int on) { if (!on) g_sdl_blend = SDL_BLENDMODE_NONE; else if (g_sdl_blend == SDL_BLENDMODE_NONE) g_sdl_blend = SDL_BLENDMODE_BLEND; }
/* sem máscara de cor no SDL_Renderer: desenho só de alpha (máscaras de recorte) é descartado */
static int g_rgb_off;
void gfx_set_colormask(int r, int g, int b, int a) { (void)a; g_rgb_off = !r && !g && !b; }
void gfx_set_alphatest(int on, float ref) { (void)on; (void)ref; }
void gfx_set_texfilter(int linear) { (void)linear; }
void gfx_set_transform(const float m[6]) { memcpy(g_m, m, sizeof g_m); }

GfxShader* gfx_shader_create(const char* vs, const char* fs, char* err, int errlen) {
    (void)vs; (void)fs;
    snprintf(err, (size_t)errlen, "backend SDL_Renderer não tem shaders");
    return NULL;
}
void gfx_shader_use(GfxShader* s) { (void)s; }
int gfx_shader_uniform(GfxShader* s, const char* name) { (void)s; (void)name; return -1; }
int gfx_shader_sampler(GfxShader* s, const char* name) { (void)s; (void)name; return -1; }
void gfx_shader_set_f(int loc, int ncomp, const float* v, int count) { (void)loc; (void)ncomp; (void)v; (void)count; }
void gfx_shader_set_i(int loc, int ncomp, const int* v, int count) { (void)loc; (void)ncomp; (void)v; (void)count; }
void gfx_texture_stage(int stage, GfxTex* t) { (void)stage; (void)t; }

void gfx_set_clip(int on, int x, int y, int w, int h) {
    SDL_Rect r;
    r.x = x; r.y = y; r.w = w; r.h = h;
    flush();
    SDL_RenderSetClipRect(g_ren, on ? &r : NULL);
}

void gfx_triangles(GfxTex* tex, const GfxVert* v, int n) {
    SDL_Texture* st = tex ? tex->t : NULL;
    int i;
    if (g_rgb_off) return;
    if (st != g_btex || g_sdl_blend != g_bblend || g_bn + n > BATCH_MAX) { flush(); g_btex = st; g_bblend = g_sdl_blend; }
    for (i = 0; i < n; i++) {
        SDL_Vertex* b = &g_bv[g_bn++];
        b->position.x = g_m[0] * v[i].x + g_m[1] * v[i].y + g_m[4];
        b->position.y = g_m[2] * v[i].x + g_m[3] * v[i].y + g_m[5];
        b->tex_coord.x = v[i].u; b->tex_coord.y = v[i].v;
        b->color.r = v[i].r; b->color.g = v[i].g; b->color.b = v[i].b; b->color.a = v[i].a;
    }
}

int gfx_read_screen(uint8_t* bgra) {
    int ok;
    flush();
    SDL_SetRenderTarget(g_ren, g_screen);
    ok = SDL_RenderReadPixels(g_ren, NULL, SDL_PIXELFORMAT_ARGB8888, bgra, g_gw * 4) == 0;
    return ok;
}

void gfx_skip_next_present(void) {}
void gfx_present(void) {
    int ww, wh;
    SDL_Rect dst;
    flush();
    sdl_before_present();
    SDL_SetRenderTarget(g_ren, NULL);
    SDL_RenderSetClipRect(g_ren, NULL);
    SDL_SetRenderDrawColor(g_ren, 0, 0, 0, 255);
    SDL_RenderClear(g_ren);
    SDL_GetRendererOutputSize(g_ren, &ww, &wh);
    /* letterbox mantendo 16:9 */
    if (ww * g_gh > wh * g_gw) { dst.h = wh; dst.w = wh * g_gw / g_gh; }
    else { dst.w = ww; dst.h = ww * g_gh / g_gw; }
    dst.x = (ww - dst.w) / 2; dst.y = (wh - dst.h) / 2;
    SDL_SetTextureBlendMode(g_screen, SDL_BLENDMODE_NONE);
    SDL_RenderCopy(g_ren, g_screen, NULL, &dst);
    SDL_RenderPresent(g_ren);
    SDL_SetRenderTarget(g_ren, g_screen);
}
