/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "draw.h"
#include "pkg.h"
#include "texmgr.h"
#include "softpal.h"
#include "vm.h"
#include "../platform/platform.h"
#include <math.h>

#define PI 3.14159265358979323846

DrawState g_draw;
int g_trace_draw;   /* PT_TRACE_DRAW=N: loga as N primeiras chamadas de sprite */

/* transformação mundo -> alvo: p' = (p - v0) * s, girado pelo ângulo da câmera */
static double g_vx, g_vy, g_sx = 1, g_sy = 1, g_ox, g_oy, g_cos = 1, g_sin = 0, g_cx, g_cy;
static int g_game_w, g_game_h;

void draw_init(int game_w, int game_h) {
    g_game_w = game_w; g_game_h = game_h;
    if (getenv("PT_TRACE_DRAW")) g_trace_draw = atoi(getenv("PT_TRACE_DRAW"));
    g_draw.color = 0xFFFFFF; g_draw.alpha = 1; g_draw.font = -1;
    draw_set_identity();
}

/* A transformação vai para o backend como matriz (os vértices ficam em coordenadas
 * de mundo, como no GM: shaders como shd_clip_mask dependem disso). */
static void push_xf(void) {
    float m[6];
    m[0] = (float)(g_sx * g_cos); m[1] = (float)(-g_sx * g_sin);
    m[2] = (float)(g_sy * g_sin); m[3] = (float)(g_sy * g_cos);
    m[4] = (float)(g_ox + g_sx * (g_cx + g_cos * (-g_vx - g_cx) - g_sin * (-g_vy - g_cy)));
    m[5] = (float)(g_oy + g_sy * (g_cy + g_sin * (-g_vx - g_cx) + g_cos * (-g_vy - g_cy)));
    gfx_set_transform(m);
}

void draw_set_view(double vx, double vy, double vw, double vh, double angle, int px, int py, int pw, int ph) {
    g_vx = vx; g_vy = vy;
    g_sx = vw > 0 ? pw / vw : 1; g_sy = vh > 0 ? ph / vh : 1;
    g_ox = px; g_oy = py;
    g_cx = vw / 2; g_cy = vh / 2;
    g_cos = cos(angle * PI / 180); g_sin = sin(angle * PI / 180);
    push_xf();
}
void draw_set_identity(void) {
    g_vx = g_vy = 0; g_sx = g_sy = 1; g_ox = g_oy = 0; g_cos = 1; g_sin = 0; g_cx = g_cy = 0;
    push_xf();
}

/* vértices ficam em coordenadas de mundo; o backend aplica a matriz */
PT_INLINE void xf(double x, double y, float* ox, float* oy) {
    *ox = (float)x;
    *oy = (float)y;
}

PT_INLINE void set_col(GfxVert* v, uint32_t c, double a) {
    v->r = (uint8_t)(c & 0xFF); v->g = (uint8_t)((c >> 8) & 0xFF); v->b = (uint8_t)((c >> 16) & 0xFF);
    v->a = (uint8_t)(a <= 0 ? 0 : a >= 1 ? 255 : a * 255 + 0.5);
}

/* PT_PROBE=x,y (depuração): loga cada desenho cujo retângulo, já em pixels do alvo, cobre o ponto */
static void probe(GfxTex* tex, const GfxVert* v, int n) {
    static int on = -1;
    static float px, py;
    float m[6], x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
    int i;
    if (on < 0) { const char* s = getenv("PT_PROBE"); on = s && sscanf(s, "%f,%f", &px, &py) == 2; }
    if (!on || g_trace_draw <= 0) return;
    m[0] = (float)(g_sx * g_cos); m[1] = (float)(-g_sx * g_sin);
    m[2] = (float)(g_sy * g_sin); m[3] = (float)(g_sy * g_cos);
    m[4] = (float)(g_ox + g_sx * (g_cx + g_cos * (-g_vx - g_cx) - g_sin * (-g_vy - g_cy)));
    m[5] = (float)(g_oy + g_sy * (g_cy + g_sin * (-g_vx - g_cx) + g_cos * (-g_vy - g_cy)));
    for (i = 0; i < n; i++) {
        float X = m[0] * v[i].x + m[1] * v[i].y + m[4], Y = m[2] * v[i].x + m[3] * v[i].y + m[5];
        if (X < x0) x0 = X;
        if (X > x1) x1 = X;
        if (Y < y0) y0 = Y;
        if (Y > y1) y1 = Y;
    }
    if (px < x0 || px > x1 || py < y0 || py > y1) return;
    g_trace_draw--;
    pt_log("[probe] (%.0f,%.0f)-(%.0f,%.0f) tex=%p uv=(%.3f,%.3f) cor=%02x%02x%02x a=%d alvo=%d em %s", x0, y0, x1, y1,
           (void*)tex, v[0].u, v[0].v, v[0].r, v[0].g, v[0].b, v[0].a, surf_current(), g_frame ? g_pkg.code[g_frame->code].name : "-");
}
#define gfx_triangles(t, v, n) (probe((t), (v), (n)), gfx_triangles((t), (v), (n)))

/* Quad (4 cantos em coordenadas de mundo, sentido horário a partir do topo-esquerdo) */
static void quad(GfxTex* tex, const double* wx, const double* wy, float u0, float v0, float u1, float v1,
                 uint32_t c, double a) {
    GfxVert q[6];
    float x[4], y[4];
    int i;
    for (i = 0; i < 4; i++) xf(wx[i], wy[i], &x[i], &y[i]);
    q[0].x = x[0]; q[0].y = y[0]; q[0].u = u0; q[0].v = v0;
    q[1].x = x[1]; q[1].y = y[1]; q[1].u = u1; q[1].v = v0;
    q[2].x = x[2]; q[2].y = y[2]; q[2].u = u1; q[2].v = v1;
    q[3] = q[0];
    q[4] = q[2];
    q[5].x = x[3]; q[5].y = y[3]; q[5].u = u0; q[5].v = v1;
    for (i = 0; i < 6; i++) set_col(&q[i], c, a);
    gfx_triangles(tex, q, 6);
}

static const TpagDef* sprite_frame(int spr, double frame) {
    const SpriteDef* sp;
    int n, f;
    if (spr < 0 || spr >= g_pkg.nsprite) return NULL;
    sp = &g_pkg.sprite[spr];
    n = (int)sp->frame_count;
    if (n <= 0) return NULL;
    f = (int)floor(frame);
    f %= n; if (f < 0) f += n;
    return &g_pkg.tpag[g_pkg.frames[sp->frame_start + (uint32_t)f]];
}

/* Desenha uma região (sx,sy,sw,sh) de uma TPAG, já descontado o recorte, em espaço local
 * do sprite (antes de escala/rotação), com origem (ox,oy). */
static void draw_tpag_local(const TpagDef* tp, double lx0, double ly0, double lx1, double ly1,
                            float u0, float v0, float u1, float v1,
                            double x, double y, double xs, double ys, double rot, uint32_t color, double alpha) {
    GfxTex* tex = tex_page(tp->page);
    double cx[4], cy[4], lx[4] = { lx0, lx1, lx1, lx0 }, ly[4] = { ly0, ly0, ly1, ly1 };
    double a = rot * PI / 180, c = rot == 0 ? 1.0 : cos(a), s = rot == 0 ? 0.0 : sin(a);   /* sem rotação: sem cos/sin (mesmo valor) */
    int i;
    if (softpal_active()) {
        /* shd_pal_swapper: na GPU quando o backend tem (PS3), com as páginas em RGBA exato; enquanto
         * elas não chegam (só na primeira vez), recolore a região na CPU */
        GfxTex* rt = NULL;
        int palpage, gpu = 0;
        float pp[4], nrows;
        if (gfx_palswap_supported() && softpal_gpu_params(&palpage, pp, &nrows)) {
            GfxTex* ex = tex_page_exact(tp->page);
            GfxTex* pt = tex_page_exact(palpage);
            if (ex && pt) { tex = ex; gfx_palswap(pt, pp, nrows); gpu = 1; }
            else gfx_palswap(NULL, NULL, 0);
        }
        if (!gpu) rt = softpal_region((int)(tp - g_pkg.tpag));
        if (rt) {
            float tw = (float)g_pkg.tex[tp->page].w, th = (float)g_pkg.tex[tp->page].h;
            u0 = (u0 * tw - tp->sx) / tp->sw; u1 = (u1 * tw - tp->sx) / tp->sw;
            v0 = (v0 * th - tp->sy) / tp->sh; v1 = (v1 * th - tp->sy) / tp->sh;
            tex = rt;
        }
    }
    if (!tex) return;
    for (i = 0; i < 4; i++) {
        double px = lx[i] * xs, py = ly[i] * ys;
        cx[i] = x + px * c + py * s;
        cy[i] = y - px * s + py * c;
    }
    quad(tex, cx, cy, u0, v0, u1, v1, color, alpha);
}

void draw_sprite_full(int spr, double frame, double x, double y, double xs, double ys,
                      double rot, uint32_t color, double alpha) {
    const TpagDef* tp = sprite_frame(spr, frame);
    const SpriteDef* sp;
    float tw, th;
    if (!tp) return;
    sp = &g_pkg.sprite[spr];
    if (g_trace_draw > 0) {
        float px, py;
        xf(x, y, &px, &py);
        g_trace_draw--;
        pt_log("[draw] spr=%s f=%.1f mundo=(%.1f,%.1f) tela=(%.1f,%.1f) esc=(%.2f,%.2f) a=%.2f pág=%d",
               sp->name, frame, x, y, px, py, xs, ys, alpha, tp->page);
    }
    tw = (float)g_pkg.tex[tp->page].w; th = (float)g_pkg.tex[tp->page].h;
    draw_tpag_local(tp, tp->tx - sp->ox, tp->ty - sp->oy, tp->tx + tp->tw - sp->ox, tp->ty + tp->th - sp->oy,
                    tp->sx / tw, tp->sy / th, (tp->sx + tp->sw) / tw, (tp->sy + tp->sh) / th,
                    x, y, xs, ys, rot, color, alpha);
}

void draw_sprite_part_full(int spr, double frame, double left, double top, double w, double h,
                           double x, double y, double xs, double ys, uint32_t color, double alpha) {
    const TpagDef* tp = sprite_frame(spr, frame);
    double l0, t0, l1, t1;
    float tw, th;
    if (!tp) return;
    /* interseção da parte pedida com a área efetiva da TPAG (que pode ter sido recortada) */
    l0 = left > tp->tx ? left : tp->tx;
    t0 = top > tp->ty ? top : tp->ty;
    l1 = (left + w) < (tp->tx + tp->tw) ? (left + w) : (tp->tx + tp->tw);
    t1 = (top + h) < (tp->ty + tp->th) ? (top + h) : (tp->ty + tp->th);
    if (l1 <= l0 || t1 <= t0) return;
    tw = (float)g_pkg.tex[tp->page].w; th = (float)g_pkg.tex[tp->page].h;
    draw_tpag_local(tp, l0 - left, t0 - top, l1 - left, t1 - top,
                    (float)((tp->sx + (l0 - tp->tx)) / tw), (float)((tp->sy + (t0 - tp->ty)) / th),
                    (float)((tp->sx + (l1 - tp->tx)) / tw), (float)((tp->sy + (t1 - tp->ty)) / th),
                    x, y, xs, ys, 0, color, alpha);
}

void draw_sprite_stretched(int spr, double frame, double x, double y, double w, double h, uint32_t color, double alpha) {
    const SpriteDef* sp;
    if (spr < 0 || spr >= g_pkg.nsprite) return;
    sp = &g_pkg.sprite[spr];
    if (sp->w <= 0 || sp->h <= 0) return;
    draw_sprite_part_full(spr, frame, 0, 0, sp->w, sp->h, x, y, w / sp->w, h / sp->h, color, alpha);
}

void draw_sprite_tiled_full(int spr, double frame, double x, double y, double xs, double ys, uint32_t color, double alpha,
                            int htile, int vtile) {
    const SpriteDef* sp;
    double w, h, x0, y0, xx, yy, x1, y1;
    double vw = g_sx ? g_game_w / g_sx : g_game_w, vh = g_sy ? g_game_h / g_sy : g_game_h;
    if (spr < 0 || spr >= g_pkg.nsprite) return;
    sp = &g_pkg.sprite[spr];
    w = sp->w * xs; h = sp->h * ys;
    if (w <= 0.5 || h <= 0.5) return;
    /* cobre a área visível da view atual */
    x0 = htile ? x - ceil((x - g_vx) / w) * w : x;
    y0 = vtile ? y - ceil((y - g_vy) / h) * h : y;
    x1 = htile ? g_vx + vw : x0 + w;
    y1 = vtile ? g_vy + vh : y0 + h;
    for (yy = y0; yy < y1; yy += h)
        for (xx = x0; xx < x1; xx += w)
            draw_sprite_full(spr, frame, xx + sp->ox * xs, yy + sp->oy * ys, xs, ys, 0, color, alpha);
}

void draw_tile(int tileset, uint32_t data, double x, double y, double alpha) {
    const BgDef* bg;
    const TpagDef* tp;
    uint32_t idx = data & 0x7FFFF;
    int col, row, mirror = (data >> 28) & 1, flip = (data >> 29) & 1;
    double sx, sy;
    float tw, th, u0, v0, u1, v1, t;
    double cx[4], cy[4];
    GfxTex* tex;
    if (idx == 0 || tileset < 0 || tileset >= g_pkg.nbg) return;
    bg = &g_pkg.bg[tileset];
    if (bg->tpag == 0xFFFFFFFFu || !bg->cols) return;
    tp = &g_pkg.tpag[bg->tpag];
    col = (int)(idx % bg->cols); row = (int)(idx / bg->cols);
    sx = tp->sx + col * (bg->tw + 2 * bg->bx) + bg->bx - tp->tx;
    sy = tp->sy + row * (bg->th + 2 * bg->by) + bg->by - tp->ty;
    tex = tex_page(tp->page);
    if (!tex) return;
    tw = (float)g_pkg.tex[tp->page].w; th = (float)g_pkg.tex[tp->page].h;
    u0 = (float)(sx / tw); v0 = (float)(sy / th);
    u1 = (float)((sx + bg->tw) / tw); v1 = (float)((sy + bg->th) / th);
    if (mirror) { t = u0; u0 = u1; u1 = t; }
    if (flip) { t = v0; v0 = v1; v1 = t; }
    cx[0] = x; cy[0] = y; cx[1] = x + bg->tw; cy[1] = y; cx[2] = x + bg->tw; cy[2] = y + bg->th; cx[3] = x; cy[3] = y + bg->th;
    /* bit 30 (rotação 90°) fica para o M3 */
    quad(tex, cx, cy, u0, v0, u1, v1, 0xFFFFFF, alpha);
}

void draw_rect(double x1, double y1, double x2, double y2, uint32_t c1, uint32_t c2, uint32_t c3, uint32_t c4,
               double alpha, int outline) {
    if (g_trace_draw > 0) { g_trace_draw--; pt_log("[draw] rect (%.0f,%.0f)-(%.0f,%.0f) cor=%06x a=%.2f alvo=%d em %s", x1, y1, x2, y2, c1, alpha, surf_current(), g_frame ? g_pkg.code[g_frame->code].name : "-"); }
    if (outline) {
        draw_line_w(x1, y1, x2 + 1, y1, 1, c1, c2, alpha);
        draw_line_w(x2 + 0.5, y1, x2 + 0.5, y2 + 1, 1, c2, c3, alpha);
        draw_line_w(x2 + 1, y2 + 0.5, x1, y2 + 0.5, 1, c3, c4, alpha);
        draw_line_w(x1 + 0.5, y2, x1 + 0.5, y1, 1, c4, c1, alpha);
        return;
    }
    {
        GfxVert q[6];
        float x[4], y[4];
        uint32_t cs[4] = { c1, c2, c3, c4 };
        int order[6] = { 0, 1, 2, 0, 2, 3 }, i;
        xf(x1, y1, &x[0], &y[0]); xf(x2 + 1, y1, &x[1], &y[1]);
        xf(x2 + 1, y2 + 1, &x[2], &y[2]); xf(x1, y2 + 1, &x[3], &y[3]);
        for (i = 0; i < 6; i++) {
            int k = order[i];
            q[i].x = x[k]; q[i].y = y[k]; q[i].u = q[i].v = 0;
            set_col(&q[i], cs[k], alpha);
        }
        gfx_triangles(NULL, q, 6);
    }
}

void draw_line_w(double x1, double y1, double x2, double y2, double w, uint32_t c1, uint32_t c2, double alpha) {
    double dx = x2 - x1, dy = y2 - y1, len = sqrt(dx * dx + dy * dy), nx, ny;
    GfxVert q[6];
    float x[4], y[4];
    uint32_t cs[4] = { c1, c2, c2, c1 };
    int order[6] = { 0, 1, 2, 0, 2, 3 }, i;
    if (len <= 0) return;
    nx = -dy / len * w / 2; ny = dx / len * w / 2;
    xf(x1 + nx, y1 + ny, &x[0], &y[0]); xf(x2 + nx, y2 + ny, &x[1], &y[1]);
    xf(x2 - nx, y2 - ny, &x[2], &y[2]); xf(x1 - nx, y1 - ny, &x[3], &y[3]);
    for (i = 0; i < 6; i++) {
        int k = order[i];
        q[i].x = x[k]; q[i].y = y[k]; q[i].u = q[i].v = 0;
        set_col(&q[i], cs[k], alpha);
    }
    gfx_triangles(NULL, q, 6);
}

void draw_tri(double x1, double y1, double x2, double y2, double x3, double y3,
              uint32_t c1, uint32_t c2, uint32_t c3, double alpha, int outline) {
    GfxVert q[3];
    if (outline) {
        draw_line_w(x1, y1, x2, y2, 1, c1, c2, alpha);
        draw_line_w(x2, y2, x3, y3, 1, c2, c3, alpha);
        draw_line_w(x3, y3, x1, y1, 1, c3, c1, alpha);
        return;
    }
    xf(x1, y1, &q[0].x, &q[0].y); xf(x2, y2, &q[1].x, &q[1].y); xf(x3, y3, &q[2].x, &q[2].y);
    q[0].u = q[0].v = q[1].u = q[1].v = q[2].u = q[2].v = 0;
    set_col(&q[0], c1, alpha); set_col(&q[1], c2, alpha); set_col(&q[2], c3, alpha);
    gfx_triangles(NULL, q, 3);
}

void draw_circle_full(double x, double y, double r, uint32_t c1, uint32_t c2, double alpha, int outline) {
    int i, n = 24;
    for (i = 0; i < n; i++) {
        double a0 = 2 * PI * i / n, a1 = 2 * PI * (i + 1) / n;
        double x0 = x + r * cos(a0), y0 = y + r * sin(a0), xa = x + r * cos(a1), ya = y + r * sin(a1);
        if (outline) draw_line_w(x0, y0, xa, ya, 1, c2, c2, alpha);
        else draw_tri(x, y, x0, y0, xa, ya, c1, c2, c2, alpha, 0);
    }
}

void draw_clear_color(uint32_t color, double alpha) {
    if (g_trace_draw > 0) { g_trace_draw--; pt_log("[draw] clear cor=%06x a=%.2f alvo=%d", color, alpha, surf_current()); }
    gfx_clear((uint8_t)(color & 0xFF), (uint8_t)((color >> 8) & 0xFF), (uint8_t)((color >> 16) & 0xFF),
              (uint8_t)(alpha <= 0 ? 0 : alpha >= 1 ? 255 : alpha * 255));
}

/* =================================================================== fontes */
#define MAX_FONTS 64
#define FONT_SPRITE_BASE 100
typedef struct { int used, spr, prop, sep; char map[512]; int maplen; } SpriteFont;
static SpriteFont g_fonts[MAX_FONTS];

int font_add_sprite(int spr, const char* map, int prop, int sep) {
    int i;
    for (i = 0; i < MAX_FONTS; i++) if (!g_fonts[i].used) break;
    if (i == MAX_FONTS) return -1;
    g_fonts[i].used = 1; g_fonts[i].spr = spr; g_fonts[i].prop = prop; g_fonts[i].sep = sep;
    strncpy(g_fonts[i].map, map, sizeof g_fonts[i].map - 1);
    g_fonts[i].maplen = (int)strlen(g_fonts[i].map);
    return FONT_SPRITE_BASE + i;
}

/* sprite de uma fonte de sprite, ou -1 */
int font_sprite_of(int font) {
    int f = font - FONT_SPRITE_BASE;
    return (f >= 0 && f < MAX_FONTS && g_fonts[f].used) ? g_fonts[f].spr : -1;
}

static SpriteFont* cur_font(void) {
    int f = g_draw.font - FONT_SPRITE_BASE;
    if (f < 0 || f >= MAX_FONTS || !g_fonts[f].used) return NULL;
    return &g_fonts[f];
}

/* fonte do chunk FONT (índices 0..nfont-1) */
static const FontDef* chunk_font(void) {
    int f = g_draw.font;
    if (f < 0 || f >= g_pkg.nfont || g_pkg.font[f].tpag == 0xFFFFFFFFu) return NULL;
    return &g_pkg.font[f];
}
static const GlyphDef* chunk_glyph(const FontDef* fd, uint32_t ch) {
    uint32_t lo = 0, hi = fd->gcount;
    /* os glifos vêm ordenados por caractere */
    while (lo < hi) {
        uint32_t mid = (lo + hi) / 2;
        const GlyphDef* g = &g_pkg.glyph[fd->gstart + mid];
        if (g->ch == ch) return g;
        if (g->ch < ch) lo = mid + 1; else hi = mid;
    }
    return NULL;
}

/* Decodifica um caractere UTF-8 e avança */
static uint32_t utf8_next(const char** s) {
    const uint8_t* p = (const uint8_t*)*s;
    uint32_t c = *p++;
    if (c >= 0xC0) {
        int n = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : 1;
        c &= (0x3F >> n);
        while (n-- && (*p & 0xC0) == 0x80) c = (c << 6) | (*p++ & 0x3F);
    }
    *s = (const char*)p;
    return c;
}

static double cf_line_width(const FontDef* fd, const char* s, const char* e);
static void cf_draw(const FontDef* fd, double x, double y, const char* s, double sep, double xs, double ys,
                    uint32_t color, double alpha);

static int glyph_index(SpriteFont* f, uint32_t ch) {
    const char* p = f->map;
    int i = 0;
    while (*p) { if (utf8_next(&p) == ch) return i; i++; }
    return -1;
}

static double glyph_adv(SpriteFont* f, uint32_t ch) {
    const SpriteDef* sp = &g_pkg.sprite[f->spr];
    int gi = glyph_index(f, ch);
    if (gi < 0 || !f->prop) return sp->w + f->sep;
    {
        const TpagDef* tp = &g_pkg.tpag[g_pkg.frames[sp->frame_start + (uint32_t)(gi % (int)sp->frame_count)]];
        return tp->tw + f->sep;
    }
}

static double line_width(SpriteFont* f, const char* s, const char* e) {
    double w = 0;
    while (s < e) w += glyph_adv(f, utf8_next(&s));
    return w;
}

static double font_h(SpriteFont* f) { return g_pkg.sprite[f->spr].h; }

double text_width(const char* s) {
    SpriteFont* f = cur_font();
    double best = 0;
    if (!f) {
        const FontDef* fd = chunk_font();
        if (!fd) return (double)strlen(s) * 8;
        while (*s) {
            const char* e = strchr(s, '\n');
            double w;
            if (!e) e = s + strlen(s);
            w = cf_line_width(fd, s, e);
            if (w > best) best = w;
            s = *e ? e + 1 : e;
        }
        return best;
    }
    while (*s) {
        const char* e = strchr(s, '\n');
        double w;
        if (!e) e = s + strlen(s);
        w = line_width(f, s, e);
        if (w > best) best = w;
        s = *e ? e + 1 : e;
    }
    return best;
}

double text_height(const char* s) {
    SpriteFont* f = cur_font();
    int lines = 1;
    while (*s) if (*s++ == '\n') lines++;
    if (!f && chunk_font()) return lines * (double)chunk_font()->lineh;
    return lines * (f ? font_h(f) : 16);
}

void draw_text_full(double x, double y, const char* s, double sep, double maxw, double xs, double ys, double angle,
                    uint32_t c1, uint32_t c2, uint32_t c3, uint32_t c4, double alpha) {
    SpriteFont* f = cur_font();
    const SpriteDef* sp;
    double lh, total_h, yy;
    int lines = 1;
    const char* p;
    (void)maxw; (void)c2; (void)c3; (void)c4; (void)angle;
    if (!f) {
        const FontDef* fd = chunk_font();
        if (fd) cf_draw(fd, x, y, s, sep, xs, ys, c1, alpha);
        else pt_log_once("nofont", "draw_text sem fonte válida (font=%d)", g_draw.font);
        return;
    }
    sp = &g_pkg.sprite[f->spr];
    lh = sep > 0 ? sep : font_h(f);
    for (p = s; *p; p++) if (*p == '\n') lines++;
    total_h = lines * lh;
    yy = y - (g_draw.valign == 1 ? total_h / 2 : g_draw.valign == 2 ? total_h : 0) * ys;
    while (1) {
        const char* e = strchr(s, '\n');
        double lw, xx;
        if (!e) e = s + strlen(s);
        lw = line_width(f, s, e);
        xx = x - (g_draw.halign == 1 ? lw / 2 : g_draw.halign == 2 ? lw : 0) * xs;
        while (s < e) {
            uint32_t ch = utf8_next(&s);
            int gi = glyph_index(f, ch);
            if (gi >= 0) draw_sprite_full(f->spr, gi, xx + sp->ox * xs, yy + sp->oy * ys, xs, ys, 0, c1, alpha);
            xx += glyph_adv(f, ch) * xs;
        }
        if (!*e) break;
        s = e + 1;
        yy += lh * ys;
    }
}

/* ---- desenho com fonte do chunk FONT ---- */
static double cf_line_width(const FontDef* fd, const char* s, const char* e) {
    double w = 0;
    while (s < e) { const GlyphDef* g = chunk_glyph(fd, utf8_next(&s)); if (g) w += g->shift; }
    return w;
}
static void cf_draw(const FontDef* fd, double x, double y, const char* s, double sep, double xs, double ys,
                    uint32_t color, double alpha) {
    const TpagDef* tp = &g_pkg.tpag[fd->tpag];
    GfxTex* tex = tex_page(tp->page);
    float tw, th;
    double lh = sep > 0 ? sep : fd->lineh, yy;
    int lines = 1;
    const char* p;
    if (!tex) return;
    tw = (float)g_pkg.tex[tp->page].w; th = (float)g_pkg.tex[tp->page].h;
    for (p = s; *p; p++) if (*p == '\n') lines++;
    yy = y - (g_draw.valign == 1 ? lines * lh / 2 : g_draw.valign == 2 ? lines * lh : 0) * ys;
    for (;;) {
        const char* e = strchr(s, '\n');
        double xx;
        if (!e) e = s + strlen(s);
        xx = x - (g_draw.halign == 1 ? cf_line_width(fd, s, e) / 2 : g_draw.halign == 2 ? cf_line_width(fd, s, e) : 0) * xs;
        while (s < e) {
            const GlyphDef* g = chunk_glyph(fd, utf8_next(&s));
            if (!g) continue;
            if (g->w && g->h) {
                double cx[4], cy[4];
                double gx = xx + g->offset * xs, gy = yy;
                float u0 = (float)((tp->sx + g->x) / tw), v0 = (float)((tp->sy + g->y) / th);
                float u1 = (float)((tp->sx + g->x + g->w) / tw), v1 = (float)((tp->sy + g->y + g->h) / th);
                cx[0] = gx; cy[0] = gy; cx[1] = gx + g->w * xs; cy[1] = gy;
                cx[2] = gx + g->w * xs; cy[2] = gy + g->h * ys; cx[3] = gx; cy[3] = gy + g->h * ys;
                quad(tex, cx, cy, u0, v0, u1, v1, color, alpha);
            }
            xx += g->shift * xs;
        }
        if (!*e) break;
        s = e + 1;
        yy += lh * ys;
    }
}

/* ================================================================= surfaces */
#define MAX_SURF 256
typedef struct { GfxTex* tex; int w, h; } Surf;
static Surf g_surf[MAX_SURF];
static int g_stack[16], g_nstack;
static int g_app = 0;        /* application_surface = slot 0 (render target próprio) */
static int g_base_is_app = 1; /* alvo base: application_surface (mundo) ou back buffer (post-draw/GUI) */
int g_app_auto_draw = 1;

static GfxTex* base_tex(void) { return g_base_is_app ? g_surf[g_app].tex : NULL; }

/* Render target novo já limpo (transparente). A memória de vídeo nova vem com lixo no OpenGL e
 * na RSX; no GM (DirectX) a surface nova sai zerada na prática, e o jogo conta com isso (sem
 * limpar, aparecem "linhas" com restos de outras texturas no HUD). */
static GfxTex* new_target(int w, int h) {
    GfxTex* t = gfx_target_create(w, h);
    if (t) {
        gfx_set_target(t);
        gfx_clear(0, 0, 0, 0);
        gfx_set_target(g_nstack ? g_surf[g_stack[g_nstack - 1]].tex : base_tex());
        push_xf();
    }
    return t;
}

/* Garante que a application_surface tenha o tamanho pedido (extensão das portas). */
static int g_app_req_w, g_app_req_h;   /* tamanho pedido pelo jogo (surface_resize) */
void surf_app_ensure(int w, int h) {
    if (g_app_req_w > 0) { w = g_app_req_w; h = g_app_req_h; }
    if (w <= 0) w = g_game_w;
    if (h <= 0) h = g_game_h;
    if (g_surf[g_app].tex && g_surf[g_app].w == w && g_surf[g_app].h == h) return;
    if (g_surf[g_app].tex) gfx_tex_destroy(g_surf[g_app].tex);
    g_surf[g_app].tex = new_target(w, h);
    g_surf[g_app].w = w; g_surf[g_app].h = h;
}
void surf_app_size(int* w, int* h) { *w = g_surf[g_app].w; *h = g_surf[g_app].h; }
/* Redimensiona mantendo o id (o conteúdo é perdido, como no GM). */
void surf_resize(int id, int w, int h) {
    if (w <= 0 || h <= 0 || !surf_exists(id)) return;
    if (id == g_app) { g_app_req_w = w; g_app_req_h = h; surf_app_ensure(w, h); return; }
    if (g_surf[id].w == w && g_surf[id].h == h) return;
    gfx_tex_destroy(g_surf[id].tex);
    g_surf[id].tex = new_target(w, h);
    g_surf[id].w = w; g_surf[id].h = h;
}
/* Escolhe o alvo base e já o ativa. */
void draw_base_target(int app) {
    g_base_is_app = app;
    g_nstack = 0;
    gfx_set_target(base_tex());
}

int surf_create(int w, int h) {
    int i;
    if (w <= 0) w = 1;
    if (h <= 0) h = 1;
    for (i = 1; i < MAX_SURF; i++) if (!g_surf[i].tex) break;
    if (i == MAX_SURF) { pt_log_once("surfmax", "surfaces demais"); return -1; }
    g_surf[i].tex = new_target(w, h);
    if (!g_surf[i].tex) return -1;
    g_surf[i].w = w; g_surf[i].h = h;
    return i;
}
void surf_free(int id) {
    if (id <= 0 || id >= MAX_SURF || !g_surf[id].tex || id == g_app) return;
    gfx_tex_destroy(g_surf[id].tex);
    g_surf[id].tex = NULL;
}
GfxTex* surf_gfx(int id) { return id >= 0 && id < MAX_SURF ? g_surf[id].tex : NULL; }
int surf_exists(int id) { return id >= 0 && id < MAX_SURF && g_surf[id].tex != NULL; }
void surf_size(int id, int* w, int* h) {
    if (!surf_exists(id)) { *w = *h = 0; return; }
    *w = g_surf[id].w; *h = g_surf[id].h;
}

/* Salva/restaura a transformação junto com o alvo */
static double g_saved[16][11];
int surf_set_target(int id) {
    if (g_trace_draw > 0) { g_trace_draw--; pt_log("[draw] surface_set_target(%d)", id); }
    if (!surf_exists(id) || g_nstack >= 16) return 0;
    g_saved[g_nstack][0] = g_vx; g_saved[g_nstack][1] = g_vy; g_saved[g_nstack][2] = g_sx; g_saved[g_nstack][3] = g_sy;
    g_saved[g_nstack][4] = g_ox; g_saved[g_nstack][5] = g_oy; g_saved[g_nstack][6] = g_cos; g_saved[g_nstack][7] = g_sin;
    g_saved[g_nstack][8] = g_cx; g_saved[g_nstack][9] = g_cy;
    g_stack[g_nstack++] = id;
    gfx_set_target(g_surf[id].tex);
    draw_set_identity();
    return 1;
}
int surf_reset_target(void) {
    if (g_trace_draw > 0) { g_trace_draw--; pt_log("[draw] surface_reset_target"); }
    if (g_nstack == 0) return 0;
    g_nstack--;
    g_vx = g_saved[g_nstack][0]; g_vy = g_saved[g_nstack][1]; g_sx = g_saved[g_nstack][2]; g_sy = g_saved[g_nstack][3];
    g_ox = g_saved[g_nstack][4]; g_oy = g_saved[g_nstack][5]; g_cos = g_saved[g_nstack][6]; g_sin = g_saved[g_nstack][7];
    g_cx = g_saved[g_nstack][8]; g_cy = g_saved[g_nstack][9];
    gfx_set_target(g_nstack ? g_surf[g_stack[g_nstack - 1]].tex : base_tex());
    push_xf();
    return 1;
}
int surf_current(void) { return g_nstack ? g_stack[g_nstack - 1] : (g_base_is_app ? g_app : -1); }
int surf_app(void) { return g_app; }
void surf_begin_frame(void) {
    if (g_nstack) { pt_log_once("surfleak", "surface_set_target sem reset no fim do frame"); g_nstack = 0; }
}

static void draw_tex_region(GfxTex* tex, int tw, int th, double l, double t, double w, double h,
                            double x, double y, double xs, double ys, double rot, uint32_t color, double alpha) {
    double cx[4], cy[4], lx[4] = { 0, w, w, 0 }, ly[4] = { 0, 0, h, h };
    double a = rot * PI / 180, c = rot == 0 ? 1.0 : cos(a), s = rot == 0 ? 0.0 : sin(a);   /* sem rotação: sem cos/sin (mesmo valor) */
    int i;
    for (i = 0; i < 4; i++) {
        double px = lx[i] * xs, py = ly[i] * ys;
        cx[i] = x + px * c + py * s;
        cy[i] = y - px * s + py * c;
    }
    quad(tex, cx, cy, (float)(l / tw), (float)(t / th), (float)((l + w) / tw), (float)((t + h) / th), color, alpha);
}

void draw_surface_full(int id, double x, double y, double xs, double ys, double rot, uint32_t color, double alpha) {
    if (!surf_exists(id)) return;
    draw_tex_region(g_surf[id].tex, g_surf[id].w, g_surf[id].h, 0, 0, g_surf[id].w, g_surf[id].h, x, y, xs, ys, rot, color, alpha);
}
void draw_surface_part(int id, double l, double t, double w, double h, double x, double y, double xs, double ys,
                       uint32_t color, double alpha) {
    if (!surf_exists(id)) return;
    draw_tex_region(g_surf[id].tex, g_surf[id].w, g_surf[id].h, l, t, w, h, x, y, xs, ys, 0, color, alpha);
}

Value surface_app_value(void) { return v_real(g_app); }
