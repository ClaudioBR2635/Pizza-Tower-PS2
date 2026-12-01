/* SPDX-License-Identifier: GPL-3.0-or-later
 * Instâncias, objetos, eventos e variáveis built-in. */
#ifndef PT_INST_H
#define PT_INST_H

#include "common.h"
#include "value.h"

typedef struct Instance {
    GMObj base;            /* precisa ser o primeiro campo */
    int32_t id;
    int32_t obj;
    double x, y, xprev, yprev, xstart, ystart;
    double hspeed, vspeed, speed, direction, friction, gravity, gravity_dir;
    int32_t sprite_index, mask_index;
    /* cache da bbox inteira na posição própria (inst_ibox_at): chave = tudo de que ela depende */
    double bbk_x, bbk_y, bbk_xs, bbk_ys, bbk_a; int32_t bbk_spr, bb_ok, bb_valid, bb_l, bb_t, bb_r, bb_b;
    double image_index, image_speed, xscale, yscale, angle, alpha;
    uint32_t blend;
    double depth;
    int32_t layer;         /* id da layer, -1 se nenhuma */
    int32_t alarm[12];
    uint8_t visible, solid, persistent, active, destroyed, created, destroying;
    uint32_t order;        /* ordem de criação (estável para eventos) */
} Instance;

/* ---- variáveis built-in ---- */
enum {
    BV_NONE = -1,
    /* instância */
    BV_X, BV_Y, BV_XPREVIOUS, BV_YPREVIOUS, BV_XSTART, BV_YSTART,
    BV_HSPEED, BV_VSPEED, BV_SPEED, BV_DIRECTION, BV_FRICTION, BV_GRAVITY, BV_GRAVITY_DIRECTION,
    BV_SPRITE_INDEX, BV_IMAGE_INDEX, BV_IMAGE_SPEED, BV_IMAGE_XSCALE, BV_IMAGE_YSCALE,
    BV_IMAGE_ANGLE, BV_IMAGE_ALPHA, BV_IMAGE_BLEND, BV_IMAGE_NUMBER,
    BV_SPRITE_WIDTH, BV_SPRITE_HEIGHT, BV_SPRITE_XOFFSET, BV_SPRITE_YOFFSET,
    BV_BBOX_LEFT, BV_BBOX_RIGHT, BV_BBOX_TOP, BV_BBOX_BOTTOM,
    BV_MASK_INDEX, BV_VISIBLE, BV_SOLID, BV_PERSISTENT, BV_DEPTH, BV_LAYER,
    BV_OBJECT_INDEX, BV_ID, BV_ALARM,
    BV_PATH_INDEX, BV_PATH_POSITION, BV_PATH_SPEED, BV_TIMELINE_INDEX, BV_IN_SEQUENCE,
    BV_FIRST_GLOBAL,
    /* globais (independem do alvo) */
    BV_ROOM = BV_FIRST_GLOBAL, BV_ROOM_WIDTH, BV_ROOM_HEIGHT, BV_ROOM_SPEED, BV_ROOM_PERSISTENT,
    BV_ROOM_FIRST, BV_ROOM_LAST, BV_FPS, BV_FPS_REAL, BV_CURRENT_TIME, BV_DELTA_TIME,
    BV_INSTANCE_COUNT, BV_ARGUMENT_COUNT, BV_ARGUMENT, BV_ARGUMENT0, /* .. argument15 */
    BV_ARGUMENT15 = BV_ARGUMENT0 + 15,
    BV_APPLICATION_SURFACE, BV_VIEW_CAMERA, BV_VIEW_ENABLED, BV_VIEW_VISIBLE,
    BV_VIEW_XPORT, BV_VIEW_YPORT, BV_VIEW_WPORT, BV_VIEW_HPORT, BV_VIEW_CURRENT,
    BV_KEYBOARD_KEY, BV_KEYBOARD_LASTKEY, BV_KEYBOARD_LASTCHAR, BV_KEYBOARD_STRING,
    BV_MOUSE_X, BV_MOUSE_Y, BV_MOUSE_BUTTON, BV_MOUSE_LASTBUTTON,
    BV_WORKING_DIRECTORY, BV_PROGRAM_DIRECTORY, BV_TEMP_DIRECTORY, BV_GAME_SAVE_ID,
    BV_OS_TYPE, BV_OS_DEVICE, BV_OS_BROWSER, BV_DEBUG_MODE, BV_GAME_ID, BV_GAME_DISPLAY_NAME,
    BV_ASYNC_LOAD, BV_EVENT_TYPE, BV_EVENT_NUMBER, BV_EVENT_OBJECT,
    BV_CURRENT_YEAR, BV_CURRENT_MONTH, BV_CURRENT_DAY, BV_CURRENT_HOUR, BV_CURRENT_MINUTE,
    BV_CURRENT_SECOND, BV_CURRENT_WEEKDAY, BV_DISPLAY_AA, BV_BROWSER_WIDTH, BV_BROWSER_HEIGHT,
    BV_HEALTH, BV_SCORE, BV_LIVES, BV_UNDEFINED,
    BV_COUNT
};

int bv_lookup(const char* name);
const char* bv_name(int bv);
PT_INLINE int bv_is_global(int bv) { return bv >= BV_FIRST_GLOBAL; }

/* idx = -1 para acesso escalar; >= 0 para arrays (alarm[], view_*[] ...). */
Value bv_get(Instance* in, int bv, int idx);
void bv_set(Instance* in, int bv, int idx, Value v);   /* não assume a referência */

/* ---- instâncias ---- */
#define FIRST_INSTANCE_ID 100000
extern Instance** g_inst;    /* em ordem de criação; inclui as marcadas como destruídas até a limpeza */
extern int g_ninst;
extern GMObj* g_global;

void inst_system_init(void);
Instance* inst_new(int obj, double x, double y, int32_t id);  /* não roda eventos */
Instance* inst_create(int obj, double x, double y, int run_create);
void inst_destroy(Instance* in, int run_event);
void inst_cleanup_destroyed(void);
Instance* inst_find(int32_t id);
int obj_is_a(int obj, int ancestor);
/* instâncias que podem casar com o alvo (objeto + herdeiros, na ordem de g_inst; inclui destruídas e
 * inativas: quem itera filtra). Alvo inválido/-3 devolve g_inst inteiro; id devolve 0 ou 1. A lista só
 * cresce durante o frame (instâncias novas entram no fim): quem roda GML no meio deve pedir de novo. */
int inst_candidates(int target, Instance*** out);
int obj_live(int obj);                      /* instâncias ativas do objeto ou de herdeiros (O(1)); -1 se obj inválido */
void inst_set_active(Instance* in, int on); /* use sempre esta para mudar in->active (mantém obj_live) */
Instance* inst_first_of(int obj);           /* obj pode ser id de instância */
int inst_count_of(int obj);
void inst_set_sprite(Instance* in, int spr);

/* bbox em ponto flutuante [l, r) x [t, b); 0 se sem máscara */
int inst_bbox(Instance* in, double* l, double* t, double* r, double* b);
int inst_bbox_at(Instance* in, double x, double y, double* l, double* t, double* r, double* b);
/* colisão no estilo do GM: bbox inteira inclusiva + máscara precisa quando houver */
int inst_ibox_at(Instance* in, double x, double y, int* l, int* t, int* r, int* b);
int inst_collide(Instance* a, double ax, double ay, Instance* b);
int inst_point_hit(Instance* in, double x, double y);
int inst_rect_hit(Instance* in, int x1, int y1, int x2, int y2);

/* ---- eventos ---- */
/* Procura o código do evento no objeto e nos pais. owner recebe o objeto que o define. */
int event_find(int obj, int type, uint32_t sub, int* owner);
/* Roda o evento (com herança). Retorna 1 se havia código. */
int event_run(Instance* in, Instance* other, int type, uint32_t sub);
void event_run_all(int type, uint32_t sub);

#endif
