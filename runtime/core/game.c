/* SPDX-License-Identifier: GPL-3.0-or-later
 * Loop de eventos, rooms, views/câmeras e layers.
 * Ordem dos eventos documentada em docs/gm_semantics.md. */
#ifdef __PPU__
#include <malloc.h>
#endif
#include "game.h"
#include "pkg.h"
#include "be.h"
#include "vm.h"
#include "draw.h"
#include "names.h"
#include "texmgr.h"
#include "../platform/platform.h"
#include <math.h>
static uint64_t g_log_player_at;   /* frame em que o resumo do jogador vai para o log */

Game g_game;
static int g_first_room_done;
static int g_gui_w, g_gui_h;

int64_t pt_time_ms(void) { return plat_time_us() / 1000; }

void game_set_gui_size(int w, int h) { g_gui_w = w; g_gui_h = h; }
int game_gui_w(void) { return g_gui_w > 0 ? g_gui_w : g_pkg.window_w; }
int game_gui_h(void) { return g_gui_h > 0 ? g_gui_h : g_pkg.window_h; }

/* ==================================================================== layers */
Layer* layer_by_id(int32_t id) {
    int i;
    for (i = 0; i < g_game.nlayers; i++) if (g_game.layers[i].id == id) return &g_game.layers[i];
    return NULL;
}
Layer* layer_by_name(const char* name) {
    int i;
    for (i = 0; i < g_game.nlayers; i++) if (strcmp(g_game.layers[i].name, name) == 0) return &g_game.layers[i];
    return NULL;
}
Layer* layer_create(int32_t depth, const char* name) {
    Layer* l;
    if (g_game.nlayers == g_game.caplayers) {
        g_game.caplayers = g_game.caplayers ? g_game.caplayers * 2 : 32;
        g_game.layers = (Layer*)pt_realloc(g_game.layers, sizeof(Layer) * (size_t)g_game.caplayers);
    }
    l = &g_game.layers[g_game.nlayers++];
    memset(l, 0, sizeof *l);
    l->id = g_game.next_layer_id++;
    if (name && *name) strncpy(l->name, name, sizeof l->name - 1);
    else snprintf(l->name, sizeof l->name, "_layer_%d", l->id);
    l->type = LAYER_INST;
    l->depth = depth;
    l->visible = 1;
    l->bg_sprite = -1; l->tileset = -1;
    l->bg_alpha = 1; l->bg_xscale = l->bg_yscale = 1;
    l->script_begin = v_undef(); l->script_end = v_undef();
    return l;
}
Layer* layer_for_depth(int32_t depth) {
    int i;
    Layer* l;
    for (i = 0; i < g_game.nlayers; i++)
        if (g_game.layers[i].depth == depth && g_game.layers[i].type == LAYER_INST) return &g_game.layers[i];
    l = layer_create(depth, NULL);
    l->managed = 1;
    return l;
}
void layer_destroy(int32_t id) {
    int i;
    for (i = 0; i < g_game.nlayers; i++) {
        if (g_game.layers[i].id == id) {
            Layer* l = &g_game.layers[i];
            free(l->tiles); free(l->sprites);
            v_decref(l->script_begin); v_decref(l->script_end);
            memmove(l, l + 1, sizeof(Layer) * (size_t)(g_game.nlayers - i - 1));
            g_game.nlayers--;
            return;
        }
    }
}
Layer* layer_find_element(int32_t elem_id, int* index) {
    int i, k;
    for (i = 0; i < g_game.nlayers; i++) {
        Layer* l = &g_game.layers[i];
        if (l->bg_elem_id == elem_id && l->type == LAYER_BG) { *index = -1; return l; }
        if (l->tile_elem_id == elem_id && l->type == LAYER_TILE) { *index = -2; return l; }
        for (k = 0; k < l->nsprites; k++) if (l->sprites[k].id == elem_id) { *index = k; return l; }
    }
    return NULL;
}

static void clear_layers(void) {
    while (g_game.nlayers) layer_destroy(g_game.layers[g_game.nlayers - 1].id);
}

static void load_layers(const RoomDef* rd) {
    uint32_t i, k;
    clear_layers();
    for (i = 0; i < rd->nlayer; i++) {
        const RoomLayerDef* ld = &g_pkg.rlayer[rd->layer_start + i];
        Layer* l = layer_create(ld->depth, ld->name);
        l->id = (int32_t)ld->id;
        if (l->id >= g_game.next_layer_id) g_game.next_layer_id = l->id + 1;
        l->type = (int)ld->type;
        l->visible = (int)ld->visible;
        l->x = ld->xoff; l->y = ld->yoff; l->hsp = ld->hsp; l->vsp = ld->vsp;
        switch (l->type) {
        case LAYER_BG:
            l->bg_elem_id = g_game.next_elem_id++;
            l->bg_visible = (int)ld->w[0]; l->bg_fg = (int)ld->w[1]; l->bg_sprite = (int32_t)ld->w[2];
            l->bg_htiled = (int)ld->w[3]; l->bg_vtiled = (int)ld->w[4]; l->bg_stretch = (int)ld->w[5];
            l->bg_color = ld->w[6] & 0xFFFFFF;
            l->bg_alpha = ((ld->w[6] >> 24) & 0xFF) / 255.0;
            l->bg_index = u32_as_f32(ld->w[7]); l->bg_speed = u32_as_f32(ld->w[8]);
            l->bg_speed_type = (int)ld->w[9];
            break;
        case LAYER_TILE:
            l->tile_elem_id = g_game.next_elem_id++;
            l->tileset = (int32_t)ld->w[0];
            l->tiles_w = ld->w[1]; l->tiles_h = ld->w[2];
            l->tiles = (uint32_t*)pt_malloc(sizeof(uint32_t) * (size_t)(l->tiles_w * l->tiles_h + 1));
            for (k = 0; k < l->tiles_w * l->tiles_h; k++) l->tiles[k] = be_u32(g_pkg.rtil + 4 * (size_t)(ld->w[3] + k));
            break;
        case LAYER_ASSET:
            l->nsprites = l->capsprites = (int)ld->w[1];
            l->sprites = (SpriteElem*)pt_calloc((size_t)(l->nsprites + 1), sizeof(SpriteElem));
            for (k = 0; k < ld->w[1]; k++) {
                const RoomSpriteDef* s = &g_pkg.rasp[ld->w[0] + k];
                SpriteElem* e = &l->sprites[k];
                e->id = g_game.next_elem_id++;
                e->name = s->name;
                e->sprite = s->sprite; e->x = s->x; e->y = s->y; e->sx = s->sx; e->sy = s->sy;
                e->angle = s->rot; e->color = s->color & 0xFFFFFF; e->alpha = ((s->color >> 24) & 0xFF) / 255.0;
                e->frame = s->frame; e->speed = s->aspd; e->speed_type = (int)s->aspd_type; e->visible = 1;
            }
            break;
        }
    }
}

/* layer (de instâncias) que lista este id na room */
static int32_t room_layer_of(const RoomDef* rd, uint32_t inst_id) {
    uint32_t i, k;
    for (i = 0; i < rd->nlayer; i++) {
        const RoomLayerDef* ld = &g_pkg.rlayer[rd->layer_start + i];
        if (ld->type != LAYER_INST) continue;
        for (k = 0; k < ld->w[1]; k++) if (g_pkg.rlid[ld->w[0] + k] == inst_id) return (int32_t)ld->id;
    }
    return -1;
}

/* ===================================================================== rooms */
static void run_code_global(int code) {
    Value r;
    if (code < 0) return;
    r = vm_run(code, g_global, g_global, 0, NULL);
    v_decref(r);
}

/* troca de room: pede à thread de carregamento as páginas dos tilesets, fundos, sprites de layer e
 * sprites das instâncias da room (lê enquanto a room é criada; o começo da room espera por elas) */
static void request_sprite_pages(int spr) {
    const SpriteDef* sp;
    uint32_t f;
    int last = -1;
    if (spr < 0 || spr >= g_pkg.nsprite) return;
    sp = &g_pkg.sprite[spr];
    for (f = 0; f < sp->frame_count && f < 64; f++) {
        int pg = g_pkg.tpag[g_pkg.frames[sp->frame_start + f]].page;
        if (pg != last) { tex_request(pg); last = pg; }
    }
}
static void request_room_pages(const RoomDef* rd) {
    uint32_t i, k;
    for (i = 0; i < rd->nlayer; i++) {
        const RoomLayerDef* ld = &g_pkg.rlayer[rd->layer_start + i];
        if (ld->type == LAYER_TILE && (int32_t)ld->w[0] >= 0 && (int32_t)ld->w[0] < g_pkg.nbg)
            tex_request(g_pkg.tpag[g_pkg.bg[ld->w[0]].tpag].page);
        else if (ld->type == LAYER_BG && ld->w[0]) request_sprite_pages((int32_t)ld->w[2]);
        else if (ld->type == LAYER_ASSET)
            for (k = 0; k < ld->w[1]; k++) request_sprite_pages(g_pkg.rasp[ld->w[0] + k].sprite);
    }
    for (i = 0; i < rd->ninst; i++) {
        int obj = g_pkg.rinst[rd->inst_start + i].obj;
        if (obj >= 0 && obj < g_pkg.nobj && g_pkg.obj[obj].visible) request_sprite_pages(g_pkg.obj[obj].sprite);
    }
}

static void load_room(int r) {
    const RoomDef* rd = &g_pkg.room[r];
    uint32_t i;
    int first = !g_first_room_done;
    Instance** created;
    int ncreated = 0;

#ifdef __PPU__
    { struct mallinfo mi = mallinfo();
      pt_log("room -> %s (%d) no frame %llu; heap %u MB em uso de %u MB", rd->name, r, (unsigned long long)g_game.frame,
             (unsigned)(mi.uordblks >> 20), (unsigned)(mi.arena >> 20));
      /* Folga de memória: acima de 160 MB em uso, a troca de room (atrás da transição) esvazia os
       * caches (áudio, paleta) em vez de esperar um malloc falhar no meio da fase, onde um bloco
       * grande pode não caber mesmo depois (fragmentação) e virar tela de erro. */
      if ((mi.uordblks >> 20) >= 160) {
          extern void aud_cache_release(void) __attribute__((weak));
          if (aud_cache_release) aud_cache_release();   /* primeiro só o som */
          mi = mallinfo();
          if ((mi.uordblks >> 20) >= 160) pt_release_caches();   /* ainda alto: o resto (paleta volta do HD) */
          mi = mallinfo();
          pt_log("memória: caches esvaziados na troca de room (%u MB em uso)", (unsigned)(mi.uordblks >> 20));
      } }
#else
    pt_log("room -> %s (%d) no frame %llu", rd->name, r, (unsigned long long)g_game.frame);
#endif
    tex_room_start();
    g_log_player_at = g_game.frame + 30;   /* meio segundo depois da troca, no log */
    request_room_pages(rd);
    g_game.room = r;
    g_game.room_w = rd->w; g_game.room_h = rd->h;
    g_game.room_speed = rd->speed > 0 ? rd->speed : g_pkg.fps;
    g_game.room_persistent = rd->persistent;
    g_game.bg_color = rd->bgcolor & 0xFFFFFF;
    g_game.draw_bg = (int)rd->drawbg;
    g_game.views_enabled = (int)(rd->flags & 1);
    if (rd->persistent) pt_log_once("roompersist", "rooms persistentes ainda não guardam estado (M3)");

    for (i = 0; i < MAX_VIEWS; i++) {
        View* v = &g_game.views[i];
        Camera* c = &g_game.cams[i];
        memset(v, 0, sizeof *v);
        v->camera = (int)i;
        c->used = 1; c->angle = 0; c->target = -1;
        if (i < rd->nview) {
            const RoomViewDef* d = &g_pkg.rview[rd->view_start + i];
            v->enabled = d->enabled; v->visible = d->enabled;
            v->px = d->px; v->py = d->py; v->pw = d->pw; v->ph = d->ph;
            c->x = d->x; c->y = d->y; c->w = d->w; c->h = d->h;
            c->bx = d->bx; c->by = d->by; c->sx = d->sx; c->sy = d->sy;
            c->target = d->obj;
        } else {
            c->x = c->y = 0; c->w = g_pkg.window_w; c->h = g_pkg.window_h;
        }
    }

    load_layers(rd);
    /* instâncias persistentes já existentes vão para a layer gerenciada da sua depth */
    for (i = 0; i < (uint32_t)g_ninst; i++) {
        Layer* l = layer_for_depth((int32_t)g_inst[i]->depth);
        g_inst[i]->layer = l->id;
    }

    created = (Instance**)pt_malloc(sizeof(Instance*) * (size_t)(rd->ninst + 1));
    for (i = 0; i < rd->ninst; i++) {
        const RoomInstDef* d = &g_pkg.rinst[rd->inst_start + i];
        Instance* in;
        int32_t lid;
        if (d->obj < 0 || d->obj >= g_pkg.nobj) continue;
        if (inst_find((int32_t)d->id)) continue;  /* persistente que já existe */
        in = inst_new(d->obj, d->x, d->y, (int32_t)d->id);
        in->xscale = d->sx; in->yscale = d->sy;
        in->image_speed = d->ispd; in->image_index = d->iidx;
        in->blend = d->color & 0xFFFFFF; in->alpha = ((d->color >> 24) & 0xFF) / 255.0;
        in->angle = d->rot;
        lid = room_layer_of(rd, d->id);
        if (lid >= 0) { Layer* l = layer_by_id(lid); in->layer = lid; if (l) in->depth = l->depth; }
        created[ncreated++] = in;
        if (d->precc >= 0) { Value rv = vm_run_event(d->precc, in, NULL, in->obj, EV_PRECREATE, 0); v_decref(rv); }
        event_run(in, NULL, EV_PRECREATE, 0);
        event_run(in, NULL, EV_CREATE, 0);
        if (d->cc >= 0 && !in->destroyed) { Value rv = vm_run_event(d->cc, in, NULL, in->obj, EV_CREATE, 0); v_decref(rv); }
        in->created = 1;
    }
    free(created);
    run_code_global(rd->cc);
    if (first) {
        g_first_room_done = 1;
        event_run_all(EV_OTHER, OTHER_GAME_START);
    }
    event_run_all(EV_OTHER, OTHER_ROOM_START);
}

void game_goto_room(int room) {
    if (room < 0 || room >= g_pkg.nroom) { pt_log("room_goto: room inválida %d", room); return; }
    g_game.next_room = room;
}

static void do_transition(void) {
    int r = g_game.next_room, i;
    g_game.next_room = -1;
    event_run_all(EV_OTHER, OTHER_ROOM_END);
    for (i = 0; i < g_ninst; i++) {
        Instance* in = g_inst[i];
        if (!in->persistent && !in->destroyed) inst_destroy(in, 0);
    }
    inst_cleanup_destroyed();
    load_room(r);
}

void game_init(void) {
    int i;
    memset(&g_game, 0, sizeof g_game);
    g_game.next_room = -1;
    g_game.next_layer_id = 1000000;
    g_game.next_elem_id = 1;
    g_game.start_ms = pt_time_ms();
    g_game.room_speed = g_pkg.fps;
    pt_log("rodando %d scripts globais", g_pkg.nglob);
    for (i = 0; i < g_pkg.nglob; i++) run_code_global(g_pkg.glob[i]);
    load_room(g_pkg.nroom_order ? g_pkg.room_order[0] : 0);
}

/* ===================================================================== step */
static void update_alarms(void) {
    int i, k, n = g_ninst;
    for (i = 0; i < n && i < g_ninst; i++) {
        Instance* in = g_inst[i];
        if (in->destroyed || !in->active) continue;
        for (k = 0; k < 12; k++) {
            /* desativada (ou destruída) por um alarme anterior: os outros esperam a reativação.
             * Ex.: obj_rank no alarme 0 arma o 1 e chama textures_offload, que desativa tudo; o 1
             * disparava na hora com o jogador desativado e a tela de resultados não saía mais. */
            if (in->destroyed || !in->active) break;
            if (in->alarm[k] > 0 && --in->alarm[k] == 0) {
                in->alarm[k] = -1;
                event_run(in, NULL, EV_ALARM, (uint32_t)k);
            }
        }
    }
}

static void update_motion(void) {
    int i;
    for (i = 0; i < g_ninst; i++) {
        Instance* in = g_inst[i];
        if (in->destroyed || !in->active) continue;
        if (in->friction != 0 && in->speed != 0) {
            double s = in->speed > 0 ? in->speed - in->friction : in->speed + in->friction;
            if ((in->speed > 0 && s < 0) || (in->speed < 0 && s > 0)) s = 0;
            in->speed = s;
            in->hspeed = s * cos(in->direction * 3.14159265358979323846 / 180);
            in->vspeed = -s * sin(in->direction * 3.14159265358979323846 / 180);
        }
        if (in->gravity != 0) {
            double a = in->gravity_dir * 3.14159265358979323846 / 180;
            in->hspeed += in->gravity * cos(a);
            in->vspeed -= in->gravity * sin(a);
            in->speed = sqrt(in->hspeed * in->hspeed + in->vspeed * in->vspeed);
        }
        in->x += in->hspeed;
        in->y += in->vspeed;
    }
}

static void collision_events(void) {
    int i, j, n = g_ninst, nL;
    Instance** L;
    /* só entram instâncias que já existiam no começo (g_inst está em ordem de criação) */
    uint32_t lim = n ? g_inst[n - 1]->order : 0;
    for (i = 0; i < n && i < g_ninst; i++) {
        Instance* a = g_inst[i];
        int o = a->obj, guard = 0;
        if (a->destroyed || !a->active) continue;
        /* eventos de colisão do objeto e dos pais */
        while (o >= 0 && o < g_pkg.nobj && guard++ < 32) {
            const ObjDef* od = &g_pkg.obj[o];
            uint32_t k;
            for (k = 0; k < od->ev_count[EV_COLLISION]; k++) {
                const EventDef* e = &g_pkg.event[od->ev_start[EV_COLLISION] + k];
                if (e->code < 0 || obj_live((int)e->sub) == 0) continue;
                nL = inst_candidates((int)e->sub, &L);
                for (j = 0; j < nL; j++) {
                    Instance* b = L[j];
                    if (b->order > lim) break;
                    if (b == a || b->destroyed || !b->active || !obj_is_a(b->obj, (int)e->sub)) continue;
                    if (inst_collide(a, a->x, a->y, b)) {
                        Value r = vm_run_event(e->code, a, b, o, EV_COLLISION, e->sub);
                        v_decref(r);
                        if (a->destroyed) break;
                        nL = inst_candidates((int)e->sub, &L);   /* o evento pode ter criado instâncias */
                    }
                }
            }
            o = od->parent;
        }
    }
}

static void update_animation(void) {
    int i, n = g_ninst;
    for (i = 0; i < n && i < g_ninst; i++) {
        Instance* in = g_inst[i];
        const SpriteDef* sp;
        double step, nf;
        if (in->destroyed || !in->active) continue;
        if (in->sprite_index < 0 || in->sprite_index >= g_pkg.nsprite) continue;
        sp = &g_pkg.sprite[in->sprite_index];
        nf = sp->frame_count;
        step = in->image_speed * (sp->speed_type == 0 ? sp->speed / (g_game.room_speed > 0 ? g_game.room_speed : 60) : sp->speed);
        in->image_index += step;
        if (nf > 0 && (in->image_index >= nf || in->image_index < 0)) {
            in->image_index = fmod(in->image_index, nf);
            if (in->image_index < 0) in->image_index += nf;
            event_run(in, NULL, EV_OTHER, OTHER_ANIM_END);
        }
    }
    for (i = 0; i < g_game.nlayers; i++) {
        Layer* l = &g_game.layers[i];
        int k;
        l->x += l->hsp; l->y += l->vsp;
        for (k = 0; k < l->nsprites; k++) {
            SpriteElem* e = &l->sprites[k];
            if (e->sprite >= 0 && e->sprite < g_pkg.nsprite) {
                const SpriteDef* sp = &g_pkg.sprite[e->sprite];
                e->frame += e->speed * (e->speed_type == 0 ? sp->speed / g_game.room_speed : sp->speed) *
                            (sp->speed_type == 0 ? 1.0 : 1.0);
            }
        }
    }
}

static void update_cameras(void) {
    int i;
    for (i = 0; i < MAX_VIEWS; i++) {
        Camera* c = &g_game.cams[g_game.views[i].camera >= 0 && g_game.views[i].camera < MAX_CAMERAS ? g_game.views[i].camera : 0];
        Instance* t;
        if (!g_game.views[i].enabled || c->target < 0) continue;
        t = inst_first_of(c->target);
        if (!t) continue;
        if (t->x < c->x + c->bx) c->x = t->x - c->bx;
        if (t->x > c->x + c->w - c->bx) c->x = t->x - c->w + c->bx;
        if (t->y < c->y + c->by) c->y = t->y - c->by;
        if (t->y > c->y + c->h - c->by) c->y = t->y - c->h + c->by;
        if (c->x < 0) c->x = 0;
        if (c->y < 0) c->y = 0;
        if (c->x + c->w > g_game.room_w) c->x = g_game.room_w - c->w;
        if (c->y + c->h > g_game.room_h) c->y = g_game.room_h - c->h;
    }
}

/* ==================================================================== draw */
typedef struct { double depth; int kind; uint32_t order; void* p; } DrawItem;

static int cmp_items(const void* a, const void* b) {
    const DrawItem* x = (const DrawItem*)a;
    const DrawItem* y = (const DrawItem*)b;
    if (x->depth != y->depth) return x->depth > y->depth ? -1 : 1;
    if (x->kind != y->kind) return x->kind - y->kind;
    /* mesma depth: instância mais nova antes (fica atrás), como no GM 2.x (ver cmp_inst_depth) */
    if (x->kind == 1) return x->order > y->order ? -1 : (x->order < y->order);
    return x->order < y->order ? -1 : (x->order > y->order);
}

static void draw_layer(Layer* l, double vx, double vy, double vw, double vh) {
    int k;
    if (!l->visible) return;
    if (l->type == LAYER_BG && l->bg_visible) {
        if (l->bg_sprite < 0) {
            draw_rect(vx, vy, vx + vw, vy + vh, l->bg_color, l->bg_color, l->bg_color, l->bg_color, l->bg_alpha, 0);
        } else if (l->bg_stretch) {
            draw_sprite_stretched(l->bg_sprite, l->bg_index, l->x, l->y, g_game.room_w, g_game.room_h, l->bg_color, l->bg_alpha);
        } else if (l->bg_htiled || l->bg_vtiled) {
            draw_sprite_tiled_full(l->bg_sprite, l->bg_index, l->x, l->y, l->bg_xscale, l->bg_yscale, l->bg_color,
                                   l->bg_alpha, l->bg_htiled, l->bg_vtiled);
        } else {
            const SpriteDef* sp = &g_pkg.sprite[l->bg_sprite];
            draw_sprite_full(l->bg_sprite, l->bg_index, l->x + sp->ox, l->y + sp->oy, l->bg_xscale, l->bg_yscale, 0,
                             l->bg_color, l->bg_alpha);
        }
    } else if (l->type == LAYER_TILE && l->tileset >= 0 && l->tileset < g_pkg.nbg) {
        const BgDef* bg = &g_pkg.bg[l->tileset];
        int x0 = (int)floor((vx - l->x) / bg->tw), y0 = (int)floor((vy - l->y) / bg->th);
        int x1 = (int)ceil((vx + vw - l->x) / bg->tw), y1 = (int)ceil((vy + vh - l->y) / bg->th), tx, ty;
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > (int)l->tiles_w) x1 = (int)l->tiles_w;
        if (y1 > (int)l->tiles_h) y1 = (int)l->tiles_h;
        for (ty = y0; ty < y1; ty++)
            for (tx = x0; tx < x1; tx++)
                draw_tile(l->tileset, l->tiles[ty * l->tiles_w + tx], l->x + tx * (double)bg->tw, l->y + ty * (double)bg->th, 1);
    } else if (l->type == LAYER_ASSET) {
        for (k = 0; k < l->nsprites; k++) {
            SpriteElem* e = &l->sprites[k];
            if (e->visible) draw_sprite_full(e->sprite, e->frame, e->x, e->y, e->sx, e->sy, e->angle, e->color, e->alpha);
        }
    }
}

static void draw_instance(Instance* in) {
    if (!in->visible || in->destroyed || !in->active) return;
    if (!event_run(in, NULL, EV_DRAW, DRAW_NORMAL))
        draw_sprite_full(in->sprite_index, in->image_index, in->x, in->y, in->xscale, in->yscale, in->angle,
                         in->blend, in->alpha);
}

static void run_layer_script(Value* s) {
    if (s->t != VT_UNDEF) { Value r = vm_call_value(*s, g_global, g_global, 0, NULL); v_decref(r); }
}

static void render_world(double vx, double vy, double vw, double vh) {
    int n = g_game.nlayers + g_ninst, i, k = 0;
    DrawItem* items = (DrawItem*)pt_malloc(sizeof(DrawItem) * (size_t)(n + 1));
    for (i = 0; i < g_game.nlayers; i++) {
        Layer* l = &g_game.layers[i];
        items[k].depth = l->depth; items[k].kind = 0; items[k].order = (uint32_t)i; items[k].p = l; k++;
    }
    for (i = 0; i < g_ninst; i++) {
        Instance* in = g_inst[i];
        if (in->destroyed || !in->active || !in->visible) continue;
        items[k].depth = in->depth; items[k].kind = 1; items[k].order = in->order; items[k].p = in; k++;
    }
    qsort(items, (size_t)k, sizeof(DrawItem), cmp_items);
    for (i = 0; i < k; i++) {
        if (items[i].kind == 0) {
            Layer* l = (Layer*)items[i].p;
            int32_t id = l->id;
            run_layer_script(&l->script_begin);
            l = layer_by_id(id);   /* o script pode ter mexido nas layers */
            if (l) draw_layer(l, vx, vy, vw, vh);
            l = layer_by_id(id);
            if (l) run_layer_script(&l->script_end);
        } else {
            draw_instance((Instance*)items[i].p);
        }
    }
    free(items);
}

/* Eventos de Draw (Pre/Begin/End/Post/GUI): só instâncias visíveis, em ordem de depth
 * (maior primeiro), igual ao desenho do mundo. */
static int cmp_inst_depth(const void* a, const void* b) {
    const Instance* x = *(Instance* const*)a;
    const Instance* y = *(Instance* const*)b;
    if (x->depth != y->depth) return x->depth > y->depth ? -1 : 1;
    /* depth igual: a instância mais nova é desenhada antes (fica atrás), como no GM 2.x; o fim da
     * abertura depende disso (o fundo criado depois do soco do Peppino e do título fica atrás deles) */
    return x->order > y->order ? -1 : (x->order < y->order);
}
static void draw_event_all(uint32_t sub) {
    int i, k = 0, n = g_ninst;
    Instance** list = (Instance**)pt_malloc(sizeof(Instance*) * (size_t)(n + 1));
    for (i = 0; i < n; i++) {
        Instance* in = g_inst[i];
        /* só quem tem o evento: a lista (e o qsort) era de todas as visíveis, ~7 vezes por frame */
        if (!in->destroyed && in->active && in->visible && event_find(in->obj, EV_DRAW, sub, NULL) >= 0) list[k++] = in;
    }
    if (k > 1) qsort(list, (size_t)k, sizeof(Instance*), cmp_inst_depth);
    for (i = 0; i < k; i++)
        if (!list[i]->destroyed && list[i]->active) event_run(list[i], NULL, EV_DRAW, sub);
    free(list);
}

static void render(void) {
    int i, any = 0, maxw = 0, maxh = 0;
    double psx = 1, psy = 1;
    g_game.in_draw = 1;
    surf_begin_frame();
    gfx_set_blend(GFX_BLEND_NORMAL);

    /* tamanho da application_surface = extensão das portas visíveis */
    for (i = 0; i < MAX_VIEWS; i++) {
        View* v = &g_game.views[i];
        if (!g_game.views_enabled || !v->visible) continue;
        if (v->px + v->pw > maxw) maxw = v->px + v->pw;
        if (v->py + v->ph > maxh) maxh = v->py + v->ph;
    }
    if (maxw <= 0 || maxh <= 0) { maxw = g_pkg.window_w; maxh = g_pkg.window_h; }
    surf_app_ensure(maxw, maxh);
    /* as portas são escaladas para o tamanho real da application_surface */
    { int aw, ah; surf_app_size(&aw, &ah); psx = (double)aw / maxw; psy = (double)ah / maxh; maxw = aw; maxh = ah; }

    /* Pre Draw: no back buffer */
    draw_base_target(0);
    draw_set_identity();
    draw_clear_color(0, 1);
    draw_event_all(DRAW_PRE);

    /* mundo: na application_surface */
    draw_base_target(1);
    if (g_game.draw_bg) draw_clear_color(g_game.bg_color, 1); else draw_clear_color(0, 1);
    for (i = 0; i < MAX_VIEWS; i++) {
        View* v = &g_game.views[i];
        Camera* c;
        if (!g_game.views_enabled || !v->visible) continue;
        c = &g_game.cams[v->camera >= 0 && v->camera < MAX_CAMERAS ? v->camera : 0];
        draw_set_view(c->x, c->y, c->w, c->h, c->angle, (int)(v->px * psx), (int)(v->py * psy), (int)(v->pw * psx), (int)(v->ph * psy));
        draw_event_all(DRAW_BEGIN);
        render_world(c->x, c->y, c->w, c->h);
        draw_event_all(DRAW_END);
        any = 1;
    }
    if (!any) {
        draw_set_view(0, 0, maxw, maxh, 0, 0, 0, maxw, maxh);
        draw_event_all(DRAW_BEGIN);
        render_world(0, 0, maxw, maxh);
        draw_event_all(DRAW_END);
    }

    /* back buffer: desenho automático da application_surface (letterbox) e Post Draw */
    draw_base_target(0);
    draw_set_identity();
    if (g_app_auto_draw) {
        double s = (double)g_pkg.window_w / maxw;
        if ((double)g_pkg.window_h / maxh < s) s = (double)g_pkg.window_h / maxh;
        gfx_set_blend(GFX_BLEND_NORMAL);
        draw_surface_full(surf_app(), (g_pkg.window_w - maxw * s) / 2, (g_pkg.window_h - maxh * s) / 2, s, s, 0, 0xFFFFFF, 1);
    }
    draw_event_all(DRAW_POST);

    /* GUI: coordenadas da GUI escaladas para o back buffer */
    draw_base_target(0);
    draw_set_view(0, 0, game_gui_w(), game_gui_h(), 0, 0, 0, g_pkg.window_w, g_pkg.window_h);
    g_game.drawing_gui = 1;
    if (!getenv("PT_NO_GUI")) {
        draw_event_all(DRAW_GUI_BEGIN);
        draw_event_all(DRAW_GUI);
        draw_event_all(DRAW_GUI_END);
    }
    g_game.drawing_gui = 0;
    g_game.in_draw = 0;
    gfx_set_target(NULL);
    { int64_t tp = plat_time_us(); gfx_present(); g_time_present += plat_time_us() - tp; }
    tex_frame_end();
}

/* PT_SET=objeto.var=valor@frame[,...]: muda uma variável num frame (depuração no PC). Número ou
 * texto; "alarmN" arma o alarme N. Ex.: PT_SET=obj_rank.alarm0=1@600 */
static void set_vars(void) {
    static const char* w = (const char*)1;
    char buf[512], *tok, *next;
    if (w == (const char*)1) w = getenv("PT_SET");
    if (!w) return;
    snprintf(buf, sizeof buf, "%s", w);
    for (tok = buf; tok; tok = next) {
        char *dot, *eq, *at;
        Instance* in;
        next = strchr(tok, ',');
        if (next) *next++ = 0;
        dot = strchr(tok, '.'); eq = strchr(tok, '='); at = strchr(tok, '@');
        if (!dot || !eq || !at || (uint64_t)atoll(at + 1) != g_game.frame) continue;
        *dot = 0; *eq = 0; *at = 0;
        in = inst_first_of(pkg_find_object(tok));
        if (!in) { pt_log("PT_SET: %s não existe", tok); continue; }
        if (!strncmp(dot + 1, "alarm", 5) && dot[6] >= '0' && dot[6] <= '9') { in->alarm[atoi(dot + 6)] = atoi(eq + 1); }
        else {
            char* end;
            double d = strtod(eq + 1, &end);
            Value v = *end ? v_str(eq + 1) : v_real(d);
            int bv = bv_lookup(dot + 1);
            if (bv >= 0) bv_set(in, bv, -1, v); else obj_set_var(&in->base, names_intern(dot + 1), v);
            v_decref(v);
        }
        pt_log("PT_SET: %s.%s = %s", tok, dot + 1, eq + 1);
    }
}

/* PT_WATCH=objeto.var[,objeto.var...]: loga as variáveis a cada 60 frames (depuração) */
static void watch_vars(void) {
    static const char* w = (const char*)1;
    char buf[256], *tok, *next;
    if (w == (const char*)1) w = getenv("PT_WATCH");
    if (!w || g_game.frame % 60) return;
    strncpy(buf, w, sizeof buf - 1); buf[sizeof buf - 1] = 0;
    for (tok = buf; tok; tok = next) {   /* separa por vírgula (sem strtok_s/strtok_r) */
        next = strchr(tok, ',');
        if (next) *next++ = 0;
        char* dot = strchr(tok, '.');
        Instance* in;
        if (!dot) continue;
        *dot = 0;
        in = inst_first_of(pkg_find_object(tok));
        if (in) {
            int bv = bv_lookup(dot + 1);
            Value v = bv >= 0 ? bv_get(in, bv, -1) : obj_get_var(&in->base, names_intern(dot + 1));
            GMString* g = v_to_gms(v);
            pt_log("[watch f%llu] %s.%s = %s", (unsigned long long)g_game.frame, tok, dot + 1, g->s);
            v_decref(v_str_take(g)); v_decref(v);
        }
    }
}

/* PT_DUMP=f1,f2,...: lista as instâncias nesses frames (g_game.frame), na ordem de desenho */
/* resumo do jogador e das views (diagnóstico de tela preta: vai para o log a cada troca de room) */
void game_log_player(const char* why) {
    Instance* pl = inst_first_of(pkg_find_object("obj_player1"));
    int i;
    if (pl) {
        Value st = obj_get_var(&pl->base, names_intern("state"));
        pt_log("[diag %s] obj_player1 x=%.1f y=%.1f state=%g ativo=%d vis=%d spr=%d", why, pl->x, pl->y, v_to_real(st),
               pl->active, pl->visible, pl->sprite_index);
        v_decref(st);
    } else pt_log("[diag %s] sem obj_player1", why);
    for (i = 0; i < MAX_VIEWS; i++) {
        const View* v = &g_game.views[i];
        if (v->enabled || i == 0)
            pt_log("[diag %s] view %d: ligada=%d visivel=%d porta %d,%d %dx%d camera=%d", why, i, v->enabled, v->visible, v->px, v->py, v->pw, v->ph, v->camera);
        if ((v->enabled || i == 0) && v->camera >= 0 && v->camera < MAX_CAMERAS) {
            const Camera* c = &g_game.cams[v->camera];
            pt_log("[diag %s] camera %d: %.1f,%.1f %.0fx%.0f (room %dx%d)", why, v->camera, c->x, c->y, c->w, c->h,
                   (int)g_pkg.room[g_game.room].w, (int)g_pkg.room[g_game.room].h);
        }
    }
    {
        int na = 0, ni = 0;
        for (i = 0; i < g_ninst; i++) if (!g_inst[i]->destroyed) { if (g_inst[i]->active) na++; else ni++; }
        pt_log("[diag %s] instâncias: %d ativas, %d desativadas", why, na, ni);
    }
}
static int g_dump_now;
void game_request_dump(void) { g_dump_now = 1; }   /* PS3: L3+R3 */

static void dump_instances(void) {
    static const char* spec = (const char*)1;
    const char* p;
    int hit = 0, i, k = 0;
    Instance** list;
    if (spec == (const char*)1) spec = getenv("PT_DUMP");
    for (p = spec; p && *p; p = strchr(p, ',') ? strchr(p, ',') + 1 : NULL)
        if ((uint64_t)atoll(p) == g_game.frame) hit = 1;
    if (g_log_player_at && g_game.frame == g_log_player_at) { g_log_player_at = 0; game_log_player(g_pkg.room[g_game.room].name); }
    if (g_dump_now) { hit = 1; g_dump_now = 0; game_log_player("L3+R3"); }
    if (!hit) return;
    {   /* PT_DUMP_DRAWS=N: loga também as N chamadas de desenho seguintes */
        extern int g_trace_draw;
        const char* t = getenv("PT_DUMP_DRAWS");
        if (t) g_trace_draw = atoi(t);
    }
    list = (Instance**)pt_malloc(sizeof(Instance*) * (size_t)(g_ninst + 1));
    for (i = 0; i < g_ninst; i++) if (!g_inst[i]->destroyed) list[k++] = g_inst[i];
    qsort(list, (size_t)k, sizeof(Instance*), cmp_inst_depth);
    pt_log("[dump f%llu] %d instâncias (ordem de desenho):", (unsigned long long)g_game.frame, k);
    for (i = 0; i < k; i++) {
        const Instance* in = list[i];
        pt_log("  %-28s id=%d depth=%g ordem=%u spr=%d img=%.2f vis=%d ativo=%d x=%.1f y=%.1f esc=%.2fx%.2f a=%.2f",
               g_pkg.obj[in->obj].name, in->id, in->depth, in->order, in->sprite_index, in->image_index,
               in->visible, in->active, in->x, in->y, in->xscale, in->yscale, in->alpha);
    }
    free(list);
}

/* tempo acumulado (us) de cada parte do frame, para o log de desempenho da plataforma */
int64_t g_time_logic, g_time_draw, g_time_present;

void game_step(void) {
    int i;
    int64_t t0 = plat_time_us(), t1, p0 = g_time_present;
    watch_vars();
    set_vars();
    dump_instances();
    { extern void async_dispatch(void); async_dispatch(); }
    if (g_game.next_room >= 0) do_transition();
    for (i = 0; i < g_ninst; i++) { g_inst[i]->xprev = g_inst[i]->x; g_inst[i]->yprev = g_inst[i]->y; }
    event_run_all(EV_STEP, STEP_BEGIN);
    update_alarms();
    event_run_all(EV_STEP, STEP_NORMAL);
    update_motion();
    collision_events();
    event_run_all(EV_STEP, STEP_END);
    update_animation();
    update_cameras();
    t1 = plat_time_us();
    g_time_logic += t1 - t0;
    render();
    g_time_draw += plat_time_us() - t1 - (g_time_present - p0);
    inst_cleanup_destroyed();
    g_game.frame++;
}
