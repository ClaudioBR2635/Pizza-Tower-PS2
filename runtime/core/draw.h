/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef PT_DRAW_H
#define PT_DRAW_H

#include "common.h"
#include "value.h"

typedef struct DrawState {
    uint32_t color;   /* 0xBBGGRR como no GM */
    double alpha;
    int font;
    int halign, valign;
    int blend;
} DrawState;
extern DrawState g_draw;

void draw_init(int game_w, int game_h);
/* Define a transformação mundo -> pixels do alvo atual (view). */
void draw_set_view(double vx, double vy, double vw, double vh, double angle, int px, int py, int pw, int ph);
void draw_set_identity(void);   /* coordenadas = pixels do alvo (GUI / surfaces) */

void draw_sprite_full(int spr, double frame, double x, double y, double xs, double ys,
                      double rot, uint32_t color, double alpha);
void draw_sprite_part_full(int spr, double frame, double left, double top, double w, double h,
                           double x, double y, double xs, double ys, uint32_t color, double alpha);
void draw_sprite_stretched(int spr, double frame, double x, double y, double w, double h, uint32_t color, double alpha);
void draw_sprite_tiled_full(int spr, double frame, double x, double y, double xs, double ys, uint32_t color, double alpha,
                            int htile, int vtile);
void draw_tile(int tileset, uint32_t tiledata, double x, double y, double alpha);
void draw_rect(double x1, double y1, double x2, double y2, uint32_t c1, uint32_t c2, uint32_t c3, uint32_t c4,
               double alpha, int outline);
void draw_line_w(double x1, double y1, double x2, double y2, double w, uint32_t c1, uint32_t c2, double alpha);
void draw_tri(double x1, double y1, double x2, double y2, double x3, double y3,
              uint32_t c1, uint32_t c2, uint32_t c3, double alpha, int outline);
void draw_circle_full(double x, double y, double r, uint32_t c1, uint32_t c2, double alpha, int outline);
void draw_clear_color(uint32_t color, double alpha);

/* texto */
int font_add_sprite(int spr, const char* map, int prop, int sep);
void draw_text_full(double x, double y, const char* s, double sep, double w, double xs, double ys, double angle,
                    uint32_t c1, uint32_t c2, uint32_t c3, uint32_t c4, double alpha);
double text_width(const char* s);
double text_height(const char* s);

/* surfaces */
int surf_create(int w, int h);
void surf_free(int id);
int surf_exists(int id);
int surf_set_target(int id);
int surf_reset_target(void);
int surf_current(void);
void surf_size(int id, int* w, int* h);
void draw_surface_full(int id, double x, double y, double xs, double ys, double rot, uint32_t color, double alpha);
void draw_surface_part(int id, double l, double t, double w, double h, double x, double y, double xs, double ys,
                       uint32_t color, double alpha);
int surf_app(void);          /* id da application_surface */
void surf_app_ensure(int w, int h);
void surf_resize(int id, int w, int h);   /* mantém o id */
struct GfxTex* surf_gfx(int id);
int font_sprite_of(int font);   /* -1 se não for fonte de sprite */
void surf_app_size(int* w, int* h);
void draw_base_target(int app);   /* 1 = application_surface, 0 = back buffer */
extern int g_app_auto_draw;
void surf_begin_frame(void);

#endif
