/* SPDX-License-Identifier: GPL-3.0-or-later
 * Pacote convertido (out/pkg/game.ptp). Formato em docs/package_format.md. */
#ifndef PT_PKG_H
#define PT_PKG_H

#include "common.h"
#include "value.h"

#define N_EVENT_TYPES 15
enum {
    EV_CREATE = 0, EV_DESTROY = 1, EV_ALARM = 2, EV_STEP = 3, EV_COLLISION = 4, EV_KEYBOARD = 5,
    EV_MOUSE = 6, EV_OTHER = 7, EV_DRAW = 8, EV_KEYPRESS = 9, EV_KEYRELEASE = 10, EV_TRIGGER = 11,
    EV_CLEANUP = 12, EV_GESTURE = 13, EV_PRECREATE = 14
};
enum { STEP_NORMAL = 0, STEP_BEGIN = 1, STEP_END = 2 };
enum {
    DRAW_NORMAL = 0, DRAW_GUI = 64, DRAW_RESIZE = 65, DRAW_BEGIN = 72, DRAW_END = 73,
    DRAW_GUI_BEGIN = 74, DRAW_GUI_END = 75, DRAW_PRE = 76, DRAW_POST = 77
};
enum {
    OTHER_OUTSIDE = 0, OTHER_BOUNDARY = 1, OTHER_GAME_START = 2, OTHER_GAME_END = 3,
    OTHER_ROOM_START = 4, OTHER_ROOM_END = 5, OTHER_ANIM_END = 7, OTHER_PATH_END = 8,
    OTHER_USER0 = 10, OTHER_OUTSIDE_VIEW0 = 40, OTHER_ASYNC_SAVELOAD = 72
};

typedef struct {
    const char* name;
    int32_t inst_type, var_id;
    int32_t builtin;  /* id de variável built-in (BV_*) ou -1 */
    int32_t slot;     /* chave usada em structs/global/instâncias */
} VarDef;

typedef struct { const char* name; int32_t code; int32_t builtin; } FunDef;
typedef struct { const char* name; uint32_t blob, offset; uint16_t locals, args; } CodeDef;
typedef struct { const uint8_t* bc; uint32_t len; } BlobDef;
typedef struct { uint32_t sub; int32_t code; } EventDef;

typedef struct {
    const char* name;
    int32_t sprite, visible, managed, solid, depth, persistent, parent, mask;
    uint32_t ev_start[N_EVENT_TYPES], ev_count[N_EVENT_TYPES];
} ObjDef;

typedef struct {
    const char* name;
    int32_t w, h, ml, mr, mb, mt, bboxmode, sepmasks, ox, oy;
    float speed;
    uint32_t speed_type, frame_start, frame_count, mask_off, mask_count;
} SpriteDef;

typedef struct { uint16_t sx, sy, sw, sh, tx, ty, tw, th, bw, bh, page; } TpagDef;

typedef struct {
    const char* name;
    uint32_t tpag, tw, th, bx, by, cols, items, count, frame_len, ids_start;
} BgDef;

typedef struct { uint32_t w, h, group, size; } TexDef;

typedef struct { uint32_t ch, x, y, w, h; int32_t shift, offset; } GlyphDef;
typedef struct { const char* name; uint32_t tpag, gstart, gcount, lineh, ascender; } FontDef;

typedef struct {
    const char* name;
    int32_t w, h, speed, persistent;
    uint32_t bgcolor, drawbg;
    int32_t cc;
    uint32_t flags, view_start, nview, inst_start, ninst, layer_start, nlayer;
} RoomDef;

typedef struct {
    int32_t enabled, x, y, w, h, px, py, pw, ph, bx, by, sx, sy, obj;
} RoomViewDef;

typedef struct {
    int32_t x, y, obj; uint32_t id; int32_t cc;
    float sx, sy, ispd; int32_t iidx; uint32_t color; float rot; int32_t precc;
} RoomInstDef;

enum { LAYER_BG = 1, LAYER_INST = 2, LAYER_ASSET = 3, LAYER_TILE = 4 };
typedef struct {
    const char* name;
    uint32_t id, type; int32_t depth;
    float xoff, yoff, hsp, vsp;
    uint32_t visible;
    uint32_t w[15];  /* dados do tipo (ver docs/package_format.md) */
} RoomLayerDef;

typedef struct {
    const char* name; int32_t sprite, x, y; float sx, sy; uint32_t color;
    float aspd; uint32_t aspd_type; float frame, rot;
} RoomSpriteDef;

typedef struct Package {
    uint8_t* data;
    size_t size;

    const char* game_name;
    int window_w, window_h;
    float fps;
    int nroom_order; int32_t* room_order;

    int nstr; const char** str; GMString** gstr;  /* gstr: strings imortais para push.s */
    int nvar; VarDef* var; int inst_var_count;
    int nfun; FunDef* fun;
    int ncode; CodeDef* code;
    int nblob; BlobDef* blob;
    int nscript; struct { const char* name; int32_t code; }* script;
    int nglob; int32_t* glob;
    int nobj; ObjDef* obj;
    int nevent; EventDef* event;
    int nsprite; SpriteDef* sprite; uint32_t* frames; const uint8_t* masks;
    int ntpag; TpagDef* tpag;
    int nbg; BgDef* bg; const uint8_t* tile_ids;
    int ntex; TexDef* tex;
    int nfont; FontDef* font; GlyphDef* glyph;
    int ngroup; struct { const char* name; int npages; int32_t* pages; }* group;
    int nroom; RoomDef* room;
    RoomViewDef* rview; RoomInstDef* rinst; RoomLayerDef* rlayer;
    uint32_t* rlid; RoomSpriteDef* rasp; const uint8_t* rtil;
} Package;

extern Package g_pkg;

int pkg_load(const char* path);
const char* pkg_str(uint32_t idx);

/* Nome -> índice (busca linear com cache simples, uso em built-ins por nome). */
int pkg_find_object(const char* name);
int pkg_find_sprite(const char* name);
int pkg_find_room(const char* name);
int pkg_find_code(const char* name);

#endif
