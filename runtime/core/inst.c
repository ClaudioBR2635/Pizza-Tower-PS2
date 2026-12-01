/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "inst.h"
#include "pkg.h"
#include "vm.h"
#include "game.h"
#include "names.h"
#include <math.h>
#include <time.h>

Instance** g_inst;
int g_ninst;
static int g_capinst;
GMObj* g_global;
static int32_t g_next_id = FIRST_INSTANCE_ID + 1000000;  /* ids dinâmicos (os de room vêm do pacote) */
static uint32_t g_order;

/* id -> instância (tabela aberta) */
static Instance** g_idtab;
static uint32_t g_idcap, g_idcount;

static void idtab_put(Instance* in);
static void idtab_del(int32_t id);

/* ============================================================== built-ins */
static const char* const BV_NAMES[BV_COUNT] = {
    "x", "y", "xprevious", "yprevious", "xstart", "ystart",
    "hspeed", "vspeed", "speed", "direction", "friction", "gravity", "gravity_direction",
    "sprite_index", "image_index", "image_speed", "image_xscale", "image_yscale",
    "image_angle", "image_alpha", "image_blend", "image_number",
    "sprite_width", "sprite_height", "sprite_xoffset", "sprite_yoffset",
    "bbox_left", "bbox_right", "bbox_top", "bbox_bottom",
    "mask_index", "visible", "solid", "persistent", "depth", "layer",
    "object_index", "id", "alarm",
    "path_index", "path_position", "path_speed", "timeline_index", "in_sequence",
    "room", "room_width", "room_height", "room_speed", "room_persistent",
    "room_first", "room_last", "fps", "fps_real", "current_time", "delta_time",
    "instance_count", "argument_count", "argument",
    "argument0", "argument1", "argument2", "argument3", "argument4", "argument5", "argument6", "argument7",
    "argument8", "argument9", "argument10", "argument11", "argument12", "argument13", "argument14", "argument15",
    "application_surface", "view_camera", "view_enabled", "view_visible",
    "view_xport", "view_yport", "view_wport", "view_hport", "view_current",
    "keyboard_key", "keyboard_lastkey", "keyboard_lastchar", "keyboard_string",
    "mouse_x", "mouse_y", "mouse_button", "mouse_lastbutton",
    "working_directory", "program_directory", "temp_directory", "game_save_id",
    "os_type", "os_device", "os_browser", "debug_mode", "game_id", "game_display_name",
    "async_load", "event_type", "event_number", "event_object",
    "current_year", "current_month", "current_day", "current_hour", "current_minute",
    "current_second", "current_weekday", "display_aa", "browser_width", "browser_height",
    "health", "score", "lives", "undefined",
};

int bv_lookup(const char* name) {
    int i;
    for (i = 0; i < BV_COUNT; i++) if (BV_NAMES[i] && strcmp(BV_NAMES[i], name) == 0) return i;
    return -1;
}
const char* bv_name(int bv) { return (bv >= 0 && bv < BV_COUNT) ? BV_NAMES[bv] : "?"; }

/* Funções implementadas em outros módulos */
extern int input_last_key(void);
extern double input_mouse_x(void), input_mouse_y(void);
extern const char* fs_save_dir(void);
extern const char* fs_data_prefix(void);
extern const char* fs_save_prefix(void);
extern Value surface_app_value(void);

static double g_health = 100, g_score = 0, g_lives = 3;

static int mask_sprite(Instance* in) { return in->mask_index >= 0 ? in->mask_index : in->sprite_index; }

int inst_bbox_at(Instance* in, double x, double y, double* l, double* t, double* r, double* b) {
    int s = mask_sprite(in);
    const SpriteDef* sp;
    double x1, x2, y1, y2, tmp;
    if (s < 0 || s >= g_pkg.nsprite) return 0;
    sp = &g_pkg.sprite[s];
    x1 = (sp->ml - sp->ox) * in->xscale; x2 = (sp->mr + 1 - sp->ox) * in->xscale;
    y1 = (sp->mt - sp->oy) * in->yscale; y2 = (sp->mb + 1 - sp->oy) * in->yscale;
    if (x1 > x2) { tmp = x1; x1 = x2; x2 = tmp; }
    if (y1 > y2) { tmp = y1; y1 = y2; y2 = tmp; }
    if (in->angle != 0) {
        /* bbox do retângulo girado (precisão fina fica para o M3) */
        double a = -in->angle * 3.14159265358979323846 / 180.0, c = cos(a), s2 = sin(a);
        double xs[4] = { x1, x2, x2, x1 }, ys[4] = { y1, y1, y2, y2 };
        int i;
        double mnx = 1e30, mxx = -1e30, mny = 1e30, mxy = -1e30;
        for (i = 0; i < 4; i++) {
            double rx = xs[i] * c - ys[i] * s2, ry = xs[i] * s2 + ys[i] * c;
            if (rx < mnx) mnx = rx;
            if (rx > mxx) mxx = rx;
            if (ry < mny) mny = ry;
            if (ry > mxy) mxy = ry;
        }
        x1 = mnx; x2 = mxx; y1 = mny; y2 = mxy;
    }
    *l = x + x1; *r = x + x2; *t = y + y1; *b = y + y2;
    return 1;
}
int inst_bbox(Instance* in, double* l, double* t, double* r, double* b) { return inst_bbox_at(in, in->x, in->y, l, t, r, b); }

/* ---- colisão no estilo do GM (docs/gm_semantics.md) ----
 * bbox inteira e inclusiva: left/top = round(l/t), right/bottom = round(r/b) - 1.
 * Sprites sem máscara (colisão retangular) são sólidos na bbox inteira;
 * sprites "precise" testam os bits da máscara pixel a pixel na interseção. */
int inst_ibox_at(Instance* in, double x, double y, int* l, int* t, int* r, int* b) {
    double fl, ft, fr, fb;
    /* Na posição da própria instância (o caso das candidatas em place_meeting/instance_place: os
     * blocos sólidos não se mexem) reaproveita a última conta se nada de que ela depende mudou. */
    int own = x == in->x && y == in->y, spr = mask_sprite(in);
    if (own && in->bb_valid && in->bbk_x == x && in->bbk_y == y && in->bbk_xs == in->xscale && in->bbk_ys == in->yscale &&
        in->bbk_a == in->angle && in->bbk_spr == spr) {
        *l = in->bb_l; *t = in->bb_t; *r = in->bb_r; *b = in->bb_b;
        return in->bb_ok;
    }
    /* fora da posição própria (o "self" de place_meeting(x+1, y, ...)): a mesma consulta testa
     * dezenas de candidatas com a mesma caixa; guarda a última */
    if (!own) {
        static Instance* lin;
        static double lk[6];
        static int lspr, lr[5];
        if (lin == in && lk[0] == x && lk[1] == y && lk[2] == in->xscale && lk[3] == in->yscale && lk[4] == in->angle && lspr == spr) {
            *l = lr[0]; *t = lr[1]; *r = lr[2]; *b = lr[3];
            return lr[4];
        }
        lin = NULL;
        if (!inst_bbox_at(in, x, y, &fl, &ft, &fr, &fb)) return 0;
        *l = (int)floor(fl + 0.5); *t = (int)floor(ft + 0.5);
        *r = (int)floor(fr + 0.5) - 1; *b = (int)floor(fb + 0.5) - 1;
        lin = in; lk[0] = x; lk[1] = y; lk[2] = in->xscale; lk[3] = in->yscale; lk[4] = in->angle; lspr = spr;
        lr[0] = *l; lr[1] = *t; lr[2] = *r; lr[3] = *b; lr[4] = *r >= *l && *b >= *t;
        return lr[4];
    }
    if (!inst_bbox_at(in, x, y, &fl, &ft, &fr, &fb)) {
        if (own) { in->bb_valid = 1; in->bb_ok = 0; in->bbk_x = x; in->bbk_y = y; in->bbk_xs = in->xscale; in->bbk_ys = in->yscale; in->bbk_a = in->angle; in->bbk_spr = spr; in->bb_l = in->bb_t = in->bb_r = in->bb_b = 0; }
        return 0;
    }
    *l = (int)floor(fl + 0.5); *t = (int)floor(ft + 0.5);
    *r = (int)floor(fr + 0.5) - 1; *b = (int)floor(fb + 0.5) - 1;
    if (own) {
        in->bb_valid = 1; in->bbk_x = x; in->bbk_y = y; in->bbk_xs = in->xscale; in->bbk_ys = in->yscale; in->bbk_a = in->angle; in->bbk_spr = spr;
        in->bb_l = *l; in->bb_t = *t; in->bb_r = *r; in->bb_b = *b; in->bb_ok = *r >= *l && *b >= *t;
    }
    return *r >= *l && *b >= *t;
}

/* 1 se o pixel do mundo (px,py) está sólido na máscara da instância posicionada em (x,y) */
static int mask_hit(Instance* in, double x, double y, int px, int py) {
    int s = mask_sprite(in);
    const SpriteDef* sp = &g_pkg.sprite[s];
    double lx, ly;
    int ix, iy, m, stride;
    if (!sp->mask_count) return 1;
    lx = px + 0.5 - x; ly = py + 0.5 - y;
    if (in->angle != 0) {
        double a = in->angle * 3.14159265358979323846 / 180.0, c = cos(a), sn = sin(a);
        double rx = lx * c - ly * sn, ry = lx * sn + ly * c;
        lx = rx; ly = ry;
    }
    lx = lx / (in->xscale ? in->xscale : 1) + sp->ox;
    ly = ly / (in->yscale ? in->yscale : 1) + sp->oy;
    ix = (int)floor(lx); iy = (int)floor(ly);
    if (ix < 0 || iy < 0 || ix >= sp->w || iy >= sp->h) return 0;
    m = 0;
    if (sp->mask_count > 1) { m = (int)floor(in->image_index) % (int)sp->mask_count; if (m < 0) m += (int)sp->mask_count; }
    stride = (sp->w + 7) / 8;
    return (g_pkg.masks[sp->mask_off + (size_t)m * stride * sp->h + (size_t)iy * stride + ix / 8] >> (7 - (ix & 7))) & 1;
}

/* Amostrador de máscara: o mesmo cálculo de mask_hit, com o que não muda entre pixels feito uma
 * vez (sprite, quadro, seno/cosseno). As rampas têm máscara precisa e o jogo testa o Peppino
 * contra elas várias vezes por frame (instance_place/place_meeting): com mask_hit, cada pixel da
 * área em comum custava floor, duas divisões e um módulo (~5 ms por frame no Cell na fase 1). */
typedef struct {
    const uint8_t* bits; int stride, w, h, rot;
    double x, y, xs, ys, ox, oy, c, s;
} MaskS;
static void mask_s_init(MaskS* m, Instance* in, double x, double y) {
    const SpriteDef* sp = &g_pkg.sprite[mask_sprite(in)];
    int f = 0;
    if (sp->mask_count > 1) { f = (int)floor(in->image_index) % (int)sp->mask_count; if (f < 0) f += (int)sp->mask_count; }
    m->stride = (sp->w + 7) / 8; m->w = sp->w; m->h = sp->h;
    m->bits = g_pkg.masks + sp->mask_off + (size_t)f * m->stride * sp->h;
    m->x = x; m->y = y; m->ox = sp->ox; m->oy = sp->oy;
    m->xs = in->xscale ? in->xscale : 1; m->ys = in->yscale ? in->yscale : 1;
    m->rot = in->angle != 0;
    if (m->rot) { double a = in->angle * 3.14159265358979323846 / 180.0; m->c = cos(a); m->s = sin(a); }
}
static int mask_s_hit(const MaskS* m, int px, int py) {
    double lx = px + 0.5 - m->x, ly = py + 0.5 - m->y;
    int ix, iy;
    if (m->rot) { double rx = lx * m->c - ly * m->s, ry = lx * m->s + ly * m->c; lx = rx; ly = ry; }
    lx = (m->xs == 1 ? lx : m->xs == -1 ? -lx : lx / m->xs) + m->ox;   /* divisão só quando a escala não é +-1 (resultado igual) */
    ly = (m->ys == 1 ? ly : m->ys == -1 ? -ly : ly / m->ys) + m->oy;
    if (lx < 0 || ly < 0) return 0;   /* floor < 0 */
    ix = (int)lx; iy = (int)ly;       /* >= 0: truncar = floor */
    if (ix >= m->w || iy >= m->h) return 0;
    return (m->bits[(size_t)iy * m->stride + (ix >> 3)] >> (7 - (ix & 7))) & 1;
}

/* Algum pixel sólido da máscara m no retângulo [l,r]x[t,bo]? Sem rotação e com |escala x| >= 1:
 * numa linha, os índices de coluna dos pixels do retângulo são todos os inteiros entre os das duas
 * pontas (passo <= 1), então basta olhar os bits desse trecho, byte a byte. Mesmo resultado do
 * teste pixel a pixel. É o caso do Peppino (retângulo) contra rampas (máscara precisa). */
static int mask_s_span(const MaskS* m, int l, int t, int r, int bo) {
    int py;
    for (py = t; py <= bo; py++) {
        double ly = py + 0.5 - m->y, x0 = l + 0.5 - m->x, x1 = r + 0.5 - m->x, lo, hi;
        int iy, a, b, ba, bb, k;
        const uint8_t* row;
        ly = (m->ys == 1 ? ly : m->ys == -1 ? -ly : ly / m->ys) + m->oy;
        if (ly < 0) continue;
        iy = (int)ly;
        if (iy >= m->h) continue;
        x0 = (m->xs == 1 ? x0 : m->xs == -1 ? -x0 : x0 / m->xs) + m->ox;
        x1 = (m->xs == 1 ? x1 : m->xs == -1 ? -x1 : x1 / m->xs) + m->ox;
        lo = x0 < x1 ? x0 : x1; hi = x0 < x1 ? x1 : x0;
        if (hi < 0) continue;
        a = lo < 0 ? 0 : (int)lo; b = (int)hi;
        if (a >= m->w) continue;
        if (b >= m->w) b = m->w - 1;
        row = m->bits + (size_t)iy * m->stride;
        ba = a >> 3; bb = b >> 3;
        for (k = ba; k <= bb; k++) {
            unsigned v = row[k];
            if (k == ba) v &= 0xFFu >> (a & 7);
            if (k == bb) v &= (0xFFu << (7 - (b & 7))) & 0xFFu;
            if (v) return 1;
        }
    }
    return 0;
}

int inst_collide(Instance* a, double ax, double ay, Instance* b) {
    int al, at, ar, ab, bl, bt, br, bb, l, t, r, bo, px, py, pa, pb;
    MaskS ma, mb;
    if (!inst_ibox_at(a, ax, ay, &al, &at, &ar, &ab)) return 0;
    if (!inst_ibox_at(b, b->x, b->y, &bl, &bt, &br, &bb)) return 0;
    if (al > br || bl > ar || at > bb || bt > ab) return 0;
    pa = g_pkg.sprite[mask_sprite(a)].mask_count > 0;
    pb = g_pkg.sprite[mask_sprite(b)].mask_count > 0;
    if (!pa && !pb && a->angle == 0 && b->angle == 0) return 1;
    l = al > bl ? al : bl; r = ar < br ? ar : br; t = at > bt ? at : bt; bo = ab < bb ? ab : bb;
    if (pa) mask_s_init(&ma, a, ax, ay);
    if (pb) mask_s_init(&mb, b, b->x, b->y);
    if (pa != pb) {   /* um lado retangular: ele cobre a interseção inteira */
        const MaskS* m = pa ? &ma : &mb;
        if (!m->rot && fabs(m->xs) >= 1) return mask_s_span(m, l, t, r, bo);
    }
    for (py = t; py <= bo; py++)
        for (px = l; px <= r; px++)
            if ((!pa || mask_s_hit(&ma, px, py)) && (!pb || mask_s_hit(&mb, px, py))) return 1;
    return 0;
}

int inst_point_hit(Instance* in, double x, double y) {
    int l, t, r, b, px = (int)floor(x), py = (int)floor(y);
    if (!inst_ibox_at(in, in->x, in->y, &l, &t, &r, &b)) return 0;
    if (px < l || px > r || py < t || py > b) return 0;
    if (!g_pkg.sprite[mask_sprite(in)].mask_count) return 1;
    return mask_hit(in, in->x, in->y, px, py);
}

/* retângulo inteiro inclusivo contra a instância */
int inst_rect_hit(Instance* in, int x1, int y1, int x2, int y2) {
    int l, t, r, b, px, py;
    if (!inst_ibox_at(in, in->x, in->y, &l, &t, &r, &b)) return 0;
    if (x1 > r || l > x2 || y1 > b || t > y2) return 0;
    if (!g_pkg.sprite[mask_sprite(in)].mask_count) return 1;
    for (py = (y1 > t ? y1 : t); py <= (y2 < b ? y2 : b); py++)
        for (px = (x1 > l ? x1 : l); px <= (x2 < r ? x2 : r); px++)
            if (mask_hit(in, in->x, in->y, px, py)) return 1;
    return 0;
}

static void update_speed_from_hv(Instance* in) {
    in->speed = sqrt(in->hspeed * in->hspeed + in->vspeed * in->vspeed);
    if (in->hspeed != 0 || in->vspeed != 0) {
        double d = atan2(-in->vspeed, in->hspeed) * 180.0 / 3.14159265358979323846;
        if (d < 0) d += 360;
        in->direction = d;
    }
}
static void update_hv_from_speed(Instance* in) {
    double a = in->direction * 3.14159265358979323846 / 180.0;
    in->hspeed = in->speed * cos(a);
    in->vspeed = -in->speed * sin(a);
}

static struct tm* now_tm(void) { time_t t = time(NULL); return localtime(&t); }

Value bv_get(Instance* in, int bv, int idx) {
    const SpriteDef* sp = NULL;
    if (bv < BV_FIRST_GLOBAL) {
        if (!in) { pt_log_once(bv_name(bv), "built-in de instância '%s' lida fora de instância", bv_name(bv)); return v_real(0); }
        if (in->sprite_index >= 0 && in->sprite_index < g_pkg.nsprite) sp = &g_pkg.sprite[in->sprite_index];
    }
    switch (bv) {
    case BV_X: return v_real(in->x);
    case BV_Y: return v_real(in->y);
    case BV_XPREVIOUS: return v_real(in->xprev);
    case BV_YPREVIOUS: return v_real(in->yprev);
    case BV_XSTART: return v_real(in->xstart);
    case BV_YSTART: return v_real(in->ystart);
    case BV_HSPEED: return v_real(in->hspeed);
    case BV_VSPEED: return v_real(in->vspeed);
    case BV_SPEED: return v_real(in->speed);
    case BV_DIRECTION: return v_real(in->direction);
    case BV_FRICTION: return v_real(in->friction);
    case BV_GRAVITY: return v_real(in->gravity);
    case BV_GRAVITY_DIRECTION: return v_real(in->gravity_dir);
    case BV_SPRITE_INDEX: return v_real(in->sprite_index);
    case BV_IMAGE_INDEX: return v_real(in->image_index);
    case BV_IMAGE_SPEED: return v_real(in->image_speed);
    case BV_IMAGE_XSCALE: return v_real(in->xscale);
    case BV_IMAGE_YSCALE: return v_real(in->yscale);
    case BV_IMAGE_ANGLE: return v_real(in->angle);
    case BV_IMAGE_ALPHA: return v_real(in->alpha);
    case BV_IMAGE_BLEND: return v_real(in->blend);
    case BV_IMAGE_NUMBER: return v_real(sp ? sp->frame_count : 0);
    case BV_SPRITE_WIDTH: return v_real(sp ? sp->w * in->xscale : 0);
    case BV_SPRITE_HEIGHT: return v_real(sp ? sp->h * in->yscale : 0);
    case BV_SPRITE_XOFFSET: return v_real(sp ? sp->ox : 0);
    case BV_SPRITE_YOFFSET: return v_real(sp ? sp->oy : 0);
    case BV_BBOX_LEFT: case BV_BBOX_RIGHT: case BV_BBOX_TOP: case BV_BBOX_BOTTOM: {
        double l, t, r, b;
        if (!inst_bbox(in, &l, &t, &r, &b)) { l = r = in->x; t = b = in->y; r += 1; b += 1; }
        /* Suposição (docs/gm_semantics.md): esquerda/topo arredondam; direita/baixo = r-1 */
        if (bv == BV_BBOX_LEFT) return v_real(floor(l + 0.5));
        if (bv == BV_BBOX_TOP) return v_real(floor(t + 0.5));
        if (bv == BV_BBOX_RIGHT) return v_real(floor(r + 0.5) - 1);
        return v_real(floor(b + 0.5) - 1);
    }
    case BV_MASK_INDEX: return v_real(in->mask_index);
    case BV_VISIBLE: return v_bool(in->visible);
    case BV_SOLID: return v_bool(in->solid);
    case BV_PERSISTENT: return v_bool(in->persistent);
    case BV_DEPTH: return v_real(in->depth);
    case BV_LAYER: return v_real(in->layer);
    case BV_OBJECT_INDEX: return v_real(in->obj);
    case BV_ID: return v_real(in->id);
    case BV_ALARM: return v_real((idx >= 0 && idx < 12) ? in->alarm[idx] : -1);
    case BV_PATH_INDEX: case BV_TIMELINE_INDEX: return v_real(-1);
    case BV_PATH_POSITION: case BV_PATH_SPEED: return v_real(0);
    case BV_IN_SEQUENCE: return v_bool(0);

    case BV_ROOM: return v_real(g_game.room);
    case BV_ROOM_WIDTH: return v_real(g_game.room_w);
    case BV_ROOM_HEIGHT: return v_real(g_game.room_h);
    case BV_ROOM_SPEED: return v_real(g_game.room_speed);
    case BV_ROOM_PERSISTENT: return v_bool(g_game.room_persistent);
    case BV_ROOM_FIRST: return v_real(g_pkg.nroom_order ? g_pkg.room_order[0] : 0);
    case BV_ROOM_LAST: return v_real(g_pkg.nroom_order ? g_pkg.room_order[g_pkg.nroom_order - 1] : 0);
    case BV_FPS: return v_real(g_game.fps_real > g_game.room_speed ? g_game.room_speed : g_game.fps_real);
    case BV_FPS_REAL: return v_real(g_game.fps_real);
    case BV_CURRENT_TIME: return v_real((double)(pt_time_ms() - g_game.start_ms));
    case BV_DELTA_TIME: return v_real(1000000.0 / (g_game.room_speed > 0 ? g_game.room_speed : 60));
    case BV_INSTANCE_COUNT: { int i, n = 0; for (i = 0; i < g_ninst; i++) if (!g_inst[i]->destroyed && g_inst[i]->active) n++; return v_real(n); }
    case BV_APPLICATION_SURFACE: return surface_app_value();
    case BV_VIEW_CAMERA: return v_real((idx >= 0 && idx < MAX_VIEWS) ? g_game.views[idx].camera : -1);
    case BV_VIEW_ENABLED: return v_bool(g_game.views_enabled);
    case BV_VIEW_VISIBLE: return v_bool((idx >= 0 && idx < MAX_VIEWS) ? g_game.views[idx].visible : 0);
    case BV_VIEW_XPORT: return v_real((idx >= 0 && idx < MAX_VIEWS) ? g_game.views[idx].px : 0);
    case BV_VIEW_YPORT: return v_real((idx >= 0 && idx < MAX_VIEWS) ? g_game.views[idx].py : 0);
    case BV_VIEW_WPORT: return v_real((idx >= 0 && idx < MAX_VIEWS) ? g_game.views[idx].pw : 0);
    case BV_VIEW_HPORT: return v_real((idx >= 0 && idx < MAX_VIEWS) ? g_game.views[idx].ph : 0);
    case BV_VIEW_CURRENT: return v_real(0);
    case BV_KEYBOARD_KEY: case BV_KEYBOARD_LASTKEY: return v_real(input_last_key());
    case BV_KEYBOARD_LASTCHAR: case BV_KEYBOARD_STRING: return v_str("");
    case BV_MOUSE_X: return v_real(input_mouse_x());
    case BV_MOUSE_Y: return v_real(input_mouse_y());
    case BV_MOUSE_BUTTON: case BV_MOUSE_LASTBUTTON: return v_real(0);
    case BV_WORKING_DIRECTORY: case BV_PROGRAM_DIRECTORY: return v_str(fs_data_prefix());
    case BV_TEMP_DIRECTORY: case BV_GAME_SAVE_ID: return v_str(fs_save_prefix());
    case BV_OS_TYPE: return v_real(0);      /* os_windows: o jogo segue o caminho de PC */
    case BV_OS_DEVICE: return v_real(0);
    case BV_OS_BROWSER: return v_real(-1);
    case BV_DEBUG_MODE: return v_bool(0);
    case BV_GAME_ID: return v_real(0);
    case BV_GAME_DISPLAY_NAME: return v_str(g_pkg.game_name);
    case BV_ASYNC_LOAD: { extern double async_load_value(void); return v_real(async_load_value()); }
    case BV_EVENT_TYPE: return v_real(g_frame ? g_frame->ev_type : -1);
    case BV_EVENT_NUMBER: return v_real(g_frame ? g_frame->ev_sub : 0);
    case BV_EVENT_OBJECT: return v_real(g_frame ? g_frame->ev_obj : -1);
    case BV_CURRENT_YEAR: return v_real(now_tm()->tm_year + 1900);
    case BV_CURRENT_MONTH: return v_real(now_tm()->tm_mon + 1);
    case BV_CURRENT_DAY: return v_real(now_tm()->tm_mday);
    case BV_CURRENT_HOUR: return v_real(now_tm()->tm_hour);
    case BV_CURRENT_MINUTE: return v_real(now_tm()->tm_min);
    case BV_CURRENT_SECOND: return v_real(now_tm()->tm_sec);
    case BV_CURRENT_WEEKDAY: return v_real(now_tm()->tm_wday);
    case BV_DISPLAY_AA: return v_real(0);
    case BV_BROWSER_WIDTH: return v_real(g_pkg.window_w);
    case BV_BROWSER_HEIGHT: return v_real(g_pkg.window_h);
    case BV_HEALTH: return v_real(g_health);
    case BV_SCORE: return v_real(g_score);
    case BV_LIVES: return v_real(g_lives);
    case BV_UNDEFINED: return v_undef();
    }
    pt_log_once(bv_name(bv), "built-in var '%s' sem leitura", bv_name(bv));
    return v_real(0);
}

void bv_set(Instance* in, int bv, int idx, Value v) {
    double d = v_to_real(v);
    if (bv < BV_FIRST_GLOBAL && !in) { pt_log_once(bv_name(bv), "built-in de instância '%s' escrita fora de instância", bv_name(bv)); return; }
    switch (bv) {
    case BV_X: in->x = d; return;
    case BV_Y: in->y = d; return;
    case BV_XPREVIOUS: in->xprev = d; return;
    case BV_YPREVIOUS: in->yprev = d; return;
    case BV_XSTART: in->xstart = d; return;
    case BV_YSTART: in->ystart = d; return;
    case BV_HSPEED: in->hspeed = d; update_speed_from_hv(in); return;
    case BV_VSPEED: in->vspeed = d; update_speed_from_hv(in); return;
    case BV_SPEED: in->speed = d; update_hv_from_speed(in); return;
    case BV_DIRECTION: in->direction = fmod(fmod(d, 360) + 360, 360); update_hv_from_speed(in); return;
    case BV_FRICTION: in->friction = d; return;
    case BV_GRAVITY: in->gravity = d; return;
    case BV_GRAVITY_DIRECTION: in->gravity_dir = d; return;
    case BV_SPRITE_INDEX: inst_set_sprite(in, (int)d); return;
    case BV_IMAGE_INDEX: in->image_index = d; return;
    case BV_IMAGE_SPEED: in->image_speed = d; return;
    case BV_IMAGE_XSCALE: in->xscale = d; return;
    case BV_IMAGE_YSCALE: in->yscale = d; return;
    case BV_IMAGE_ANGLE: in->angle = d; return;
    case BV_IMAGE_ALPHA: in->alpha = d; return;
    case BV_IMAGE_BLEND: in->blend = (uint32_t)(int64_t)d; return;
    case BV_MASK_INDEX: in->mask_index = (int)d; return;
    case BV_VISIBLE: {
        /* PT_TRACE_VIS=objeto: loga quem muda o visible (depuração) */
        static const char* tv = (const char*)1;
        uint8_t nv = (uint8_t)v_to_bool(v);
        if (tv == (const char*)1) tv = getenv("PT_TRACE_VIS");
        if (tv && nv != in->visible && !strcmp(tv, g_pkg.obj[in->obj].name))
            pt_log("[vis f%llu] %s.visible = %d em %s", (unsigned long long)g_game.frame, tv, nv,
                   g_frame ? g_pkg.code[g_frame->code].name : "?");
        in->visible = nv;
        return;
    }
    case BV_SOLID: in->solid = (uint8_t)v_to_bool(v); return;
    case BV_PERSISTENT: in->persistent = (uint8_t)v_to_bool(v); return;
    case BV_DEPTH: {
        Layer* l;
        in->depth = d;
        l = layer_for_depth((int32_t)d);
        in->layer = l ? l->id : -1;
        return;
    }
    case BV_LAYER: {
        Layer* l = layer_by_id((int32_t)d);
        in->layer = (int32_t)d;
        if (l) in->depth = l->depth;
        return;
    }
    case BV_ALARM: if (idx >= 0 && idx < 12) in->alarm[idx] = (int32_t)d; return;
    case BV_ROOM: game_goto_room((int)d); return;
    case BV_ROOM_SPEED: g_game.room_speed = d; return;
    case BV_ROOM_PERSISTENT: g_game.room_persistent = v_to_bool(v); return;
    case BV_ROOM_WIDTH: g_game.room_w = (int)d; return;
    case BV_ROOM_HEIGHT: g_game.room_h = (int)d; return;
    case BV_VIEW_ENABLED: g_game.views_enabled = v_to_bool(v); return;
    case BV_VIEW_VISIBLE: if (idx >= 0 && idx < MAX_VIEWS) g_game.views[idx].visible = v_to_bool(v); return;
    case BV_VIEW_CAMERA: if (idx >= 0 && idx < MAX_VIEWS) g_game.views[idx].camera = (int)d; return;
    case BV_VIEW_XPORT: if (idx >= 0 && idx < MAX_VIEWS) g_game.views[idx].px = (int)d; return;
    case BV_VIEW_YPORT: if (idx >= 0 && idx < MAX_VIEWS) g_game.views[idx].py = (int)d; return;
    case BV_VIEW_WPORT: if (idx >= 0 && idx < MAX_VIEWS) g_game.views[idx].pw = (int)d; return;
    case BV_VIEW_HPORT: if (idx >= 0 && idx < MAX_VIEWS) g_game.views[idx].ph = (int)d; return;
    case BV_HEALTH: g_health = d; return;
    case BV_SCORE: g_score = d; return;
    case BV_LIVES: g_lives = d; return;
    case BV_PATH_INDEX: case BV_PATH_POSITION: case BV_PATH_SPEED: case BV_TIMELINE_INDEX:
    case BV_KEYBOARD_KEY: case BV_KEYBOARD_LASTKEY: case BV_KEYBOARD_STRING: case BV_KEYBOARD_LASTCHAR:
        return;
    }
    pt_log_once(bv_name(bv), "built-in var '%s' sem escrita", bv_name(bv));
}

/* ============================================================== instâncias */
void inst_system_init(void) {
    g_global = obj_new_struct();
    g_global->kind = OBJ_GLOBAL;
    g_global->rc = 1 << 30;
}

static void idtab_grow(void) {
    uint32_t oc = g_idcap, i;
    Instance** old = g_idtab;
    g_idcap = oc ? oc * 2 : 4096;
    g_idtab = (Instance**)pt_calloc(g_idcap, sizeof(Instance*));
    g_idcount = 0;
    for (i = 0; i < oc; i++) if (old[i] && old[i] != (Instance*)1) idtab_put(old[i]);
    free(old);
}
static void idtab_put(Instance* in) {
    uint32_t j;
    if ((g_idcount + 1) * 2 >= g_idcap) idtab_grow();
    j = ((uint32_t)in->id * 2654435761u) & (g_idcap - 1);
    while (g_idtab[j] && g_idtab[j] != (Instance*)1) j = (j + 1) & (g_idcap - 1);
    g_idtab[j] = in; g_idcount++;
}
static void idtab_del(int32_t id) {
    uint32_t j;
    if (!g_idcap) return;
    j = ((uint32_t)id * 2654435761u) & (g_idcap - 1);
    while (g_idtab[j]) {
        if (g_idtab[j] != (Instance*)1 && g_idtab[j]->id == id) { g_idtab[j] = (Instance*)1; return; }
        j = (j + 1) & (g_idcap - 1);
    }
}
Instance* inst_find(int32_t id) {
    uint32_t j;
    if (!g_idcap) return NULL;
    j = ((uint32_t)id * 2654435761u) & (g_idcap - 1);
    while (g_idtab[j]) {
        Instance* in = g_idtab[j];
        if (in != (Instance*)1 && in->id == id) return in->destroyed ? NULL : in;
        j = (j + 1) & (g_idcap - 1);
    }
    return NULL;
}

/* contagem de instâncias vivas (não destruídas e ativas) por objeto, somando os herdeiros:
 * with/instance_exists/instance_number de objetos ausentes não precisam varrer a room */
static int* g_live;
static void live_add(int obj, int d) {
    int guard = 0;
    if (!g_live) g_live = (int*)pt_calloc((size_t)g_pkg.nobj, sizeof(int));
    while (obj >= 0 && obj < g_pkg.nobj && guard++ < 64) { g_live[obj] += d; obj = g_pkg.obj[obj].parent; }
}
typedef struct { Instance** v; int n, cap; uint32_t gen; } ObjList;
static ObjList* g_ol;
static uint32_t g_olgen = 1;
static void ol_push(ObjList* l, Instance* in) {
    if (l->n == l->cap) { l->cap = l->cap ? l->cap * 2 : 16; l->v = (Instance**)pt_realloc(l->v, sizeof(Instance*) * (size_t)l->cap); }
    l->v[l->n++] = in;
}
int inst_candidates(int target, Instance*** out) {
    static Instance* one;
    ObjList* l;
    int i;
    if (target >= FIRST_INSTANCE_ID) { one = inst_find(target); *out = &one; return one ? 1 : 0; }
    if (target < 0 || target >= g_pkg.nobj) { *out = g_inst; return g_ninst; }
    if (!g_ol) g_ol = (ObjList*)pt_calloc((size_t)g_pkg.nobj, sizeof(ObjList));
    l = &g_ol[target];
    if (l->gen != g_olgen) {
        l->n = 0;
        for (i = 0; i < g_ninst; i++) if (obj_is_a(g_inst[i]->obj, target)) ol_push(l, g_inst[i]);
        l->gen = g_olgen;
    }
    *out = l->v;
    return l->n;
}

int obj_live(int obj) {
    if (obj < 0 || obj >= g_pkg.nobj) return -1;
    return g_live ? g_live[obj] : 0;
}
void inst_set_active(Instance* in, int on) {
    on = on ? 1 : 0;
    if (in->destroyed || in->active == on) return;
    in->active = (uint8_t)on;
    live_add(in->obj, on ? 1 : -1);
}

int obj_is_a(int obj, int ancestor) {
    int guard = 0;
    while (obj >= 0 && obj < g_pkg.nobj && guard++ < 64) {
        if (obj == ancestor) return 1;
        obj = g_pkg.obj[obj].parent;
    }
    return 0;
}

Instance* inst_first_of(int obj) {
    int i;
    if (obj >= FIRST_INSTANCE_ID) return inst_find(obj);
    Instance** L;
    int n;
    if (obj_live(obj) == 0) return NULL;
    n = inst_candidates(obj, &L);
    for (i = 0; i < n; i++) {
        Instance* in = L[i];
        if (!in->destroyed && in->active && obj_is_a(in->obj, obj)) return in;
    }
    return NULL;
}

int inst_count_of(int obj) {
    int i, n = 0;
    if (obj >= FIRST_INSTANCE_ID) return inst_find(obj) ? 1 : 0;
    if (obj_live(obj) >= 0) return obj_live(obj);
    for (i = 0; i < g_ninst; i++) {
        Instance* in = g_inst[i];
        if (!in->destroyed && in->active && (obj == -3 || obj_is_a(in->obj, obj))) n++;
    }
    return n;
}

void inst_set_sprite(Instance* in, int spr) {
    in->sprite_index = spr;
    /* o GM não zera image_index ao trocar de sprite */
}

Instance* inst_new(int obj, double x, double y, int32_t id) {
    Instance* in = (Instance*)pt_calloc(1, sizeof(Instance));
    const ObjDef* od = &g_pkg.obj[obj];
    int i;
    in->base.kind = OBJ_INSTANCE; in->base.rc = 1 << 30; in->base.ctor = -1;
    vm_map_init(&in->base.vars);
    in->id = id > 0 ? id : g_next_id++;
    in->obj = obj;
    in->x = in->xprev = in->xstart = x;
    in->y = in->yprev = in->ystart = y;
    in->sprite_index = od->sprite;
    in->mask_index = od->mask;
    in->image_speed = 1; in->xscale = 1; in->yscale = 1; in->alpha = 1;
    in->blend = 0xFFFFFF;
    in->gravity_dir = 270;
    in->visible = (uint8_t)od->visible; in->solid = (uint8_t)od->solid; in->persistent = (uint8_t)od->persistent;
    in->depth = od->depth;
    in->layer = -1;
    in->active = 1;
    live_add(obj, 1);
    for (i = 0; i < 12; i++) in->alarm[i] = -1;
    in->order = g_order++;
    if (g_ninst == g_capinst) {
        g_capinst = g_capinst ? g_capinst * 2 : 1024;
        g_inst = (Instance**)pt_realloc(g_inst, sizeof(Instance*) * (size_t)g_capinst);
    }
    g_inst[g_ninst++] = in;
    idtab_put(in);
    if (g_ol) {   /* entra no fim das listas por objeto já montadas */
        int a = obj, guard = 0;
        while (a >= 0 && a < g_pkg.nobj && guard++ < 64) {
            if (g_ol[a].gen == g_olgen) ol_push(&g_ol[a], in);
            a = g_pkg.obj[a].parent;
        }
    }
    return in;
}

Instance* inst_create(int obj, double x, double y, int run_create) {
    Instance* in;
    if (obj < 0 || obj >= g_pkg.nobj) { pt_log_once("badobj", "instance_create com objeto inválido %d", obj); return NULL; }
    in = inst_new(obj, x, y, 0);
    {
        Layer* l = layer_for_depth((int32_t)in->depth);
        in->layer = l ? l->id : -1;
    }
    if (run_create) {
        event_run(in, NULL, EV_PRECREATE, 0);
        event_run(in, NULL, EV_CREATE, 0);
        in->created = 1;
    }
    return in;
}

void inst_destroy(Instance* in, int run_event) {
    /* instance_destroy() dentro do próprio Destroy/Clean Up (o obj_hungrypillar faz isso) é
     * ignorado, como no GM; sem isso o evento se chamava até estourar a pilha */
    if (!in || in->destroyed || in->destroying) return;
    in->destroying = 1;
    if (run_event) event_run(in, NULL, EV_DESTROY, 0);
    event_run(in, NULL, EV_CLEANUP, 0);
    if (in->active) live_add(in->obj, -1);
    in->destroyed = 1;
}

void inst_cleanup_destroyed(void) {
    int i, j = 0, any = 0;
    for (i = 0; i < g_ninst && !any; i++) any = g_inst[i]->destroyed;
    if (!any) return;
    /* Listas por objeto: em vez de invalidar todas (cada uma seria refeita varrendo a room na
     * próxima consulta, várias vezes por frame em que algo é destruído), tira as destruídas das
     * listas válidas, mantendo a ordem. */
    if (g_ol) {
        int o;
        for (o = 0; o < g_pkg.nobj; o++) {
            ObjList* l = &g_ol[o];
            int a, k = 0;
            if (l->gen != g_olgen) continue;
            for (a = 0; a < l->n; a++) if (!l->v[a]->destroyed) l->v[k++] = l->v[a];
            l->n = k;
        }
    }
    for (i = 0; i < g_ninst; i++) {
        Instance* in = g_inst[i];
        if (in->destroyed) {
            idtab_del(in->id);
            vm_map_free(&in->base.vars);
            free(in);
        } else g_inst[j++] = in;
    }
    g_ninst = j;
}

/* ================================================================== eventos */
/* cache do event_find: os eventos dos objetos não mudam durante o jogo */
#define EVC_SIZE 8192
static struct { int obj, type, code, owner; uint32_t sub; } g_evc[EVC_SIZE];
static int event_find_slow(int obj, int type, uint32_t sub, int* owner);
int event_find(int obj, int type, uint32_t sub, int* owner) {
    uint32_t h = ((uint32_t)obj * 2654435761u ^ (uint32_t)type * 40503u ^ sub * 2246822519u) >> 19;
    int o = -1;
    if (g_evc[h].obj == obj + 1 && g_evc[h].type == type && g_evc[h].sub == sub) {
        if (owner) *owner = g_evc[h].owner;
        return g_evc[h].code;
    }
    g_evc[h].code = event_find_slow(obj, type, sub, &o);
    g_evc[h].obj = obj + 1; g_evc[h].type = type; g_evc[h].sub = sub; g_evc[h].owner = o;
    if (owner) *owner = o;
    return g_evc[h].code;
}
static int event_find_slow(int obj, int type, uint32_t sub, int* owner) {
    int guard = 0;
    while (obj >= 0 && obj < g_pkg.nobj && guard++ < 64) {
        const ObjDef* od = &g_pkg.obj[obj];
        uint32_t k;
        for (k = 0; k < od->ev_count[type]; k++) {
            const EventDef* e = &g_pkg.event[od->ev_start[type] + k];
            if (e->sub == sub && e->code >= 0) { if (owner) *owner = obj; return e->code; }
        }
        obj = od->parent;
    }
    return -1;
}

int event_run(Instance* in, Instance* other, int type, uint32_t sub) {
    int owner = -1, code;
    Value r;
    if (!in || in->destroyed) return 0;
    code = event_find(in->obj, type, sub, &owner);
    if (code < 0) return 0;
    r = vm_run_event(code, in, other, owner, type, sub);
    v_decref(r);
    return 1;
}

void event_run_all(int type, uint32_t sub) {
    int i, n = g_ninst;
    for (i = 0; i < n && i < g_ninst; i++) {
        Instance* in = g_inst[i];
        if (!in->destroyed && in->active) event_run(in, NULL, type, sub);
    }
}
