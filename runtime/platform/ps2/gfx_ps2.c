#include <stdlib.h>
#include <string.h>
#include <gsKit.h>
#include <dmaKit.h>
#include <malloc.h>
#include "../platform.h"

struct GfxTex {
    GSTEXTURE gs;
    int w, h;
};

static GSGLOBAL *g_gs = NULL;
static int g_game_w = 960, g_game_h = 540;
static float g_mat[6] = {1, 0, 0, 1, 0, 0};
static int g_skip_present = 0;

int gfx_init(int game_w, int game_h, int win_w, int win_h, const char* title) {
    (void)win_w; (void)win_h; (void)title;
    g_game_w = game_w;
    g_game_h = game_h;

    dmaKit_init(D_CTRL_RELE_OFF, D_CTRL_MFD_OFF, D_CTRL_STS_UNSPEC, D_CTRL_STD_OFF, D_CTRL_RCYC_8, 1 << DMA_CHANNEL_GIF);
    dmaKit_chan_init(DMA_CHANNEL_GIF);

    g_gs = gsKit_init_global();
    g_gs->Mode = GS_MODE_NTSC;
    g_gs->Interlace = GS_INTERLACED;
    g_gs->Field = GS_FIELD;
    g_gs->Width = 640;
    g_gs->Height = 448;
    g_gs->PSM = GS_PSM_CT16;      /* 16-bit economiza metade da VRAM de 4MB do PS2 */
    g_gs->PSMZ = GS_PSMZ_16S;
    g_gs->DoubleBuffering = GS_SETTING_ON;
    g_gs->ZBuffering = GS_SETTING_OFF;

    gsKit_init_screen(g_gs);
    gsKit_mode_switch(g_gs, GS_ONESHOT);
    return 1;
}

void gfx_shutdown(void) {
    if (g_gs) { gsKit_deinit_global(g_gs); g_gs = NULL; }
}

GfxTex* gfx_tex_create(int w, int h, const uint8_t* rgba) {
    GfxTex* t = (GfxTex*)calloc(1, sizeof(*t));
    if (!t) return NULL;
    t->w = w; t->h = h;
    t->gs.Width = w;
    t->gs.Height = h;
    t->gs.PSM = GS_PSM_CT32;
    t->gs.Filter = GS_FILTER_NEAREST;
    size_t sz = (size_t)w * h * 4;
    t->gs.Mem = (u32*)memalign(128, sz);
    if (!t->gs.Mem) { free(t); return NULL; }
    if (rgba) memcpy(t->gs.Mem, rgba, sz);
    else memset(t->gs.Mem, 0, sz);
    return t;
}

GfxTex* gfx_tex_create_dxt5(int w, int h, const uint8_t* blocks) { (void)w;(void)h;(void)blocks; return NULL; }
GfxTex* gfx_target_create(int w, int h) { return gfx_tex_create(w, h, NULL); }
GfxTex* gfx_tex_create_mapped(int w, int h, uint8_t** pixels, int* pitch, int* argb) {
    (void)w;(void)h;(void)pixels;(void)pitch;(void)argb; return NULL;
}
void gfx_tex_mapped_done(GfxTex* t) { (void)t; }

void gfx_tex_destroy(GfxTex* t) {
    if (!t) return;
    if (t->gs.Vram) gsKit_vram_free(g_gs, t->gs.Vram);
    if (t->gs.Mem) free(t->gs.Mem);
    free(t);
}

void gfx_reclaim(void) {
    if (g_gs) gsKit_vram_clear(g_gs);
}

int gfx_palswap_supported(void) { return 0; }
int gfx_fx_supported(void) { return 0; }
void gfx_fx(const float* k, const float* a, float phase) { (void)k;(void)a;(void)phase; }
void gfx_palswap(GfxTex* pal, const float* p, float nrows) { (void)pal;(void)p;(void)nrows; }
void gfx_tex_size(GfxTex* t, int* w, int* h) { if (t) { *w = t->w; *h = t->h; } }

void gfx_set_target(GfxTex* t) { (void)t; }

void gfx_clear(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    (void)a;
    if (g_gs) gsKit_clear(g_gs, GS_SETREG_RGBAQ(r, g, b, 0x00, 0x00));
}

void gfx_set_blend(int mode) {
    if (!g_gs) return;
    if (mode == GFX_BLEND_ADD)
        gsKit_set_primalpha(g_gs, GS_SETREG_ALPHA(0, 2, 0, 1, 0), 0);
    else
        gsKit_set_primalpha(g_gs, GS_BLEND_BACK2FRONT, 0);
}

void gfx_set_clip(int on, int x, int y, int w, int h) {
    if (!g_gs) return;
    if (!on) {
        gsKit_set_scissor(g_gs, GS_SCISSOR_RESET);
    } else {
        float sx = 640.0f / g_game_w;
        float sy = 448.0f / g_game_h;
        int x0 = (int)(x * sx), y0 = (int)(y * sy);
        int x1 = (int)((x + w) * sx), y1 = (int)((y + h) * sy);
        gsKit_set_scissor(g_gs, GS_SETREG_SCISSOR(x0, x1, y0, y1));
    }
}

void gfx_set_transform(const float m[6]) {
    memcpy(g_mat, m, sizeof(g_mat));
}

static inline void xform_pt(float x, float y, float* ox, float* oy) {
    float sx = 640.0f / g_game_w;
    float sy = 448.0f / g_game_h;
    *ox = (g_mat[0]*x + g_mat[1]*y + g_mat[4]) * sx;
    *oy = (g_mat[2]*x + g_mat[3]*y + g_mat[5]) * sy;
}

void gfx_triangles(GfxTex* tex, const GfxVert* v, int n) {
    if (!g_gs || n < 3) return;
    if (tex) {
        if (!tex->gs.Vram) {
            tex->gs.Vram = gsKit_vram_alloc(g_gs, gsKit_texture_size(tex->w, tex->h, tex->gs.PSM), GSKIT_ALLOC_USERBUFFER);
            if (!tex->gs.Vram) {
                /* VRAM cheia (4MB): limpa cache da VRAM e aloca novamente */
                gsKit_vram_clear(g_gs);
                tex->gs.Vram = gsKit_vram_alloc(g_gs, gsKit_texture_size(tex->w, tex->h, tex->gs.PSM), GSKIT_ALLOC_USERBUFFER);
            }
            if (tex->gs.Vram) gsKit_texture_upload(g_gs, &tex->gs);
        }
    }
    for (int i = 0; i + 2 < n; i += 3) {
        float x0, y0, x1, y1, x2, y2;
        xform_pt(v[i].x, v[i].y, &x0, &y0);
        xform_pt(v[i+1].x, v[i+1].y, &x1, &y1);
        xform_pt(v[i+2].x, v[i+2].y, &x2, &y2);
        u64 col = GS_SETREG_RGBAQ(v[i].r >> 1, v[i].g >> 1, v[i].b >> 1, v[i].a >> 1, 0x00);
        if (tex && tex->gs.Vram) {
            gsKit_prim_triangle_goraud_texture(g_gs, &tex->gs,
                x0, y0, v[i].u * tex->w, v[i].v * tex->h,
                x1, y1, v[i+1].u * tex->w, v[i+1].v * tex->h,
                x2, y2, v[i+2].u * tex->w, v[i+2].v * tex->h,
                1, col, col, col);
        } else {
            gsKit_prim_triangle(g_gs, x0, y0, x1, y1, x2, y2, 1, col);
        }
    }
}

void gfx_present(void) {
    if (!g_gs) return;
    gsKit_queue_exec(g_gs);
    if (!g_skip_present) gsKit_sync_flip(g_gs);
    g_skip_present = 0;
}

void gfx_skip_next_present(void) { g_skip_present = 1; }
void gfx_set_blend_ext(int src, int dst) { (void)src;(void)dst; }
void gfx_set_blend_enable(int on) { (void)on; }
void gfx_set_colormask(int r, int g, int b, int a) { (void)r;(void)g;(void)b;(void)a; }
void gfx_set_alphatest(int on, float ref) { (void)on;(void)ref; }
void gfx_set_texfilter(int linear) { (void)linear; }
GfxShader* gfx_shader_create(const char* vs, const char* fs, char* err, int errlen) { (void)vs;(void)fs;(void)err;(void)errlen; return NULL; }
void gfx_shader_use(GfxShader* s) { (void)s; }
int gfx_shader_uniform(GfxShader* s, const char* name) { (void)s;(void)name; return -1; }
int gfx_shader_sampler(GfxShader* s, const char* name) { (void)s;(void)name; return -1; }
void gfx_shader_set_f(int loc, int ncomp, const float* v, int count) { (void)loc;(void)ncomp;(void)v;(void)count; }
void gfx_shader_set_i(int loc, int ncomp, const int* v, int count) { (void)loc;(void)ncomp;(void)v;(void)count; }
void gfx_texture_stage(int stage, GfxTex* t) { (void)stage;(void)t; }
int gfx_read_screen(uint8_t* bgra) { (void)bgra; return 0; }
