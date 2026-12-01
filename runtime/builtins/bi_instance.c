/* SPDX-License-Identifier: GPL-3.0-or-later
 * Instâncias, colisão (bbox por enquanto; máscara precisa no M3), objetos, rooms e assets. */
#include "bi.h"
#include <math.h>

#define NOONE (-4)

/* Instância "candidata" casa com o alvo (objeto, id, all)? */
static int matches(Instance* in, int target) {
    if (in->destroyed || !in->active) return 0;
    if (target == -3) return 1;
    if (target >= FIRST_INSTANCE_ID) return in->id == target;
    return obj_is_a(in->obj, target);
}
static int target_of(int argc, Value* argv, int i) {
    Value v = AV(argc, argv, i);
    int t = v_to_int(v);
    if (t == -1) { Instance* s = vm_self_inst(); return s ? s->id : NOONE; }
    if (t == -2) { Instance* o = obj_as_inst(vm_other()); return o ? o->id : NOONE; }
    return t;
}

/* ds_list_add resolvida uma vez (builtin_find é busca por nome) */
static int id_ds_list_add(void) { static int id = -1; if (id < 0) id = builtin_find("ds_list_add"); return id; }

/* Candidata vinda de inst_candidates casa com o alvo? A lista de um objeto já só tem herdeiros
 * dele, a de um id só a instância e a de "all" tudo: falta só ver se está viva e ativa. */
static int cand_ok(Instance* in, int target) {
    if (in->destroyed || !in->active) return 0;
    if (target == -3 || target >= FIRST_INSTANCE_ID || (target >= 0 && target < g_pkg.nobj)) return 1;
    return matches(in, target);
}

/* candidatas do alvo (ver inst_candidates); os laços que usam isto não rodam GML */
static Instance** L_;
static int nL_;

static int overlap(double l1, double t1, double r1, double b1, double l2, double t2, double r2, double b2) {
    return l1 < r2 && l2 < r1 && t1 < b2 && t2 < b1;
}

/* Percorre instâncias que colidem com a bbox; para na primeira se out_list == NULL */
static Instance* first_overlap(Instance* self, double x, double y, int target, int* count, Value list_id) {
    int i, n = 0;
    Instance* first = NULL;
    if (!self) return NULL;
    for (i = 0, nL_ = inst_candidates(target, &L_); i < nL_; i++) {
        Instance* o = L_[i];
        if (o == self || !cand_ok(o, target)) continue;
        if (!inst_collide(self, x, y, o)) continue;
        if (!first) first = o;
        n++;
        if (list_id.t != VT_UNDEF) {
            Value args[2];
            args[0] = list_id; args[1] = v_real(o->id);
            v_decref(builtin_call(id_ds_list_add(), 2, args));
        } else break;
    }
    if (count) *count = n;
    return first;
}

BI(place_meeting) { R_BOOL(first_overlap(vm_self_inst(), AR(argc, argv, 0), AR(argc, argv, 1), target_of(argc, argv, 2), NULL, v_undef()) != NULL); }
BI(instance_place) {
    Instance* o = first_overlap(vm_self_inst(), AR(argc, argv, 0), AR(argc, argv, 1), target_of(argc, argv, 2), NULL, v_undef());
    R_REAL(o ? o->id : NOONE);
}
BI(instance_place_list) {
    int n = 0;
    first_overlap(vm_self_inst(), AR(argc, argv, 0), AR(argc, argv, 1), target_of(argc, argv, 2), &n, AV(argc, argv, 3));
    R_REAL(n);
}
BI(position_meeting) {
    double x = AR(argc, argv, 0), y = AR(argc, argv, 1);
    int target = target_of(argc, argv, 2), i;
    for (i = 0, nL_ = inst_candidates(target, &L_); i < nL_; i++) if (matches(L_[i], target) && inst_point_hit(L_[i], x, y)) R_BOOL(1);
    R_BOOL(0);
}

static int seg_hits_box(double x1, double y1, double x2, double y2, double l, double t, double r, double b) {
    /* Liang-Barsky */
    double t0 = 0, t1 = 1, dx = x2 - x1, dy = y2 - y1;
    double p[4] = { -dx, dx, -dy, dy }, q[4] = { x1 - l, r - x1, y1 - t, b - y1 };
    int i;
    for (i = 0; i < 4; i++) {
        if (p[i] == 0) { if (q[i] < 0) return 0; }
        else {
            double u = q[i] / p[i];
            if (p[i] < 0) { if (u > t1) return 0; if (u > t0) t0 = u; }
            else { if (u < t0) return 0; if (u < t1) t1 = u; }
        }
    }
    return 1;
}
BI(collision_line) {
    double x1 = AR(argc, argv, 0), y1 = AR(argc, argv, 1), x2 = AR(argc, argv, 2), y2 = AR(argc, argv, 3), l, t, r, b;
    int target = target_of(argc, argv, 4), notme = AB(argc, argv, 6), i;
    Instance* self = vm_self_inst();
    for (i = 0, nL_ = inst_candidates(target, &L_); i < nL_; i++) {
        Instance* o = L_[i];
        if ((notme && o == self) || !matches(o, target) || !inst_bbox(o, &l, &t, &r, &b)) continue;
        if (seg_hits_box(x1, y1, x2, y2, l, t, r, b)) R_REAL(o->id);
    }
    R_REAL(NOONE);
}
BI(collision_line_list) {
    double x1 = AR(argc, argv, 0), y1 = AR(argc, argv, 1), x2 = AR(argc, argv, 2), y2 = AR(argc, argv, 3), l, t, r, b;
    int target = target_of(argc, argv, 4), notme = AB(argc, argv, 6), i, n = 0;
    Instance* self = vm_self_inst();
    for (i = 0, nL_ = inst_candidates(target, &L_); i < nL_; i++) {
        Instance* o = L_[i];
        if ((notme && o == self) || !matches(o, target) || !inst_bbox(o, &l, &t, &r, &b)) continue;
        if (seg_hits_box(x1, y1, x2, y2, l, t, r, b)) {
            Value args[2];
            args[0] = AV(argc, argv, 7); args[1] = v_real(o->id);
            v_decref(builtin_call(id_ds_list_add(), 2, args));
            n++;
        }
    }
    R_REAL(n);
}
BI(collision_rectangle) {
    double x1 = AR(argc, argv, 0), y1 = AR(argc, argv, 1), x2 = AR(argc, argv, 2), y2 = AR(argc, argv, 3), tmp;
    int target = target_of(argc, argv, 4), notme = AB(argc, argv, 6), i;
    Instance* self = vm_self_inst();
    if (x1 > x2) { tmp = x1; x1 = x2; x2 = tmp; }
    if (y1 > y2) { tmp = y1; y1 = y2; y2 = tmp; }
    for (i = 0, nL_ = inst_candidates(target, &L_); i < nL_; i++) {
        Instance* o = L_[i];
        if ((notme && o == self) || !matches(o, target)) continue;
        if (inst_rect_hit(o, (int)floor(x1 + 0.5), (int)floor(y1 + 0.5), (int)floor(x2 + 0.5), (int)floor(y2 + 0.5))) R_REAL(o->id);
    }
    R_REAL(NOONE);
}

static Instance* nearest(double x, double y, int target, int furthest) {
    Instance* best = NULL;
    double bd = furthest ? -1 : 1e300;
    int i;
    for (i = 0, nL_ = inst_candidates(target, &L_); i < nL_; i++) {
        Instance* o = L_[i];
        double d;
        if (!matches(o, target)) continue;
        d = (o->x - x) * (o->x - x) + (o->y - y) * (o->y - y);
        if (furthest ? d > bd : d < bd) { bd = d; best = o; }
    }
    return best;
}
BI(instance_nearest) { Instance* o = nearest(AR(argc, argv, 0), AR(argc, argv, 1), target_of(argc, argv, 2), 0); R_REAL(o ? o->id : NOONE); }
BI(instance_furthest) { Instance* o = nearest(AR(argc, argv, 0), AR(argc, argv, 1), target_of(argc, argv, 2), 1); R_REAL(o ? o->id : NOONE); }

static double box_dist(double l1, double t1, double r1, double b1, double l2, double t2, double r2, double b2) {
    double dx = l2 > r1 ? l2 - r1 : (l1 > r2 ? l1 - r2 : 0);
    double dy = t2 > b1 ? t2 - b1 : (t1 > b2 ? t1 - b2 : 0);
    return sqrt(dx * dx + dy * dy);
}
BI(distance_to_object) {
    Instance* s = vm_self_inst();
    double l, t, r, b, l2, t2, r2, b2, best = 1000000;
    int target = target_of(argc, argv, 0), i;
    if (!s) R_REAL(best);
    if (!inst_bbox(s, &l, &t, &r, &b)) { l = r = s->x; t = b = s->y; }
    for (i = 0, nL_ = inst_candidates(target, &L_); i < nL_; i++) {
        Instance* o = L_[i];
        double d;
        if (o == s || !matches(o, target)) continue;
        if (!inst_bbox(o, &l2, &t2, &r2, &b2)) { l2 = r2 = o->x; t2 = b2 = o->y; }
        d = box_dist(l, t, r, b, l2, t2, r2, b2);
        if (d < best) best = d;
    }
    R_REAL(best);
}
BI(distance_to_point) {
    Instance* s = vm_self_inst();
    double l, t, r, b, x = AR(argc, argv, 0), y = AR(argc, argv, 1);
    if (!s) R_REAL(0);
    if (!inst_bbox(s, &l, &t, &r, &b)) { l = r = s->x; t = b = s->y; }
    R_REAL(box_dist(l, t, r, b, x, y, x, y));
}
BI(move_towards_point) {
    Instance* s = vm_self_inst();
    double dx, dy, d;
    if (!s) return v_undef();
    dx = AR(argc, argv, 0) - s->x; dy = AR(argc, argv, 1) - s->y;
    d = atan2(-dy, dx) * 180 / 3.14159265358979323846;
    if (d < 0) d += 360;
    bv_set(s, BV_DIRECTION, -1, v_real(d));
    bv_set(s, BV_SPEED, -1, v_real(AR(argc, argv, 2)));
    return v_undef();
}
BI(move_snap) {
    Instance* s = vm_self_inst();
    double h = AR(argc, argv, 0), v = AR(argc, argv, 1);
    if (!s) return v_undef();
    if (h > 0) s->x = floor(s->x / h + 0.5) * h;
    if (v > 0) s->y = floor(s->y / v + 0.5) * v;
    return v_undef();
}

BI(instance_exists) {
    int t = target_of(argc, argv, 0), i;
    if (t >= FIRST_INSTANCE_ID) R_BOOL(inst_find(t) && inst_find(t)->active);
    for (i = 0, nL_ = inst_candidates(t, &L_); i < nL_; i++) if (matches(L_[i], t)) R_BOOL(1);
    R_BOOL(0);
}
BI(instance_number) { R_REAL(inst_count_of(target_of(argc, argv, 0))); }
BI(instance_find) {
    int t = target_of(argc, argv, 0), n = AI(argc, argv, 1), i;
    for (i = 0, nL_ = inst_candidates(t, &L_); i < nL_; i++) if (matches(L_[i], t) && n-- == 0) R_REAL(L_[i]->id);
    R_REAL(NOONE);
}
BI(instance_destroy) {
    int run = argc > 1 ? AB(argc, argv, 1) : 1, i;
    if (argc == 0) { inst_destroy(vm_self_inst(), 1); return v_undef(); }
    {
        int t = target_of(argc, argv, 0);
        if (t >= FIRST_INSTANCE_ID) { inst_destroy(inst_find(t), run); return v_undef(); }
        for (i = 0; i < g_ninst; i++) if (matches(g_inst[i], t)) inst_destroy(g_inst[i], run);
    }
    return v_undef();
}

static Value create_with(double x, double y, int obj, int32_t depth, int use_layer, int32_t layer, Value vars) {
    Instance* in;
    if (obj < 0 || obj >= g_pkg.nobj) { pt_log_once("createbad", "instance_create com objeto inválido"); R_REAL(NOONE); }
    in = inst_create(obj, x, y, 0);
    if (use_layer) {
        Layer* l = layer_by_id(layer);
        if (l) { in->layer = l->id; in->depth = l->depth; }
    } else {
        Layer* l = layer_for_depth(depth);
        in->depth = depth; in->layer = l ? l->id : -1;
    }
    if (vars.t == VT_STRUCT) {
        uint32_t i;
        GMObj* s = vars.u.o;
        for (i = 0; i < s->vars.cap; i++) if (s->vars.keys[i] >= 0) {
            const char* nm = names_get(s->vars.keys[i]);
            int bv = bv_lookup(nm);
            if (bv >= 0) bv_set(in, bv, -1, s->vars.vals[i]);
            else obj_set_var(&in->base, s->vars.keys[i], s->vars.vals[i]);
        }
    }
    event_run(in, NULL, EV_PRECREATE, 0);
    event_run(in, NULL, EV_CREATE, 0);
    in->created = 1;
    R_REAL(in->id);
}
BI(instance_create_depth) {
    return create_with(AR(argc, argv, 0), AR(argc, argv, 1), AI(argc, argv, 3), AI(argc, argv, 2), 0, 0, AV(argc, argv, 4));
}
BI(instance_create_layer) {
    Value lv = AV(argc, argv, 2);
    int32_t lid;
    if (lv.t == VT_STRING) { Layer* l = layer_by_name(lv.u.s->s); lid = l ? l->id : -1; }
    else lid = v_to_int(lv);
    return create_with(AR(argc, argv, 0), AR(argc, argv, 1), AI(argc, argv, 3), 0, 1, lid, AV(argc, argv, 4));
}

static void set_active(int target, int on) {
    int i;
    for (i = 0; i < g_ninst; i++) {
        Instance* in = g_inst[i];
        if (in->destroyed) continue;
        if (target == -3 || (target >= FIRST_INSTANCE_ID ? in->id == target : obj_is_a(in->obj, target))) inst_set_active(in, on);
    }
}
BI(instance_activate_object) { set_active(target_of(argc, argv, 0), 1); return v_undef(); }
BI(instance_deactivate_object) { set_active(target_of(argc, argv, 0), 0); return v_undef(); }
BI(instance_activate_all) { UNUSED_ARGS; set_active(-3, 1); return v_undef(); }
BI(instance_deactivate_all) {
    Instance* self = vm_self_inst();
    int notme = AB(argc, argv, 0);
    set_active(-3, 0);
    if (notme && self) inst_set_active(self, 1);
    return v_undef();
}

/* ---- objetos, rooms e assets ---- */
BI(object_get_parent) { int o = AI(argc, argv, 0); R_REAL((o >= 0 && o < g_pkg.nobj) ? g_pkg.obj[o].parent : -1); }
BI(object_get_name) { int o = AI(argc, argv, 0); return v_str((o >= 0 && o < g_pkg.nobj) ? g_pkg.obj[o].name : "<undefined>"); }
BI(room_get_name) { int r = AI(argc, argv, 0); return v_str((r >= 0 && r < g_pkg.nroom) ? g_pkg.room[r].name : "<undefined>"); }
BI(room_goto) { game_goto_room(AI(argc, argv, 0)); return v_undef(); }
BI(room_restart) { UNUSED_ARGS; game_goto_room(g_game.room); return v_undef(); }
BI(asset_get_index) {
    const char* n = AS(argc, argv, 0);
    char buf[256];
    int i;
    if ((i = pkg_find_object(n)) >= 0) R_REAL(i);
    if ((i = pkg_find_sprite(n)) >= 0) R_REAL(i);
    if ((i = pkg_find_room(n)) >= 0) R_REAL(i);
    for (i = 0; i < g_pkg.nscript; i++) if (strcmp(g_pkg.script[i].name, n) == 0) R_REAL(i);
    snprintf(buf, sizeof buf, "gml_Script_%s", n);
    for (i = 0; i < g_pkg.nscript; i++) if (strcmp(g_pkg.script[i].name, buf) == 0) R_REAL(i);
    R_REAL(-1);
}

/* ---- sprites ---- */
static const SpriteDef* spr(int argc, Value* argv) { int s = AI(argc, argv, 0); return (s >= 0 && s < g_pkg.nsprite) ? &g_pkg.sprite[s] : NULL; }
BI(sprite_exists) { R_BOOL(spr(argc, argv) != NULL); }
BI(sprite_get_number) { const SpriteDef* s = spr(argc, argv); R_REAL(s ? s->frame_count : 0); }
BI(sprite_get_width) { const SpriteDef* s = spr(argc, argv); R_REAL(s ? s->w : 0); }
BI(sprite_get_height) { const SpriteDef* s = spr(argc, argv); R_REAL(s ? s->h : 0); }
BI(sprite_get_xoffset) { const SpriteDef* s = spr(argc, argv); R_REAL(s ? s->ox : 0); }
BI(sprite_get_yoffset) { const SpriteDef* s = spr(argc, argv); R_REAL(s ? s->oy : 0); }
BI(sprite_get_bbox_top) { const SpriteDef* s = spr(argc, argv); R_REAL(s ? s->mt : 0); }
BI(sprite_get_bbox_bottom) { const SpriteDef* s = spr(argc, argv); R_REAL(s ? s->mb : 0); }
BI(sprite_get_name) { const SpriteDef* s = spr(argc, argv); return v_str(s ? s->name : "<undefined>"); }
BI(sprite_get_speed) { const SpriteDef* s = spr(argc, argv); R_REAL(s ? s->speed : 0); }

const BuiltinEntry bi_instance_tab[] = {
    REG(place_meeting), REG(instance_place), REG(instance_place_list), REG(position_meeting),
    REG(collision_line), REG(collision_line_list), REG(collision_rectangle), REG(instance_nearest), REG(instance_furthest),
    REG(distance_to_object), REG(distance_to_point), REG(move_towards_point), REG(move_snap),
    REG(instance_exists), REG(instance_number), REG(instance_find), REG(instance_destroy),
    REG(instance_create_depth), REG(instance_create_layer),
    REG(instance_activate_object), REG(instance_deactivate_object), REG(instance_activate_all),
    REG(instance_deactivate_all),
    REG(object_get_parent), REG(object_get_name), REG(room_get_name), REG(room_goto), REG(room_restart),
    REG(asset_get_index),
    REG(sprite_exists), REG(sprite_get_number), REG(sprite_get_width), REG(sprite_get_height),
    REG(sprite_get_xoffset), REG(sprite_get_yoffset), REG(sprite_get_bbox_top), REG(sprite_get_bbox_bottom),
    REG(sprite_get_name), REG(sprite_get_speed),
    { NULL, NULL }
};
