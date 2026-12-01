/* SPDX-License-Identifier: GPL-3.0-or-later
 * Estado do jogo: room atual, views/câmeras, layers e o loop de eventos. */
#ifndef PT_GAME_H
#define PT_GAME_H

#include "common.h"
#include "value.h"
#include "inst.h"

#define MAX_VIEWS 8
#define MAX_CAMERAS 64

typedef struct Camera {
    int used;
    double x, y, w, h, angle;
    int32_t target;          /* instância/objeto seguido, -1 nenhum */
    double bx, by, sx, sy;   /* borda e velocidade do follow */
} Camera;

typedef struct View {
    int enabled, visible;
    int px, py, pw, ph;
    int camera;
} View;

typedef struct SpriteElem {
    int32_t id;
    const char* name;
    int32_t sprite;
    double x, y, sx, sy, angle, alpha, frame, speed;
    uint32_t color;
    int speed_type;
    int visible;
} SpriteElem;

typedef struct Layer {
    int32_t id;
    char name[64];
    int type;                /* LAYER_* */
    int32_t depth;
    int visible;
    double x, y, hsp, vsp;
    /* background */
    int bg_elem_id, bg_visible, bg_fg, bg_htiled, bg_vtiled, bg_stretch;
    int32_t bg_sprite;
    uint32_t bg_color;
    double bg_alpha, bg_index, bg_speed, bg_xscale, bg_yscale;
    int bg_speed_type;
    /* tiles */
    int tile_elem_id;
    int32_t tileset;
    uint32_t tiles_w, tiles_h;
    uint32_t* tiles;         /* cópia mutável */
    /* assets */
    SpriteElem* sprites; int nsprites, capsprites;
    /* scripts de layer */
    Value script_begin, script_end;
    int managed;             /* criada para instâncias com depth arbitrário */
} Layer;

typedef struct Game {
    int room, next_room;
    int room_w, room_h, room_persistent;
    double room_speed;
    uint32_t bg_color; int draw_bg;
    View views[MAX_VIEWS];
    int views_enabled;
    Camera cams[MAX_CAMERAS];
    Layer* layers; int nlayers, caplayers;
    int32_t next_layer_id, next_elem_id;
    uint64_t frame;
    double fps_real;
    int64_t start_ms;
    int quit, restart;
    int drawing_gui;
    int app_surface_w, app_surface_h;
    int in_draw;              /* evento de draw em andamento */
    int ev_type; uint32_t ev_sub; int ev_obj;
} Game;

extern Game g_game;

void game_init(void);
/* tempo acumulado (us): lógica (VM/eventos), montagem do desenho, gfx_present (espera RSX/vsync) */
extern int64_t g_time_logic, g_time_draw, g_time_present;
void game_step(void);            /* um frame lógico + desenho */
void game_goto_room(int room);   /* transição pendente */
void game_set_gui_size(int w, int h);
int game_gui_w(void);
int game_gui_h(void);

Layer* layer_by_id(int32_t id);
Layer* layer_by_name(const char* name);
Layer* layer_create(int32_t depth, const char* name);
Layer* layer_for_depth(int32_t depth);  /* layer gerenciada para instâncias */
void layer_destroy(int32_t id);
Layer* layer_find_element(int32_t elem_id, int* index);

int64_t pt_time_ms(void);

#endif
