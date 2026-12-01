/* SPDX-License-Identifier: GPL-3.0-or-later
 * Funções internas do compilador (@@...@@), métodos, eventos, variáveis e tipos. */
#include "bi.h"
#include "../platform/platform.h"
#include <math.h>

/* Converte o primeiro argumento de method() no self a ser preso. */
static Value bind_target(Value t) {
    if (t.t == VT_UNDEF || t.t == VT_PTR) return v_undef();
    if (t.t == VT_STRUCT) return v_copy(t);
    if (v_is_number(t)) {
        int64_t n = v_to_int64(t);
        switch (n) {
        case -1: return vm_obj_value(vm_self());
        case -2: return vm_obj_value(vm_other());
        case -5: case -6: return v_undef();
        case -16: return v_struct(vm_statics(g_frame ? g_frame->code : 0));
        }
        return v_real((double)n);
    }
    return v_undef();
}

BI(method) {
    Value fn = AV(argc, argv, 1);
    Value self = bind_target(AV(argc, argv, 0));
    Value r;
    if (fn.t == VT_METHOD) r = v_method(method_new(fn.u.m->code, fn.u.m->builtin, fn.u.m->fun, self));
    else if (v_is_number(fn)) {
        int idx = v_to_int(fn);
        int code = (idx >= 0 && idx < g_pkg.nscript) ? g_pkg.script[idx].code : -1;
        r = v_method(method_new(code, -1, -1, self));
    } else r = v_undef();
    v_decref(self);
    return r;
}

BI(NewGMLArray) {
    GMArray* a = arr_new(argc);
    int i;
    for (i = 0; i < argc; i++) arr_set(a, i, v_copy(argv[i]));
    return v_arr(a);
}

BI(NewGMLObject) {
    GMObj* s = obj_new_struct();
    Value ctor = AV(argc, argv, 0), r;
    if (ctor.t == VT_METHOD && ctor.u.m->code >= 0) {
        s->ctor = ctor.u.m->code;
        s->statics = vm_statics(ctor.u.m->code);
        r = vm_run(ctor.u.m->code, s, vm_self(), argc - 1, argv + 1);
        v_decref(r);
    }
    return v_struct(s);
}

BI(This) { UNUSED_ARGS; return vm_obj_value(vm_self()); }
BI(Other) { UNUSED_ARGS; return vm_obj_value(vm_other()); }
BI(NullObject) { UNUSED_ARGS; return v_undef(); }
BI(Global) { UNUSED_ARGS; return v_struct(g_global); }

BI(CopyStatic) {
    Value p = AV(argc, argv, 0);
    if (g_frame && p.t == VT_METHOD && p.u.m->code >= 0) vm_statics(g_frame->code)->statics = vm_statics(p.u.m->code);
    return v_undef();
}

BI(event_inherited) {
    Instance* self = vm_self_inst();
    int parent, owner = -1, code;
    UNUSED_ARGS;
    if (!self || !g_frame || g_frame->ev_obj < 0) return v_undef();
    parent = g_pkg.obj[g_frame->ev_obj].parent;
    if (parent < 0) return v_undef();
    code = event_find(parent, g_frame->ev_type, g_frame->ev_sub, &owner);
    if (code >= 0) {
        Value r = vm_run_event(code, self, obj_as_inst(vm_other()), owner, g_frame->ev_type, g_frame->ev_sub);
        v_decref(r);
    }
    return v_undef();
}

BI(event_perform) {
    Instance* self = vm_self_inst();
    if (self) event_run(self, obj_as_inst(vm_other()), AI(argc, argv, 0), (uint32_t)AI(argc, argv, 1));
    return v_undef();
}
BI(event_user) {
    Instance* self = vm_self_inst();
    if (self) event_run(self, obj_as_inst(vm_other()), EV_OTHER, (uint32_t)(OTHER_USER0 + AI(argc, argv, 0)));
    return v_undef();
}

BI(script_execute) {
    if (argc < 1) return v_undef();
    return vm_call_value(argv[0], vm_self(), vm_other(), argc - 1, argv + 1);
}
BI(method_get_self) {
    Value m = AV(argc, argv, 0);
    if (m.t == VT_METHOD) return v_copy(m.u.m->self);
    return v_undef();
}
BI(method_get_index) {
    Value m = AV(argc, argv, 0);
    if (m.t == VT_METHOD) return v_method(method_new(m.u.m->code, m.u.m->builtin, m.u.m->fun, v_undef()));
    return v_undef();
}
BI(is_method) { R_BOOL(AV(argc, argv, 0).t == VT_METHOD); }
BI(is_callable) { Value v = AV(argc, argv, 0); R_BOOL(v.t == VT_METHOD || v_is_number(v)); }
BI(is_undefined) { R_BOOL(AV(argc, argv, 0).t == VT_UNDEF); }
BI(is_array) { R_BOOL(AV(argc, argv, 0).t == VT_ARRAY); }
BI(is_string) { R_BOOL(AV(argc, argv, 0).t == VT_STRING); }
BI(is_real) { Value v = AV(argc, argv, 0); R_BOOL(v.t == VT_REAL || v.t == VT_INT32); }
BI(is_numeric) { R_BOOL(v_is_number(AV(argc, argv, 0))); }
BI(is_struct) { Value v = AV(argc, argv, 0); R_BOOL(v.t == VT_STRUCT && v.u.o->kind != OBJ_INSTANCE); }
BI(is_bool) { R_BOOL(AV(argc, argv, 0).t == VT_BOOL); }
BI(is_ptr) { R_BOOL(AV(argc, argv, 0).t == VT_PTR); }
BI(typeof) { return v_str(v_type_name(AV(argc, argv, 0))); }
BI(instanceof) {
    Value v = AV(argc, argv, 0);
    const char* n;
    if (v.t != VT_STRUCT || v.u.o->ctor < 0) return v_str("struct");
    n = g_pkg.code[v.u.o->ctor].name;
    if (strncmp(n, "gml_Script_", 11) == 0) n += 11;
    return v_str(n);
}

/* ---- variáveis por nome ---- */
static GMObj* obj_of(Value v) {
    if (v.t == VT_STRUCT) return v.u.o;
    {
        Instance* in = bi_target_inst(v);
        return in ? &in->base : NULL;
    }
}

BI(variable_global_exists) { R_BOOL(vm_map_find(&g_global->vars, names_intern(AS(argc, argv, 0))) != NULL); }
BI(variable_global_get) { return obj_get_var(g_global, names_intern(AS(argc, argv, 0))); }
BI(variable_global_set) { obj_set_var(g_global, names_intern(AS(argc, argv, 0)), AV(argc, argv, 1)); return v_undef(); }

static Value inst_get_by_name(GMObj* o, const char* name) {
    int bv = bv_lookup(name);
    if (bv >= 0 && o->kind == OBJ_INSTANCE) return bv_get((Instance*)o, bv, -1);
    return obj_get_var(o, names_intern(name));
}
static void inst_set_by_name(GMObj* o, const char* name, Value v) {
    int bv = bv_lookup(name);
    if (bv >= 0 && o->kind == OBJ_INSTANCE) { bv_set((Instance*)o, bv, -1, v); return; }
    obj_set_var(o, names_intern(name), v);
}

BI(variable_instance_get) { GMObj* o = obj_of(AV(argc, argv, 0)); return o ? inst_get_by_name(o, AS(argc, argv, 1)) : v_undef(); }
BI(variable_instance_set) { GMObj* o = obj_of(AV(argc, argv, 0)); if (o) inst_set_by_name(o, AS(argc, argv, 1), AV(argc, argv, 2)); return v_undef(); }
BI(variable_instance_exists) {
    GMObj* o = obj_of(AV(argc, argv, 0));
    const char* n = AS(argc, argv, 1);
    if (!o) R_BOOL(0);
    if (o->kind == OBJ_INSTANCE && bv_lookup(n) >= 0) R_BOOL(1);
    R_BOOL(vm_map_find(&o->vars, names_intern(n)) != NULL);
}
BI(variable_struct_get) { GMObj* o = obj_of(AV(argc, argv, 0)); return o ? obj_get_var(o, names_intern(AS(argc, argv, 1))) : v_undef(); }
BI(variable_struct_set) { GMObj* o = obj_of(AV(argc, argv, 0)); if (o) obj_set_var(o, names_intern(AS(argc, argv, 1)), AV(argc, argv, 2)); return v_undef(); }
BI(variable_struct_exists) {
    GMObj* o = obj_of(AV(argc, argv, 0));
    R_BOOL(o && vm_map_find(&o->vars, names_intern(AS(argc, argv, 1))) != NULL);
}
BI(variable_struct_remove) { GMObj* o = obj_of(AV(argc, argv, 0)); if (o) vm_map_remove(&o->vars, names_intern(AS(argc, argv, 1))); return v_undef(); }
BI(variable_struct_get_names) {
    GMObj* o = obj_of(AV(argc, argv, 0));
    GMArray* a = arr_new(0);
    uint32_t i;
    int n = 0;
    if (o) for (i = 0; i < o->vars.cap; i++) if (o->vars.keys[i] >= 0) arr_set(a, n++, v_str(names_get(o->vars.keys[i])));
    return v_arr(a);
}
BI(variable_struct_names_count) {
    GMObj* o = obj_of(AV(argc, argv, 0));
    uint32_t i; int n = 0;
    if (o) for (i = 0; i < o->vars.cap; i++) if (o->vars.keys[i] >= 0) n++;
    R_REAL(n);
}

/* ---- jogo / debug ---- */
/* o jogo imprime a mesma mensagem todo frame ("1"): repetições seguidas viram um resumo */
BI(show_debug_message) {
    static char last[256];
    static int reps;
    const char* m = AS(argc, argv, 0);
    if (!strncmp(m, last, sizeof last - 1) && strlen(m) < sizeof last - 1) {
        if (++reps == 3) pt_log("[jogo] (repetindo \"%s\"...)", last);
        return v_undef();
    }
    if (reps >= 3) pt_log("[jogo] (repetida %d vezes)", reps);
    reps = 0;
    snprintf(last, sizeof last, "%s", m);
    pt_log("[jogo] %s", m);
    return v_undef();
}
BI(show_debug_overlay) { UNUSED_ARGS; return v_undef(); }
BI(get_timer) { UNUSED_ARGS; R_REAL((double)plat_time_us()); }
BI(game_end) { UNUSED_ARGS; g_game.quit = 1; return v_undef(); }
BI(game_restart) { UNUSED_ARGS; pt_log_once("restart", "game_restart ainda não implementado"); return v_undef(); }
BI(game_set_speed) { if (AI(argc, argv, 1) == 0) g_game.room_speed = AR(argc, argv, 0); return v_undef(); }
BI(parameter_count) { UNUSED_ARGS; R_REAL(0); }
BI(parameter_string) { UNUSED_ARGS; return v_str(""); }
BI(os_get_language) { UNUSED_ARGS; return v_str("en"); }
BI(os_get_region) { UNUSED_ARGS; return v_str("US"); }

const BuiltinEntry bi_core_tab[] = {
    REG(method), REGN("@@NewGMLArray@@", NewGMLArray), REGN("@@NewGMLObject@@", NewGMLObject),
    REGN("@@This@@", This), REGN("@@Other@@", Other), REGN("@@NullObject@@", NullObject),
    REGN("@@Global@@", Global), REGN("@@CopyStatic@@", CopyStatic),
    REG(event_inherited), REG(event_perform), REG(event_user), REG(script_execute),
    REG(method_get_self), REG(method_get_index), REG(is_method), REG(is_callable),
    REG(is_undefined), REG(is_array), REG(is_string), REG(is_real), REG(is_numeric), REG(is_struct),
    REG(is_bool), REG(is_ptr), REG(typeof), REG(instanceof),
    REG(variable_global_exists), REG(variable_global_get), REG(variable_global_set),
    REG(variable_instance_get), REG(variable_instance_set), REG(variable_instance_exists),
    REG(variable_struct_get), REG(variable_struct_set), REG(variable_struct_exists), REG(variable_struct_remove),
    REG(variable_struct_get_names), REG(variable_struct_names_count),
    REG(show_debug_message), REG(show_debug_overlay), REG(get_timer), REG(game_end), REG(game_restart),
    REG(game_set_speed), REG(parameter_count), REG(parameter_string), REG(os_get_language), REG(os_get_region),
    { NULL, NULL }
};
