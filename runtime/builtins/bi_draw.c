/* SPDX-License-Identifier: GPL-3.0-or-later
 * Desenho, surfaces, fontes, câmeras/views, layers e tilemaps.
 * Shaders: GLSL 1.20 do data.win do usuário no backend OpenGL (no-op no SDL_Renderer). */
#include "bi.h"
#include "../core/draw.h"
#include "../core/texmgr.h"
#include "../core/names.h"
#include "../core/softpal.h"
#include "../core/vfs.h"
#include "../platform/platform.h"
#include <math.h>

static double cur_frame(Instance* s, double sub) { return sub < 0 && s ? s->image_index : sub; }
static uint32_t col(int argc, Value* argv, int i) { return (uint32_t)AI(argc, argv, i) & 0xFFFFFF; }

/* ---- sprites ---- */
BI(draw_self) {
    Instance* s = vm_self_inst();
    UNUSED_ARGS;
    if (s) draw_sprite_full(s->sprite_index, s->image_index, s->x, s->y, s->xscale, s->yscale, s->angle, s->blend, s->alpha);
    return v_undef();
}
BI(draw_sprite) {
    draw_sprite_full(AI(argc, argv, 0), cur_frame(vm_self_inst(), AR(argc, argv, 1)), AR(argc, argv, 2), AR(argc, argv, 3),
                     1, 1, 0, 0xFFFFFF, g_draw.alpha);
    return v_undef();
}
BI(draw_sprite_ext) {
    draw_sprite_full(AI(argc, argv, 0), cur_frame(vm_self_inst(), AR(argc, argv, 1)), AR(argc, argv, 2), AR(argc, argv, 3),
                     AR(argc, argv, 4), AR(argc, argv, 5), AR(argc, argv, 6), col(argc, argv, 7), AR(argc, argv, 8));
    return v_undef();
}
BI(draw_sprite_part) {
    draw_sprite_part_full(AI(argc, argv, 0), cur_frame(vm_self_inst(), AR(argc, argv, 1)), AR(argc, argv, 2), AR(argc, argv, 3),
                          AR(argc, argv, 4), AR(argc, argv, 5), AR(argc, argv, 6), AR(argc, argv, 7), 1, 1, 0xFFFFFF, g_draw.alpha);
    return v_undef();
}
BI(draw_sprite_part_ext) {
    draw_sprite_part_full(AI(argc, argv, 0), cur_frame(vm_self_inst(), AR(argc, argv, 1)), AR(argc, argv, 2), AR(argc, argv, 3),
                          AR(argc, argv, 4), AR(argc, argv, 5), AR(argc, argv, 6), AR(argc, argv, 7), AR(argc, argv, 8),
                          AR(argc, argv, 9), col(argc, argv, 10), AR(argc, argv, 11));
    return v_undef();
}
BI(draw_sprite_stretched_ext) {
    draw_sprite_stretched(AI(argc, argv, 0), cur_frame(vm_self_inst(), AR(argc, argv, 1)), AR(argc, argv, 2), AR(argc, argv, 3),
                          AR(argc, argv, 4), AR(argc, argv, 5), col(argc, argv, 6), AR(argc, argv, 7));
    return v_undef();
}
BI(draw_sprite_tiled) {
    int s = AI(argc, argv, 0);
    double ox = (s >= 0 && s < g_pkg.nsprite) ? g_pkg.sprite[s].ox : 0, oy = (s >= 0 && s < g_pkg.nsprite) ? g_pkg.sprite[s].oy : 0;
    draw_sprite_tiled_full(s, cur_frame(vm_self_inst(), AR(argc, argv, 1)), AR(argc, argv, 2) - ox, AR(argc, argv, 3) - oy,
                           1, 1, 0xFFFFFF, g_draw.alpha, 1, 1);
    return v_undef();
}
BI(draw_sprite_tiled_ext) {
    int s = AI(argc, argv, 0);
    double xs = AR(argc, argv, 4), ys = AR(argc, argv, 5);
    double ox = (s >= 0 && s < g_pkg.nsprite) ? g_pkg.sprite[s].ox : 0, oy = (s >= 0 && s < g_pkg.nsprite) ? g_pkg.sprite[s].oy : 0;
    draw_sprite_tiled_full(s, cur_frame(vm_self_inst(), AR(argc, argv, 1)), AR(argc, argv, 2) - ox * xs, AR(argc, argv, 3) - oy * ys,
                           xs, ys, col(argc, argv, 6), AR(argc, argv, 7), 1, 1);
    return v_undef();
}

/* ---- estado ---- */
BI(draw_set_alpha) { g_draw.alpha = AR(argc, argv, 0); return v_undef(); }
BI(draw_get_alpha) { UNUSED_ARGS; R_REAL(g_draw.alpha); }
BI(draw_set_color) { g_draw.color = col(argc, argv, 0); return v_undef(); }
BI(draw_get_color) { UNUSED_ARGS; R_REAL(g_draw.color); }
BI(draw_set_font) { g_draw.font = AI(argc, argv, 0); return v_undef(); }
BI(draw_get_font) { UNUSED_ARGS; R_REAL(g_draw.font); }
BI(draw_set_halign) { g_draw.halign = AI(argc, argv, 0); return v_undef(); }
BI(draw_get_halign) { UNUSED_ARGS; R_REAL(g_draw.halign); }
BI(draw_set_valign) { g_draw.valign = AI(argc, argv, 0); return v_undef(); }
BI(draw_get_valign) { UNUSED_ARGS; R_REAL(g_draw.valign); }

/* ---- texto ---- */
BI(draw_text) {
    uint32_t c = g_draw.color;
    draw_text_full(AR(argc, argv, 0), AR(argc, argv, 1), AS(argc, argv, 2), -1, -1, 1, 1, 0, c, c, c, c, g_draw.alpha);
    return v_undef();
}
BI(draw_text_color) {
    draw_text_full(AR(argc, argv, 0), AR(argc, argv, 1), AS(argc, argv, 2), -1, -1, 1, 1, 0,
                   col(argc, argv, 3), col(argc, argv, 4), col(argc, argv, 5), col(argc, argv, 6), AR(argc, argv, 7));
    return v_undef();
}
BI(draw_text_ext_transformed) {
    uint32_t c = g_draw.color;
    draw_text_full(AR(argc, argv, 0), AR(argc, argv, 1), AS(argc, argv, 2), AR(argc, argv, 3), AR(argc, argv, 4),
                   AR(argc, argv, 5), AR(argc, argv, 6), AR(argc, argv, 7), c, c, c, c, g_draw.alpha);
    return v_undef();
}
BI(font_add_sprite_ext) {
    R_REAL(font_add_sprite(AI(argc, argv, 0), AS(argc, argv, 1), AB(argc, argv, 2), AI(argc, argv, 3)));
}
BI(font_add) { UNUSED_ARGS; pt_log_once("font_add", "font_add (TTF) ainda não suportada"); R_REAL(-1); }
BI(font_delete) { UNUSED_ARGS; return v_undef(); }
BI(font_add_enable_aa) { UNUSED_ARGS; return v_undef(); }
/* struct com os campos principais (sem glyphs detalhados) */
BI(font_get_info) {
    int f = AI(argc, argv, 0);
    GMObj* o = obj_new_struct();
    const char* name = (f >= 0 && f < g_pkg.nfont) ? g_pkg.font[f].name : "";
    obj_set_var(o, names_intern("name"), v_str(name));
    obj_set_var(o, names_intern("size"), v_real(f >= 0 && f < g_pkg.nfont ? g_pkg.font[f].lineh : 0));
    obj_set_var(o, names_intern("spriteIndex"), v_real(font_sprite_of(f)));
    obj_set_var(o, names_intern("texture"), v_real(-1));
    obj_set_var(o, names_intern("ascender"), v_real(f >= 0 && f < g_pkg.nfont ? g_pkg.font[f].ascender : 0));
    obj_set_var(o, names_intern("ascenderOffset"), v_real(0));
    obj_set_var(o, names_intern("bold"), v_bool(0));
    obj_set_var(o, names_intern("italic"), v_bool(0));
    obj_set_var(o, names_intern("sdfEnabled"), v_bool(0));
    obj_set_var(o, names_intern("glyphs"), v_struct(obj_new_struct()));
    return v_struct(o);
}

/* ---- primitivas ---- */
BI(draw_rectangle) {
    uint32_t c = g_draw.color;
    draw_rect(AR(argc, argv, 0), AR(argc, argv, 1), AR(argc, argv, 2), AR(argc, argv, 3), c, c, c, c, g_draw.alpha, AB(argc, argv, 4));
    return v_undef();
}
BI(draw_rectangle_color) {
    draw_rect(AR(argc, argv, 0), AR(argc, argv, 1), AR(argc, argv, 2), AR(argc, argv, 3),
              col(argc, argv, 4), col(argc, argv, 5), col(argc, argv, 6), col(argc, argv, 7), g_draw.alpha, AB(argc, argv, 8));
    return v_undef();
}
BI(draw_circle) {
    draw_circle_full(AR(argc, argv, 0), AR(argc, argv, 1), AR(argc, argv, 2), g_draw.color, g_draw.color, g_draw.alpha, AB(argc, argv, 3));
    return v_undef();
}
BI(draw_circle_color) {
    draw_circle_full(AR(argc, argv, 0), AR(argc, argv, 1), AR(argc, argv, 2), col(argc, argv, 3), col(argc, argv, 4), g_draw.alpha, AB(argc, argv, 5));
    return v_undef();
}
BI(draw_line_width) {
    draw_line_w(AR(argc, argv, 0), AR(argc, argv, 1), AR(argc, argv, 2), AR(argc, argv, 3), AR(argc, argv, 4),
                g_draw.color, g_draw.color, g_draw.alpha);
    return v_undef();
}
BI(draw_triangle_color) {
    draw_tri(AR(argc, argv, 0), AR(argc, argv, 1), AR(argc, argv, 2), AR(argc, argv, 3), AR(argc, argv, 4), AR(argc, argv, 5),
             col(argc, argv, 6), col(argc, argv, 7), col(argc, argv, 8), g_draw.alpha, AB(argc, argv, 9));
    return v_undef();
}
BI(draw_healthbar) {
    double x1 = AR(argc, argv, 0), y1 = AR(argc, argv, 1), x2 = AR(argc, argv, 2), y2 = AR(argc, argv, 3);
    double amt = AR(argc, argv, 4) / 100;
    uint32_t back = col(argc, argv, 5), cmin = col(argc, argv, 6), cmax = col(argc, argv, 7), c;
    int r, g, b;
    if (amt < 0) amt = 0;
    if (amt > 1) amt = 1;
    r = (int)((cmin & 0xFF) + ((int)(cmax & 0xFF) - (int)(cmin & 0xFF)) * amt);
    g = (int)(((cmin >> 8) & 0xFF) + ((int)((cmax >> 8) & 0xFF) - (int)((cmin >> 8) & 0xFF)) * amt);
    b = (int)(((cmin >> 16) & 0xFF) + ((int)((cmax >> 16) & 0xFF) - (int)((cmin >> 16) & 0xFF)) * amt);
    c = (uint32_t)(r | (g << 8) | (b << 16));
    if (AB(argc, argv, 9)) draw_rect(x1, y1, x2, y2, back, back, back, back, g_draw.alpha, 0);
    draw_rect(x1, y1, x1 + (x2 - x1) * amt, y2, c, c, c, c, g_draw.alpha, 0);
    return v_undef();
}
BI(draw_clear) { draw_clear_color(col(argc, argv, 0), 1); return v_undef(); }
BI(draw_clear_alpha) { draw_clear_color(col(argc, argv, 0), AR(argc, argv, 1)); return v_undef(); }

/* ---- surfaces ---- */
BI(surface_create) { R_REAL(surf_create(AI(argc, argv, 0), AI(argc, argv, 1))); }
BI(surface_free) { surf_free(AI(argc, argv, 0)); return v_undef(); }
BI(surface_exists) { R_BOOL(surf_exists(AI(argc, argv, 0))); }
BI(surface_set_target) { R_BOOL(surf_set_target(AI(argc, argv, 0))); }
BI(surface_reset_target) { UNUSED_ARGS; R_BOOL(surf_reset_target()); }
BI(surface_get_target) { UNUSED_ARGS; R_REAL(surf_current()); }
BI(surface_get_width) { int w, h; surf_size(AI(argc, argv, 0), &w, &h); R_REAL(w); }
BI(surface_get_height) { int w, h; surf_size(AI(argc, argv, 0), &w, &h); R_REAL(h); }
BI(surface_getpixel) { UNUSED_ARGS; R_REAL(0); }
BI(surface_resize) {
    int id = AI(argc, argv, 0);
    surf_resize(id, AI(argc, argv, 1), AI(argc, argv, 2));
    return v_undef();
}
BI(draw_surface) { draw_surface_full(AI(argc, argv, 0), AR(argc, argv, 1), AR(argc, argv, 2), 1, 1, 0, 0xFFFFFF, g_draw.alpha); return v_undef(); }
BI(draw_surface_ext) {
    draw_surface_full(AI(argc, argv, 0), AR(argc, argv, 1), AR(argc, argv, 2), AR(argc, argv, 3), AR(argc, argv, 4),
                      AR(argc, argv, 5), col(argc, argv, 6), AR(argc, argv, 7));
    return v_undef();
}
BI(sprite_create_from_surface) { UNUSED_ARGS; pt_log_once("sprsurf", "sprite_create_from_surface ainda não suportada"); R_REAL(-1); }
BI(application_surface_draw_enable) { g_app_auto_draw = AB(argc, argv, 0); return v_undef(); }
BI(application_get_position) {
    GMArray* a = arr_new(4);
    UNUSED_ARGS;
    arr_set(a, 0, v_real(0)); arr_set(a, 1, v_real(0));
    arr_set(a, 2, v_real(g_pkg.window_w)); arr_set(a, 3, v_real(g_pkg.window_h));
    return v_arr(a);
}

/* ---- blend / shaders / texturas ---- */
/* Blend pedido pelo jogo; reaplicado quando a emulação do shd_alphafix liga/desliga.
 * shd_alphafix só pré-multiplica a cor pelo alpha; sem shader no backend, (one, X) com cor
 * pré-multiplicada equivale a (src_alpha, X) com a cor original. */
static int g_bl_ext, g_bl_mode, g_bl_src = 5, g_bl_dst = 6, g_alphafix_emul;
static void apply_blend(void) {
    if (g_bl_ext) gfx_set_blend_ext(g_alphafix_emul && g_bl_src == 2 ? 5 : g_bl_src, g_bl_dst);
    else gfx_set_blend(g_bl_mode);
}
BI(gpu_set_blendmode) { int m = AI(argc, argv, 0); g_draw.blend = m; g_bl_ext = 0; g_bl_mode = m; apply_blend(); return v_undef(); }
BI(gpu_set_blendmode_ext) {
    int s, d;
    if (argc >= 1 && argv[0].t == VT_ARRAY) {   /* forma com array [src, dst] */
        Value a = arr_get(argv[0].u.a, 0), b = arr_get(argv[0].u.a, 1);
        s = v_to_int(a); d = v_to_int(b); v_decref(a); v_decref(b);
    } else { s = AI(argc, argv, 0); d = AI(argc, argv, 1); }
    g_bl_ext = 1; g_bl_src = s; g_bl_dst = d;
    apply_blend();
    return v_undef();
}
BI(gpu_noop) { UNUSED_ARGS; return v_undef(); }
BI(gpu_set_blendenable) { gfx_set_blend_enable(AB(argc, argv, 0)); return v_undef(); }
BI(gpu_set_colorwriteenable) {
    if (argc == 1 && argv[0].t == VT_ARRAY) {
        int c[4], i;
        for (i = 0; i < 4; i++) { Value v = arr_get(argv[0].u.a, i); c[i] = v_to_bool(v); v_decref(v); }
        gfx_set_colormask(c[0], c[1], c[2], c[3]);
    } else gfx_set_colormask(AB(argc, argv, 0), AB(argc, argv, 1), AB(argc, argv, 2), AB(argc, argv, 3));
    return v_undef();
}
static double g_alpharef;
static int g_alphatest;
BI(gpu_set_alphatestenable) { g_alphatest = AB(argc, argv, 0); gfx_set_alphatest(g_alphatest, (float)(g_alpharef / 255.0)); return v_undef(); }
BI(gpu_set_alphatestref) { g_alpharef = AR(argc, argv, 0); gfx_set_alphatest(g_alphatest, (float)(g_alpharef / 255.0)); return v_undef(); }
BI(gpu_set_texfilter) { gfx_set_texfilter(AB(argc, argv, 0)); return v_undef(); }
BI(gpu_set_texfilter_ext) { if (AI(argc, argv, 0) == 0) gfx_set_texfilter(AB(argc, argv, 1)); return v_undef(); }

/* Shaders: GLSL 1.20 exportado pelo conversor (out/pkg/shaders/NN.vert|frag), compilado sob demanda. */
#define MAX_SHADERS 64
static GfxShader* g_sh[MAX_SHADERS];
static uint8_t g_sh_tried[MAX_SHADERS];
static int g_sh_cur = -1;
static int g_pal_id = -2;
static int g_alphafix_id = -2;
static char g_sh_name[MAX_SHADERS][32];   /* índice do shd_pal_swapper (troca de paleta por software se não compilar) */
#define SOFT_UV 9001
#define SOFT_INDEX 9002
#define SOFT_TEXEL 9003
#define SOFT_STAGE 9100
static int pal_id(void) {
    if (g_pal_id == -2) {
        char p[600], line[128];
        char* txt;
        const char* cur;
        g_pal_id = -1;
        snprintf(p, sizeof p, "%s/shaders/names.txt", plat_data_dir());
        txt = (char*)vfs_read(p, NULL);
        cur = txt;
        while (txt && vfs_gets(line, sizeof line, &cur)) {
            int id;
            char name[100];
            if (sscanf(line, "%d %99s", &id, name) == 2 && id >= 0 && id < MAX_SHADERS) snprintf(g_sh_name[id], sizeof g_sh_name[id], "%s", name);
            if (sscanf(line, "%d %99s", &id, name) == 2 && !strcmp(name, "shd_pal_swapper")) g_pal_id = id;
            if (sscanf(line, "%d %99s", &id, name) == 2 && !strcmp(name, "shd_alphafix")) g_alphafix_id = id;
        }
        free(txt);
    }
    return g_pal_id;
}
static GfxShader* shader_get(int id);

/* ---- shaders simples sem GLSL (PS3): viram parâmetros de um efeito genérico (gfx_fx) ----
 * Uniforms desses shaders ganham ids próprios (FXU + n) e o valor fica guardado aqui. Sem
 * backend com gfx_fx, PT_FXTEST=1 no PC usa um GLSL equivalente (para conferir as contas). */
#define FXU 7000
#define NFXU 64
static struct { int sid; char name[24]; float v[4]; } g_fxu[NFXU];
static int g_nfxu, g_fx_cur = -1;
static GfxShader* g_fx_test;
static int fx_kind(int id);
static float fxu(int sid, const char* n) {
    int i;
    for (i = 0; i < g_nfxu; i++) if (g_fxu[i].sid == sid && !strcmp(g_fxu[i].name, n)) return g_fxu[i].v[0];
    return 0;
}
static int fxu_handle(int sid, const char* n) {
    int i;
    for (i = 0; i < g_nfxu; i++) if (g_fxu[i].sid == sid && !strcmp(g_fxu[i].name, n)) return FXU + i;
    if (g_nfxu == NFXU) return -1;
    g_fxu[g_nfxu].sid = sid; snprintf(g_fxu[g_nfxu].name, sizeof g_fxu[g_nfxu].name, "%s", n);
    return FXU + g_nfxu++;
}
static int fx_backend(void) {
    if (gfx_fx_supported()) return 1;
    if (!getenv("PT_FXTEST")) return 0;
    if (!g_fx_test) {   /* PC: o vertex shader de passagem do próprio jogo (Shader4) + o efeito em GLSL */
        char p[600], err[512] = "";
        char* vs;
        static const char* fs =
            "varying vec2 v_vTexcoord;\nvarying vec4 v_vColour;\nuniform sampler2D gm_BaseTexture;\n"
            "uniform vec4 fxk;\nuniform vec4 fxa;\nuniform float fxph;\n"
            "void main() { vec2 uv = v_vTexcoord; uv.x += sin(48.0 * uv.y + fxph) * fxa.w;\n"
            "  vec4 b = texture2D(gm_BaseTexture, uv) * v_vColour;\n"
            "  gl_FragColor = vec4(mix(b.rgb, fxk.rgb, fxk.w) + fxa.rgb, b.a); }\n";
        snprintf(p, sizeof p, "%s/shaders/10.vert", plat_data_dir());
        vs = (char*)vfs_read(p, NULL);
        if (vs) g_fx_test = gfx_shader_create(vs, fs, err, sizeof err);
        free(vs);
        if (!g_fx_test) { pt_log("PT_FXTEST: não compilou: %s", err); return 0; }
    }
    return 2;
}
static void hsv_rgb(float h, float* o) {
    int i;
    for (i = 0; i < 3; i++) {
        float k = (float)(i == 0 ? 1.0 : i == 1 ? 2.0 / 3.0 : 1.0 / 3.0), p = h + k;
        p = (p - (float)floor(p)) * 6.0f - 3.0f;
        p = p < 0 ? -p : p;
        p -= 1.0f;
        o[i] = p < 0 ? 0 : p > 1 ? 1 : p;
    }
}
/* parâmetros do efeito para o shader atual, a partir dos uniforms guardados */
static void fx_apply(void) {
    float k[4] = { 0, 0, 0, 0 }, a[4] = { 0, 0, 0, 0 }, ph = 0;
    int b = fx_backend(), id = g_fx_cur;
    const char* n = id >= 0 ? g_sh_name[id] : "";
    if (!b) return;
    if (id < 0) {
        if (b == 1) gfx_fx(NULL, NULL, 0);
        else gfx_shader_use(NULL);
        return;
    }
    if (!strcmp(n, "shd_hit") || !strcmp(n, "shd_hitOLD")) { k[0] = 1; k[1] = 0.9f; k[2] = 0.9f; k[3] = 1; }
    else if (!strcmp(n, "shd_supernoise")) { k[0] = k[1] = k[2] = 1; k[3] = 1; }
    else if (!strcmp(n, "shd_blue_afterimage")) { k[0] = 0.17f; k[1] = 0.49f; k[2] = 0.9f; k[3] = 1; }
    else if (!strcmp(n, "shd_firemouth_afterimage")) { k[0] = 0.97f; k[1] = 0.43f; k[2] = 0.09f; k[3] = 1; }
    else if (!strcmp(n, "shd_color_afterimage")) { k[0] = fxu(id, "red"); k[1] = fxu(id, "green"); k[2] = fxu(id, "blue"); k[3] = 1; }
    else if (!strcmp(n, "shd_rainbow")) { hsv_rgb(fxu(id, "u_time") * fxu(id, "u_speed"), k); k[3] = 1; }
    else if (!strcmp(n, "shd_darker")) { a[0] = a[1] = a[2] = -0.4f; }
    else if (!strcmp(n, "shd_war")) { float s = fxu(id, "strength"); a[0] = s; a[1] = -s; a[2] = -s; }
    else if (!strcmp(n, "shd_panicbg")) {
        float t = fxu(id, "time"), p = fxu(id, "panic");
        ph = (float)fmod(3.0 * t * p, 6.283185307179586);   /* sin é periódico: fase pequena (precisão da RSX) */
        a[3] = 0.005f * p;
        a[0] = (float)((0.5 + 0.5 * sin(2.0 * t * p)) * 0.5 * p);
    }
    if (b == 1) gfx_fx(k, a, ph);
    else {
        gfx_shader_use(g_fx_test);
        gfx_shader_set_f(gfx_shader_uniform(g_fx_test, "fxk"), 4, k, 1);
        gfx_shader_set_f(gfx_shader_uniform(g_fx_test, "fxa"), 4, a, 1);
        gfx_shader_set_f(gfx_shader_uniform(g_fx_test, "fxph"), 1, &ph, 1);
    }
}
/* 1 = shader que o efeito genérico reproduz (e não há GLSL para ele) */
static int fx_kind(int id) {
    static const char* names[] = { "shd_hit", "shd_hitOLD", "shd_supernoise", "shd_blue_afterimage", "shd_firemouth_afterimage",
                                   "shd_color_afterimage", "shd_rainbow", "shd_darker", "shd_war", "shd_panicbg", NULL };
    int i;
    if (id < 0 || id >= MAX_SHADERS || shader_get(id)) return 0;
    pal_id();
    for (i = 0; names[i]; i++) if (!strcmp(g_sh_name[id], names[i])) return 1;
    return 0;
}

/* PT_SOFTPAL=1 força o caminho por software mesmo com shader (teste no PC do que o PS3 faz) */
static int soft_pal(int id) {
    static int force = -1;
    if (force < 0) force = getenv("PT_SOFTPAL") != NULL;
    return id >= 0 && id == pal_id() && (force || !shader_get(id));
}
static char* read_text(const char* path) { return (char*)vfs_read(path, NULL); }
static GfxShader* shader_get(int id) {
    if (id < 0 || id >= MAX_SHADERS) return NULL;
    if (!g_sh_tried[id]) {
        char pv[600], pf[600], err[1024] = "";
        char *vs, *fs;
        g_sh_tried[id] = 1;
        if (getenv("PT_NOSHADERS")) return NULL;   /* simula backend sem shaders (PS3 safe) */
        snprintf(pv, sizeof pv, "%s/shaders/%02d.vert", plat_data_dir(), id);
        snprintf(pf, sizeof pf, "%s/shaders/%02d.frag", plat_data_dir(), id);
        vs = read_text(pv); fs = read_text(pf);
        if (vs && fs) {
            g_sh[id] = gfx_shader_create(vs, fs, err, sizeof err);
            if (!g_sh[id]) pt_log("shader %d não compilou: %s", id, err);
            else pt_log("shader %d compilado", id);
        } else pt_log("shader %d ausente (rode o conversor de novo)", id);
        free(vs); free(fs);
    }
    return g_sh[id];
}
BI(shader_set) {
    g_sh_cur = AI(argc, argv, 0);
    if (g_sh_cur >= 0 && g_sh_cur < MAX_SHADERS) {   /* primeira vez de cada shader: no log, com o modo */
        char key[48];
        snprintf(key, sizeof key, "shader_set %d", g_sh_cur);
        pal_id();
        pt_log_once(key, "shader %d (%s) usado no frame %llu: %s", g_sh_cur, g_sh_name[g_sh_cur], (unsigned long long)g_game.frame,
                    shader_get(g_sh_cur) ? "GLSL" : fx_kind(g_sh_cur) ? "efeito emulado" : soft_pal(g_sh_cur) ? "paleta por software" : "sem efeito");
    }
    {   /* efeito emulado liga/desliga */
        int f = fx_kind(g_sh_cur) && fx_backend() ? g_sh_cur : -1;
        if (f != g_fx_cur || f >= 0) { g_fx_cur = f; if (f >= 0 || fx_backend()) fx_apply(); }
        if (f >= 0) return v_undef();
    }
    if (soft_pal(g_sh_cur)) { gfx_shader_use(NULL); softpal_begin(); }
    else { gfx_shader_use(shader_get(g_sh_cur)); softpal_end(); }
    {   /* shd_alphafix sem shader: emulado pelo blend */
        int emul = g_sh_cur >= 0 && g_sh_cur == (pal_id(), g_alphafix_id) && !shader_get(g_sh_cur);
        if (emul != g_alphafix_emul) { g_alphafix_emul = emul; apply_blend(); }
    }
    return v_undef();
}
BI(shader_reset) {
    UNUSED_ARGS;
    if (g_fx_cur >= 0) { g_fx_cur = -1; fx_apply(); }
    g_sh_cur = -1; gfx_shader_use(NULL); softpal_end();
    if (g_alphafix_emul) { g_alphafix_emul = 0; apply_blend(); }
    return v_undef();
}
BI(shader_current) { UNUSED_ARGS; R_REAL(g_sh_cur); }
BI(shader_is_compiled) { R_BOOL(shader_get(AI(argc, argv, 0)) != NULL); }
BI(shader_get_uniform) {
    int id = AI(argc, argv, 0);
    const char* n = AS(argc, argv, 1);
    if (soft_pal(id)) R_REAL(!strcmp(n, "palette_UVs") ? SOFT_UV : !strcmp(n, "palette_index") ? SOFT_INDEX : !strcmp(n, "texel_size") ? SOFT_TEXEL : -1);
    if (fx_kind(id)) R_REAL(fxu_handle(id, n));
    R_REAL(gfx_shader_uniform(shader_get(id), n));
}
BI(shader_get_sampler_index) {
    int id = AI(argc, argv, 0);
    const char* n = AS(argc, argv, 1);
    if (soft_pal(id)) R_REAL(!strcmp(n, "palette_texture") ? SOFT_STAGE : -1);
    R_REAL(gfx_shader_sampler(shader_get(id), n));
}
BI(shader_set_uniform_f) {
    float v[4] = { 0, 0, 0, 0 };
    int i, n = argc - 1 > 4 ? 4 : argc - 1;
    for (i = 0; i < n; i++) v[i] = (float)AR(argc, argv, i + 1);
    switch (AI(argc, argv, 0)) {
    case SOFT_UV: softpal_set_uvs(v[0], v[1], v[2], v[3]); return v_undef();
    case SOFT_INDEX: softpal_set_index(v[0]); return v_undef();
    case SOFT_TEXEL: softpal_set_texel(v[0], v[1]); return v_undef();
    }
    {
        int h = AI(argc, argv, 0);
        if (h >= FXU && h < FXU + g_nfxu) {   /* uniform de efeito emulado */
            memcpy(g_fxu[h - FXU].v, v, sizeof v);
            if (g_fx_cur == g_fxu[h - FXU].sid) fx_apply();
            return v_undef();
        }
    }
    if (n > 0) gfx_shader_set_f(AI(argc, argv, 0), n, v, 1);
    return v_undef();
}
BI(shader_set_uniform_i) {
    int v[4] = { 0, 0, 0, 0 };
    int i, n = argc - 1 > 4 ? 4 : argc - 1;
    for (i = 0; i < n; i++) v[i] = AI(argc, argv, i + 1);
    if (n > 0) gfx_shader_set_i(AI(argc, argv, 0), n, v, 1);
    return v_undef();
}
BI(shader_set_uniform_f_array) {
    float v[256];
    int i, n;
    if (argc < 2 || argv[1].t != VT_ARRAY) return v_undef();
    n = argv[1].u.a->len;
    if (n > 256) n = 256;
    for (i = 0; i < n; i++) { Value x = arr_get(argv[1].u.a, i); v[i] = (float)v_to_real(x); v_decref(x); }
    if (n > 0) gfx_shader_set_f(AI(argc, argv, 0), 1, v, n);
    return v_undef();
}

/* Ponteiros de textura: páginas = PTR(página+1), surfaces = PTR(SURF_TAG + id + 1).
 * Números puros são tratados como página (texturegroup_get_textures devolve números). */
#define SURF_TAG 0x40000000
static Value tex_ptr(intptr_t code) { return v_ptr((void*)code); }
static GfxTex* tex_resolve_n(Value v, int* w, int* h, int need);
static GfxTex* tex_resolve(Value v, int* w, int* h) { return tex_resolve_n(v, w, h, 1); }
/* need = 0: só o tamanho (texture_get_texel_*: não carrega nem espera a página) */
static GfxTex* tex_resolve_n(Value v, int* w, int* h, int need) {
    intptr_t c;
    *w = *h = 1;
    if (v.t == VT_PTR) c = (intptr_t)v.u.p;
    else if (v.t == VT_UNDEF) return NULL;
    else c = (intptr_t)v_to_int(v) + 1;
    if (c >= SURF_TAG) {
        int id = (int)(c - SURF_TAG - 1);
        if (!surf_exists(id)) return NULL;
        surf_size(id, w, h);
        return surf_gfx(id);
    }
    if (c >= 1 && c <= g_pkg.ntex) {
        *w = (int)g_pkg.tex[c - 1].w; *h = (int)g_pkg.tex[c - 1].h;
        return need ? tex_page((int)c - 1) : NULL;
    }
    return NULL;
}
BI(surface_get_texture) {
    int id = AI(argc, argv, 0);
    if (!surf_exists(id)) R_REAL(-1);
    return tex_ptr(SURF_TAG + id + 1);
}
BI(sprite_get_texture) {
    const SpriteDef* sp;
    int spr = AI(argc, argv, 0), n, f;
    if (spr < 0 || spr >= g_pkg.nsprite) R_REAL(-1);
    sp = &g_pkg.sprite[spr];
    n = (int)sp->frame_count;
    if (n <= 0) R_REAL(-1);
    f = AI(argc, argv, 1) % n; if (f < 0) f += n;
    return tex_ptr((intptr_t)g_pkg.tpag[g_pkg.frames[sp->frame_start + (uint32_t)f]].page + 1);
}
BI(texture_set_stage) {
    int w, h;
    GfxTex* t;
    if (AI(argc, argv, 0) == SOFT_STAGE) {   /* paleta do softpal: só a página interessa */
        Value v = AV(argc, argv, 1);
        intptr_t c = v.t == VT_PTR ? (intptr_t)v.u.p : (intptr_t)v_to_int(v) + 1;
        softpal_set_palette_page(c >= 1 && c <= g_pkg.ntex ? (int)c - 1 : -1);
        return v_undef();
    }
    t = tex_resolve(AV(argc, argv, 1), &w, &h);
    gfx_texture_stage(AI(argc, argv, 0), t);
    return v_undef();
}
BI(texture_get_texel_width) { int w, h; tex_resolve_n(AV(argc, argv, 0), &w, &h, 0); R_REAL(1.0 / w); }
BI(texture_get_texel_height) { int w, h; tex_resolve_n(AV(argc, argv, 0), &w, &h, 0); R_REAL(1.0 / h); }
BI(texture_get_size) { UNUSED_ARGS; R_REAL(1); }
/* [u0, v0, u1, v1, recorte esq. (px), recorte topo (px), largura recortada/original, altura recortada/original] */
BI(sprite_get_uvs) {
    GMArray* a = arr_new(8);
    double u[8] = { 0, 0, 1, 1, 0, 0, 1, 1 };
    int spr = AI(argc, argv, 0), i;
    if (spr >= 0 && spr < g_pkg.nsprite && g_pkg.sprite[spr].frame_count > 0) {
        const SpriteDef* sp = &g_pkg.sprite[spr];
        int n = (int)sp->frame_count, f = AI(argc, argv, 1) % n;
        const TpagDef* tp;
        double tw, th;
        if (f < 0) f += n;
        tp = &g_pkg.tpag[g_pkg.frames[sp->frame_start + (uint32_t)f]];
        tw = g_pkg.tex[tp->page].w; th = g_pkg.tex[tp->page].h;
        u[0] = tp->sx / tw; u[1] = tp->sy / th;
        u[2] = (tp->sx + tp->sw) / tw; u[3] = (tp->sy + tp->sh) / th;
        u[4] = tp->tx; u[5] = tp->ty;
        u[6] = sp->w ? (double)tp->tw / sp->w : 1; u[7] = sp->h ? (double)tp->th / sp->h : 1;
    }
    for (i = 0; i < 8; i++) arr_set(a, i, v_real(u[i]));
    return v_arr(a);
}
BI(texture_get_uvs) {
    GMArray* a = arr_new(8);
    double u[8] = { 0, 0, 1, 1, 0, 0, 1, 1 };
    int i;
    UNUSED_ARGS;
    for (i = 0; i < 8; i++) arr_set(a, i, v_real(u[i]));
    return v_arr(a);
}
/* página de um ponteiro de textura (ou número de página), -1 se não for página */
static int tex_page_of(Value v) {
    intptr_t c;
    if (v.t == VT_PTR) c = (intptr_t)v.u.p;
    else if (v.t == VT_UNDEF) return -1;
    else c = (intptr_t)v_to_int(v) + 1;
    return (c >= 1 && c <= g_pkg.ntex) ? (int)c - 1 : -1;
}
BI(texture_prefetch) { if (argc > 0) tex_prefetch(tex_page_of(argv[0])); return v_undef(); }
BI(texture_flush) { if (argc > 0) tex_flush(tex_page_of(argv[0])); return v_undef(); }
BI(texturegroup_get_textures) {
    const char* n = AS(argc, argv, 0);
    GMArray* a = arr_new(0);
    int i, k;
    for (i = 0; i < g_pkg.ngroup; i++)
        if (strcmp(g_pkg.group[i].name, n) == 0)
            for (k = 0; k < g_pkg.group[i].npages; k++) arr_set(a, k, v_real(g_pkg.group[i].pages[k]));
    return v_arr(a);
}

/* ---- câmeras / views ---- */
static Camera* cam(int argc, Value* argv) {
    int c = AI(argc, argv, 0);
    return (c >= 0 && c < MAX_CAMERAS) ? &g_game.cams[c] : &g_game.cams[0];
}
BI(view_get_camera) { int v = AI(argc, argv, 0); R_REAL((v >= 0 && v < MAX_VIEWS) ? g_game.views[v].camera : -1); }
BI(view_set_camera) { int v = AI(argc, argv, 0); if (v >= 0 && v < MAX_VIEWS) g_game.views[v].camera = AI(argc, argv, 1); return v_undef(); }
BI(camera_get_view_x) { R_REAL(cam(argc, argv)->x); }
BI(camera_get_view_y) { R_REAL(cam(argc, argv)->y); }
BI(camera_get_view_width) { R_REAL(cam(argc, argv)->w); }
BI(camera_get_view_height) { R_REAL(cam(argc, argv)->h); }
BI(camera_get_view_angle) { R_REAL(cam(argc, argv)->angle); }
BI(camera_get_view_target) { R_REAL(cam(argc, argv)->target); }
BI(camera_get_view_speed_x) { R_REAL(cam(argc, argv)->sx); }
BI(camera_get_view_speed_y) { R_REAL(cam(argc, argv)->sy); }
BI(camera_get_view_border_x) { R_REAL(cam(argc, argv)->bx); }
BI(camera_get_view_border_y) { R_REAL(cam(argc, argv)->by); }
BI(camera_set_view_pos) { Camera* c = cam(argc, argv); c->x = AR(argc, argv, 1); c->y = AR(argc, argv, 2); return v_undef(); }
BI(camera_set_view_size) { Camera* c = cam(argc, argv); c->w = AR(argc, argv, 1); c->h = AR(argc, argv, 2); return v_undef(); }
BI(camera_set_view_target) { cam(argc, argv)->target = AI(argc, argv, 1); return v_undef(); }
BI(camera_set_view_speed) { Camera* c = cam(argc, argv); c->sx = AR(argc, argv, 1); c->sy = AR(argc, argv, 2); return v_undef(); }
BI(camera_set_view_border) { Camera* c = cam(argc, argv); c->bx = AR(argc, argv, 1); c->by = AR(argc, argv, 2); return v_undef(); }
BI(camera_set_view_angle) { cam(argc, argv)->angle = AR(argc, argv, 1); return v_undef(); }

static View* view(int argc, Value* argv) { int v = AI(argc, argv, 0); return (v >= 0 && v < MAX_VIEWS) ? &g_game.views[v] : &g_game.views[0]; }
BI(view_get_xport) { R_REAL(view(argc, argv)->px); }
BI(view_get_yport) { R_REAL(view(argc, argv)->py); }
BI(view_get_wport) { R_REAL(view(argc, argv)->pw); }
BI(view_get_hport) { R_REAL(view(argc, argv)->ph); }
BI(view_get_visible) { R_BOOL(view(argc, argv)->visible); }
BI(view_get_surface_id) { UNUSED_ARGS; R_REAL(-1); }
BI(view_set_xport) { view(argc, argv)->px = AI(argc, argv, 1); return v_undef(); }
BI(view_set_yport) { view(argc, argv)->py = AI(argc, argv, 1); return v_undef(); }
BI(view_set_wport) { view(argc, argv)->pw = AI(argc, argv, 1); return v_undef(); }
BI(view_set_hport) { view(argc, argv)->ph = AI(argc, argv, 1); return v_undef(); }
BI(view_set_visible) { view(argc, argv)->visible = AB(argc, argv, 1); return v_undef(); }
BI(view_set_surface_id) { UNUSED_ARGS; return v_undef(); }

/* ---- GUI / display ---- */
BI(display_get_gui_width) { UNUSED_ARGS; R_REAL(game_gui_w()); }
BI(display_get_gui_height) { UNUSED_ARGS; R_REAL(game_gui_h()); }
BI(display_set_gui_size) { game_set_gui_size(AI(argc, argv, 0), AI(argc, argv, 1)); return v_undef(); }
BI(display_set_gui_maximise) { UNUSED_ARGS; game_set_gui_size(0, 0); return v_undef(); }

/* ---- layers ---- */
static Layer* lay(Value v) {
    if (v.t == VT_STRING) return layer_by_name(v.u.s->s);
    return layer_by_id(v_to_int(v));
}
#define LAY(i) Layer* l = lay(AV(argc, argv, i))

BI(layer_get_id) { Layer* l = layer_by_name(AS(argc, argv, 0)); R_REAL(l ? l->id : -1); }
BI(layer_exists) { LAY(0); R_BOOL(l != NULL); }
BI(layer_get_name) { LAY(0); return v_str(l ? l->name : ""); }
BI(layer_get_depth) { LAY(0); R_REAL(l ? l->depth : 0); }
BI(layer_get_x) { LAY(0); R_REAL(l ? l->x : 0); }
BI(layer_get_y) { LAY(0); R_REAL(l ? l->y : 0); }
BI(layer_get_hspeed) { LAY(0); R_REAL(l ? l->hsp : 0); }
BI(layer_get_vspeed) { LAY(0); R_REAL(l ? l->vsp : 0); }
BI(layer_get_visible) { LAY(0); R_BOOL(l && l->visible); }
BI(layer_x) { LAY(0); if (l) l->x = AR(argc, argv, 1); return v_undef(); }
BI(layer_y) { LAY(0); if (l) l->y = AR(argc, argv, 1); return v_undef(); }
BI(layer_hspeed) { LAY(0); if (l) l->hsp = AR(argc, argv, 1); return v_undef(); }
BI(layer_vspeed) { LAY(0); if (l) l->vsp = AR(argc, argv, 1); return v_undef(); }
BI(layer_set_visible) { LAY(0); if (l) l->visible = AB(argc, argv, 1); return v_undef(); }
BI(layer_depth) {
    LAY(0);
    int i;
    if (!l) return v_undef();
    l->depth = AI(argc, argv, 1);
    for (i = 0; i < g_ninst; i++) if (g_inst[i]->layer == l->id) g_inst[i]->depth = l->depth;
    return v_undef();
}
BI(layer_create) { Layer* l = layer_create(AI(argc, argv, 0), argc > 1 ? AS(argc, argv, 1) : NULL); R_REAL(l->id); }
BI(layer_destroy) { LAY(0); if (l) layer_destroy(l->id); return v_undef(); }
BI(layer_get_all) {
    GMArray* a = arr_new(g_game.nlayers);
    int i;
    UNUSED_ARGS;
    for (i = 0; i < g_game.nlayers; i++) arr_set(a, i, v_real(g_game.layers[i].id));
    return v_arr(a);
}
BI(layer_get_all_elements) {
    LAY(0);
    GMArray* a = arr_new(4);
    int n = 0, i;
    if (l) {
        if (l->type == LAYER_BG) arr_set(a, n++, v_real(l->bg_elem_id));
        if (l->type == LAYER_TILE) arr_set(a, n++, v_real(l->tile_elem_id));
        for (i = 0; i < l->nsprites; i++) arr_set(a, n++, v_real(l->sprites[i].id));
        if (l->type == LAYER_INST)
            for (i = 0; i < g_ninst; i++) if (g_inst[i]->layer == l->id && !g_inst[i]->destroyed) arr_set(a, n++, v_real(g_inst[i]->id));
    }
    return v_arr(a);
}
BI(layer_get_element_type) {
    int idx, e = AI(argc, argv, 0);
    Layer* l = layer_find_element(e, &idx);
    if (!l) R_REAL(inst_find(e) ? 2 : -1);
    R_REAL(idx == -1 ? 1 : idx == -2 ? 5 : 4);
}
BI(layer_force_draw_depth) { UNUSED_ARGS; return v_undef(); }
BI(layer_script_begin) { LAY(0); if (l) v_assign(&l->script_begin, AV(argc, argv, 1)); return v_undef(); }
BI(layer_script_end) { LAY(0); if (l) v_assign(&l->script_end, AV(argc, argv, 1)); return v_undef(); }

/* background */
static Layer* bgl(int argc, Value* argv) { int idx; Layer* l = layer_find_element(AI(argc, argv, 0), &idx); return (l && idx == -1) ? l : NULL; }
BI(layer_background_get_id) { LAY(0); R_REAL(l && l->type == LAYER_BG ? l->bg_elem_id : -1); }
BI(layer_background_exists) { int idx; Layer* l = layer_find_element(AI(argc, argv, 1), &idx); R_BOOL(l && idx == -1); }
BI(layer_background_create) {
    LAY(0);
    if (!l) R_REAL(-1);
    l->type = LAYER_BG; l->bg_elem_id = g_game.next_elem_id++; l->bg_visible = 1;
    l->bg_sprite = AI(argc, argv, 1); l->bg_color = 0xFFFFFF; l->bg_alpha = 1;
    R_REAL(l->bg_elem_id);
}
#define BG_SET(name, field, expr) BI(name) { Layer* l = bgl(argc, argv); if (l) l->field = expr; return v_undef(); }
#define BG_GET(name, expr) BI(name) { Layer* l = bgl(argc, argv); if (!l) R_REAL(0); return expr; }
BG_SET(layer_background_sprite, bg_sprite, AI(argc, argv, 1))
BG_SET(layer_background_change, bg_sprite, AI(argc, argv, 1))
BG_SET(layer_background_visible, bg_visible, AB(argc, argv, 1))
BG_SET(layer_background_alpha, bg_alpha, AR(argc, argv, 1))
BG_SET(layer_background_blend, bg_color, col(argc, argv, 1))
BG_SET(layer_background_speed, bg_speed, AR(argc, argv, 1))
BG_SET(layer_background_index, bg_index, AR(argc, argv, 1))
BG_SET(layer_background_htiled, bg_htiled, AB(argc, argv, 1))
BG_SET(layer_background_vtiled, bg_vtiled, AB(argc, argv, 1))
BG_SET(layer_background_stretch, bg_stretch, AB(argc, argv, 1))
BG_SET(layer_background_xscale, bg_xscale, AR(argc, argv, 1))
BG_SET(layer_background_yscale, bg_yscale, AR(argc, argv, 1))
BG_GET(layer_background_get_sprite, v_real(l->bg_sprite))
BG_GET(layer_background_get_alpha, v_real(l->bg_alpha))
BG_GET(layer_background_get_blend, v_real(l->bg_color))
BG_GET(layer_background_get_index, v_real(l->bg_index))
BG_GET(layer_background_get_htiled, v_bool(l->bg_htiled))
BG_GET(layer_background_get_vtiled, v_bool(l->bg_vtiled))
BG_GET(layer_background_get_stretch, v_bool(l->bg_stretch))
BG_GET(layer_background_get_xscale, v_real(l->bg_xscale))
BG_GET(layer_background_get_yscale, v_real(l->bg_yscale))

/* sprites de layer */
static SpriteElem* sel(int argc, Value* argv) {
    int idx;
    Layer* l = layer_find_element(AI(argc, argv, 0), &idx);
    return (l && idx >= 0) ? &l->sprites[idx] : NULL;
}
BI(layer_sprite_get_id) {
    LAY(0);
    const char* n = AS(argc, argv, 1);
    int i;
    if (l) for (i = 0; i < l->nsprites; i++) if (l->sprites[i].name && strcmp(l->sprites[i].name, n) == 0) R_REAL(l->sprites[i].id);
    R_REAL(-1);
}
#define SE_SET(name, field, expr) BI(name) { SpriteElem* e = sel(argc, argv); if (e) e->field = expr; return v_undef(); }
#define SE_GET(name, field) BI(name) { SpriteElem* e = sel(argc, argv); R_REAL(e ? e->field : 0); }
SE_SET(layer_sprite_alpha, alpha, AR(argc, argv, 1))
SE_SET(layer_sprite_change, sprite, AI(argc, argv, 1))
SE_SET(layer_sprite_x, x, AR(argc, argv, 1))
SE_SET(layer_sprite_y, y, AR(argc, argv, 1))
SE_SET(layer_sprite_speed, speed, AR(argc, argv, 1))
SE_GET(layer_sprite_get_x, x)
SE_GET(layer_sprite_get_y, y)
SE_GET(layer_sprite_get_sprite, sprite)

/* tilemaps */
static Layer* tml(int argc, Value* argv) { int idx; Layer* l = layer_find_element(AI(argc, argv, 0), &idx); return (l && idx == -2) ? l : NULL; }
BI(layer_tilemap_get_id) { LAY(0); R_REAL(l && l->type == LAYER_TILE ? l->tile_elem_id : -1); }
static int cell_at(Layer* l, double px, double py, int* cx, int* cy) {
    const BgDef* bg;
    if (!l || l->tileset < 0 || l->tileset >= g_pkg.nbg) return 0;
    bg = &g_pkg.bg[l->tileset];
    *cx = (int)floor((px - l->x) / bg->tw); *cy = (int)floor((py - l->y) / bg->th);
    return *cx >= 0 && *cy >= 0 && *cx < (int)l->tiles_w && *cy < (int)l->tiles_h;
}
BI(tilemap_get_at_pixel) { Layer* l = tml(argc, argv); int cx, cy; if (!cell_at(l, AR(argc, argv, 1), AR(argc, argv, 2), &cx, &cy)) R_REAL(-1); R_REAL(l->tiles[cy * l->tiles_w + cx]); }
BI(tilemap_set_at_pixel) {
    Layer* l = tml(argc, argv); int cx, cy;
    if (!cell_at(l, AR(argc, argv, 2), AR(argc, argv, 3), &cx, &cy)) R_BOOL(0);
    l->tiles[cy * l->tiles_w + cx] = (uint32_t)v_to_int64(AV(argc, argv, 1));
    R_BOOL(1);
}
BI(tilemap_get_cell_x_at_pixel) { Layer* l = tml(argc, argv); int cx, cy; if (!cell_at(l, AR(argc, argv, 1), AR(argc, argv, 2), &cx, &cy)) R_REAL(-1); R_REAL(cx); }
BI(tilemap_get_cell_y_at_pixel) { Layer* l = tml(argc, argv); int cx, cy; if (!cell_at(l, AR(argc, argv, 1), AR(argc, argv, 2), &cx, &cy)) R_REAL(-1); R_REAL(cy); }
BI(tilemap_get) {
    Layer* l = tml(argc, argv); int cx = AI(argc, argv, 1), cy = AI(argc, argv, 2);
    if (!l || cx < 0 || cy < 0 || cx >= (int)l->tiles_w || cy >= (int)l->tiles_h) R_REAL(-1);
    R_REAL(l->tiles[cy * l->tiles_w + cx]);
}
BI(tilemap_get_tileset) { Layer* l = tml(argc, argv); R_REAL(l ? l->tileset : -1); }
BI(tilemap_get_tile_width) { Layer* l = tml(argc, argv); R_REAL(l && l->tileset >= 0 ? g_pkg.bg[l->tileset].tw : 0); }
BI(tilemap_get_tile_height) { Layer* l = tml(argc, argv); R_REAL(l && l->tileset >= 0 ? g_pkg.bg[l->tileset].th : 0); }
BI(tile_set_empty) { R_REAL((double)((uint32_t)v_to_int64(AV(argc, argv, 0)) & ~0x7FFFFu)); }
BI(tile_get_index) { R_REAL((double)((uint32_t)v_to_int64(AV(argc, argv, 0)) & 0x7FFFFu)); }

const BuiltinEntry bi_draw_tab[] = {
    REG(draw_self), REG(draw_sprite), REG(draw_sprite_ext), REG(draw_sprite_part), REG(draw_sprite_part_ext),
    REG(draw_sprite_stretched_ext), REG(draw_sprite_tiled), REG(draw_sprite_tiled_ext),
    REG(draw_set_alpha), REG(draw_get_alpha), REG(draw_set_color), REGN("draw_set_colour", draw_set_color),
    REG(draw_get_color), REGN("draw_get_colour", draw_get_color), REG(draw_set_font), REG(draw_get_font),
    REG(draw_set_halign), REG(draw_get_halign), REG(draw_set_valign), REG(draw_get_valign),
    REG(draw_text), REG(draw_text_color), REGN("draw_text_colour", draw_text_color), REG(draw_text_ext_transformed),
    REG(font_add_sprite_ext), REG(font_add), REG(font_delete), REG(font_add_enable_aa), REG(font_get_info),
    REG(draw_rectangle), REG(draw_rectangle_color), REGN("draw_rectangle_colour", draw_rectangle_color),
    REG(draw_circle), REG(draw_circle_color), REG(draw_line_width), REG(draw_triangle_color), REG(draw_healthbar),
    REG(draw_clear), REG(draw_clear_alpha),
    REG(surface_create), REG(surface_free), REG(surface_exists), REG(surface_set_target), REG(surface_reset_target),
    REG(surface_get_target), REG(surface_get_width), REG(surface_get_height), REG(surface_get_texture),
    REG(surface_getpixel), REG(surface_resize), REG(draw_surface), REG(draw_surface_ext),
    REG(sprite_create_from_surface), REG(application_surface_draw_enable), REG(application_get_position),
    REG(gpu_set_blendmode), REG(gpu_set_blendmode_ext), REG(gpu_set_blendenable),
    REG(gpu_set_alphatestenable), REG(gpu_set_alphatestref), REG(gpu_set_colorwriteenable),
    REG(gpu_set_texfilter), REG(gpu_set_texfilter_ext),
    REG(shader_set), REG(shader_reset), REG(shader_current), REG(shader_is_compiled),
    REG(shader_get_uniform), REG(shader_get_sampler_index),
    REG(shader_set_uniform_f), REG(shader_set_uniform_i), REG(shader_set_uniform_f_array), REG(texture_set_stage),
    REG(texture_get_texel_width), REG(texture_get_texel_height),
    REGN("texture_get_width", texture_get_size), REGN("texture_get_height", texture_get_size),
    REG(texture_get_uvs), REG(sprite_get_texture), REG(sprite_get_uvs),
    REG(texturegroup_get_textures), REG(texture_prefetch), REG(texture_flush),
    REG(view_get_camera), REG(view_set_camera), REG(camera_get_view_x), REG(camera_get_view_y),
    REG(camera_get_view_width), REG(camera_get_view_height), REG(camera_get_view_angle), REG(camera_get_view_target),
    REG(camera_get_view_speed_x), REG(camera_get_view_speed_y), REG(camera_get_view_border_x),
    REG(camera_get_view_border_y), REG(camera_set_view_pos), REG(camera_set_view_size), REG(camera_set_view_target),
    REG(camera_set_view_speed), REG(camera_set_view_border), REG(camera_set_view_angle),
    REG(view_get_xport), REG(view_get_yport), REG(view_get_wport), REG(view_get_hport), REG(view_get_visible),
    REG(view_get_surface_id), REG(view_set_xport), REG(view_set_yport), REG(view_set_wport), REG(view_set_hport),
    REG(view_set_visible), REG(view_set_surface_id),
    REG(display_get_gui_width), REG(display_get_gui_height), REG(display_set_gui_size), REG(display_set_gui_maximise),
    REG(layer_get_id), REG(layer_exists), REG(layer_get_name), REG(layer_get_depth), REG(layer_get_x), REG(layer_get_y),
    REG(layer_get_hspeed), REG(layer_get_vspeed), REG(layer_get_visible), REG(layer_x), REG(layer_y), REG(layer_hspeed),
    REG(layer_vspeed), REG(layer_set_visible), REG(layer_depth), REG(layer_create), REG(layer_destroy),
    REG(layer_get_all), REG(layer_get_all_elements), REG(layer_get_element_type), REG(layer_force_draw_depth),
    REG(layer_script_begin), REG(layer_script_end),
    REG(layer_background_get_id), REG(layer_background_exists), REG(layer_background_create),
    REG(layer_background_sprite), REG(layer_background_change), REG(layer_background_visible),
    REG(layer_background_alpha), REG(layer_background_blend), REG(layer_background_speed),
    REG(layer_background_index), REG(layer_background_htiled), REG(layer_background_vtiled),
    REG(layer_background_stretch), REG(layer_background_xscale), REG(layer_background_yscale),
    REG(layer_background_get_sprite), REG(layer_background_get_alpha), REG(layer_background_get_blend),
    REG(layer_background_get_index), REG(layer_background_get_htiled), REG(layer_background_get_vtiled),
    REG(layer_background_get_stretch), REG(layer_background_get_xscale), REG(layer_background_get_yscale),
    REG(layer_sprite_get_id), REG(layer_sprite_alpha), REG(layer_sprite_change), REG(layer_sprite_x),
    REG(layer_sprite_y), REG(layer_sprite_speed), REG(layer_sprite_get_x), REG(layer_sprite_get_y),
    REG(layer_sprite_get_sprite),
    REG(layer_tilemap_get_id), REG(tilemap_get_at_pixel), REG(tilemap_set_at_pixel), REG(tilemap_get_cell_x_at_pixel),
    REG(tilemap_get_cell_y_at_pixel), REG(tilemap_get), REG(tilemap_get_tileset), REG(tilemap_get_tile_width),
    REG(tilemap_get_tile_height), REG(tile_set_empty), REG(tile_get_index),
    { NULL, NULL }
};
