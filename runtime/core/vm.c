/* SPDX-License-Identifier: GPL-3.0-or-later
 * Interpretador do bytecode v17. Semântica documentada em docs/bytecode17.md. */
#include "vm.h"
#include "pkg.h"
#include "be.h"
#include "names.h"
#include "game.h"
#include <math.h>

#define STACK_MAX (1 << 16)
#define GM_EPSILON 0.00001
#define FUNCREF_FLAG 0x8000u

enum { T_D = 0, T_F = 1, T_I = 2, T_L = 3, T_B = 4, T_V = 5, T_S = 6, T_INST = 7, T_E = 0xF };

static Value g_stk[STACK_MAX];
static uint8_t g_ssz[STACK_MAX];
static int g_sp;

Frame* g_frame;
int32_t g_array_owner;
static GMObj** g_statics;
static uint8_t* g_static_done;
static int g_depth;
static const char* g_trace_fn = (const char*)1;  /* inicializado no 1º uso */

PT_INLINE int tsize(int t) {
    switch (t) {
    case T_D: case T_L: return 8;
    case T_V: case T_S: return 16;
    default: return 4;
    }
}

PT_INLINE void push(Value v, int size) {
    if (g_sp >= STACK_MAX) pt_fatal("VM stack overflow");
    g_stk[g_sp] = v; g_ssz[g_sp] = (uint8_t)size; g_sp++;
}
PT_INLINE Value pop(void) {
    if (g_sp <= 0) { pt_log_once("vm-underflow", "VM: pilha vazia (underflow)"); return v_undef(); }
    return g_stk[--g_sp];
}

/* Desempilha um alvo; o marcador -9 indica que o alvo real está logo abaixo. */
static Value pop_target(void) {
    Value v = pop();
    if (v.t == VT_INT32 && v.u.i == -9) v = pop();
    return v;
}

static void vm_error(const char* what) {
    char key[160];
    const char* code = g_frame ? g_pkg.code[g_frame->code].name : "?";
    snprintf(key, sizeof key, "%s|%s", code, what);
    pt_log_once(key, "ERRO GML em %s: %s", code, what);
}

GMObj* vm_self(void) { return g_frame ? g_frame->self : g_global; }
GMObj* vm_other(void) { return g_frame ? g_frame->other : g_global; }
Instance* vm_self_inst(void) { return obj_as_inst(vm_self()); }

static GMObj* statics_of(int code) {
    if (!g_statics) {
        g_statics = (GMObj**)pt_calloc((size_t)g_pkg.ncode, sizeof(GMObj*));
        g_static_done = (uint8_t*)pt_calloc((size_t)g_pkg.ncode, 1);
    }
    if (!g_statics[code]) { g_statics[code] = obj_new_struct(); g_statics[code]->rc = 1 << 30; g_statics[code]->is_static = 1; }
    return g_statics[code];
}

GMObj* vm_statics(int code) { return statics_of(code); }

Value vm_obj_value(GMObj* o) {
    if (!o) return v_undef();
    if (o->kind == OBJ_INSTANCE) return v_real((double)((Instance*)o)->id);
    return v_copy(v_struct(o));
}

/* ======================================================================= alvos */
enum { TG_NONE, TG_OBJ, TG_LOCAL, TG_ARG, TG_OBJECT, TG_ALL, TG_BUILTIN };
typedef struct { int kind; GMObj* o; int obj; } Tgt;

static Tgt tgt_num(int64_t n) {
    Tgt t; t.kind = TG_NONE; t.o = NULL; t.obj = -1;
    switch (n) {
    case -1: t.kind = TG_OBJ; t.o = vm_self(); return t;
    case -2: t.kind = TG_OBJ; t.o = vm_other(); return t;
    case -3: t.kind = TG_ALL; return t;
    case -4: return t;
    case -5: t.kind = TG_OBJ; t.o = g_global; return t;
    case -6: t.kind = TG_BUILTIN; return t;   /* resolvido por variável: self e depois global */
    case -7: t.kind = TG_LOCAL; return t;
    case -15: t.kind = TG_ARG; return t;
    case -16: t.kind = TG_OBJ; t.o = statics_of(g_frame ? g_frame->code : 0); return t;
    default: break;
    }
    if (n >= FIRST_INSTANCE_ID) {
        Instance* in = inst_find((int32_t)n);
        if (in) { t.kind = TG_OBJ; t.o = &in->base; }
        return t;
    }
    if (n >= 0 && n < g_pkg.nobj) { t.kind = TG_OBJECT; t.obj = (int)n; }
    return t;
}

static Tgt tgt_val(Value v) {
    Tgt t;
    if (v.t == VT_STRUCT) { t.kind = TG_OBJ; t.o = v.u.o; t.obj = -1; return t; }
    if (v_is_number(v)) return tgt_num(v_to_int64(v));
    t.kind = TG_NONE; t.o = NULL; t.obj = -1;
    return t;
}

/* Lista de alvos para with / escrita em objeto. */
static int targets_of(Tgt t, GMObj*** list, GMObj** buf, int cap) {
    int i, n = 0, nL;
    Instance** L;
    *list = buf;
    if (t.kind == TG_OBJ) { buf[0] = t.o; return t.o ? 1 : 0; }
    if (t.kind != TG_OBJECT && t.kind != TG_ALL) return 0;
    if (t.kind == TG_OBJECT && obj_live(t.obj) == 0) return 0;
    nL = inst_candidates(t.kind == TG_OBJECT ? t.obj : -3, &L);
    for (i = 0; i < nL; i++) {
        Instance* in = L[i];
        if (in->destroyed || !in->active) continue;
        if (t.kind == TG_OBJECT && !obj_is_a(in->obj, t.obj)) continue;
        if (n == cap) {
            GMObj** nl = (GMObj**)pt_malloc(sizeof(GMObj*) * (size_t)cap * 2);
            memcpy(nl, *list, sizeof(GMObj*) * (size_t)n);
            if (*list != buf) free(*list);
            *list = nl; cap *= 2;
        }
        (*list)[n++] = &in->base;
    }
    return n;
}

int vm_resolve_targets(Value target, GMObj** out, int cap) {
    GMObj* buf[64];
    GMObj** list;
    int n = targets_of(tgt_val(target), &list, buf, 64), i;
    for (i = 0; i < n && i < cap; i++) out[i] = list[i];
    if (list != buf) free(list);
    return n < cap ? n : cap;
}

/* ================================================================ variáveis */
static Value* obj_find_var(GMObj* o, int slot) {
    Value* v = vm_map_find(&o->vars, slot);
    GMObj* s = o->statics;
    int guard = 0;
    while (!v && s && guard++ < 32) { v = vm_map_find(&s->vars, slot); s = s->statics; }
    return v;
}

Value obj_get_var(GMObj* o, int slot) {
    Value* v = obj_find_var(o, slot);
    return v ? v_copy(*v) : v_undef();
}

void obj_set_var(GMObj* o, int slot, Value v) {
    v_assign(vm_map_slot(&o->vars, slot), v);
}

static Value arg_get(int i) {
    if (!g_frame || i < 0 || i >= g_frame->argc) return v_undef();
    return v_copy(g_frame->args[i]);
}
static void arg_set(int i, Value v) {
    if (!g_frame || i < 0) return;
    if (i >= g_frame->argc) {
        int k;
        if (g_frame->args_inl) {   /* sai do buffer do frame para a heap */
            Value* n = (Value*)pt_malloc(sizeof(Value) * (size_t)(i + 1));
            if (g_frame->argc) memcpy(n, g_frame->args, sizeof(Value) * (size_t)g_frame->argc);
            g_frame->args = n;
            g_frame->args_inl = 0;
        } else g_frame->args = (Value*)pt_realloc(g_frame->args, sizeof(Value) * (size_t)(i + 1));
        for (k = g_frame->argc; k <= i; k++) g_frame->args[k] = v_undef();
        g_frame->argc = i + 1;
    }
    v_assign(&g_frame->args[i], v);
}

/* Built-ins que dependem do frame (argument*). Retorna 1 se tratou. */
static int frame_builtin_get(int bv, int idx, Value* out) {
    if (bv >= BV_ARGUMENT0 && bv <= BV_ARGUMENT15) {
        Value a = arg_get(bv - BV_ARGUMENT0);
        if (idx >= 0) {   /* argumentN[i]: elemento do array passado no argumento */
            *out = a.t == VT_ARRAY ? arr_get(a.u.a, idx) : v_undef();
            v_decref(a);
        } else *out = a;
        return 1;
    }
    if (bv == BV_ARGUMENT) {
        if (idx >= 0) { *out = arg_get(idx); return 1; }
        {
            GMArray* a = arr_new(g_frame ? g_frame->argc : 0); int i;
            for (i = 0; g_frame && i < g_frame->argc; i++) arr_set(a, i, v_copy(g_frame->args[i]));
            *out = v_arr(a);
        }
        return 1;
    }
    if (bv == BV_ARGUMENT_COUNT) { *out = v_real(g_frame ? g_frame->argc : 0); return 1; }
    return 0;
}

static Value read_from_obj(GMObj* o, const VarDef* vd, int idx) {
    Value r;
    if (vd->builtin >= 0 && o->kind == OBJ_INSTANCE) return bv_get((Instance*)o, vd->builtin, idx);
    {
        Value* v = obj_find_var(o, vd->slot);
        if (!v) {
            char msg[160];
            snprintf(msg, sizeof msg, "variável não definida: %s", vd->name);
            vm_error(msg);
            return v_undef();
        }
        if (idx < 0) return v_copy(*v);
        if (v->t != VT_ARRAY) {
            char msg[160];
            snprintf(msg, sizeof msg, "%s não é array (%s)", vd->name, v_type_name(*v));
            vm_error(msg);
            return v_undef();
        }
        r = arr_get(v->u.a, idx);
        return r;
    }
}

/* Instância -6 ("builtin") com variável comum: é o que o compilador do GM 2.3 gera para
 * chamar foo() quando foo é variável. Procura no self e, se não existir, no global. */
static Tgt builtin_scope(const VarDef* vd) {
    Tgt t;
    GMObj* self = vm_self();
    t.kind = TG_OBJ; t.obj = -1;
    if (vd->builtin >= 0)   /* variável built-in: de instância vai no self (se for instância) */
        t.o = (!bv_is_global(vd->builtin) && self && self->kind == OBJ_INSTANCE) ? self : g_global;
    else
        t.o = (self && obj_find_var(self, vd->slot)) ? self : g_global;
    return t;
}

static Value read_var(Tgt t, const VarDef* vd, int idx) {
    Value r;
    if (t.kind == TG_BUILTIN) t = builtin_scope(vd);
    if (vd->builtin >= 0 && t.kind != TG_OBJ) {
        /* built-ins: só precisam de alvo se forem de instância */
    }
    if (vd->builtin >= 0 && (t.kind != TG_OBJ || t.o->kind != OBJ_STRUCT)) {
        if (frame_builtin_get(vd->builtin, idx, &r)) return r;
        if (bv_is_global(vd->builtin)) return bv_get(vm_self_inst(), vd->builtin, idx);
    }
    switch (t.kind) {
    case TG_LOCAL: {
        Value* v = g_frame ? vm_map_find(&g_frame->locals, vd->var_id) : NULL;
        if (!v) { vm_error("local não definida"); return v_undef(); }
        if (idx < 0) return v_copy(*v);
        if (v->t != VT_ARRAY) { vm_error("local não é array"); return v_undef(); }
        return arr_get(v->u.a, idx);
    }
    case TG_ARG:
        return arg_get(idx >= 0 ? idx : 0);
    case TG_OBJ:
        return read_from_obj(t.o, vd, idx);
    case TG_OBJECT: case TG_ALL: {
        int i, nL;
        Instance** L;
        nL = inst_candidates(t.kind == TG_OBJECT ? t.obj : -3, &L);
        for (i = 0; i < nL; i++) {
            Instance* in = L[i];
            if (in->destroyed || !in->active) continue;
            if (t.kind == TG_OBJECT && !obj_is_a(in->obj, t.obj)) continue;
            return read_from_obj(&in->base, vd, idx);
        }
        {
            char msg[160];
            snprintf(msg, sizeof msg, "leitura de %s.%s sem instâncias",
                     t.kind == TG_OBJECT ? g_pkg.obj[t.obj].name : "all", vd->name);
            vm_error(msg);
        }
        return v_undef();
    }
    default: {
        char msg[160];
        snprintf(msg, sizeof msg, "leitura de %s em alvo inexistente", vd->name);
        vm_error(msg);
        return v_undef();
    }
    }
}

/* Escrita num array guardado em *slot, com copy-on-write (setowner). */
static void array_write(Value* slot, int idx, Value val) {
    if (slot->t != VT_ARRAY) {
        GMArray* a = arr_new(idx + 1);
        a->owner = g_array_owner;
        v_decref(*slot);
        *slot = v_arr(a);
    } else if (slot->u.a->owner != g_array_owner) {
        GMArray* c = arr_copy(slot->u.a);
        c->owner = g_array_owner;
        v_decref(*slot);
        *slot = v_arr(c);
    }
    arr_set(slot->u.a, idx, val);
}

static void write_to_obj(GMObj* o, const VarDef* vd, int idx, Value val) {
    if (vd->builtin >= 0 && o->kind == OBJ_INSTANCE) {
        bv_set((Instance*)o, vd->builtin, idx, val);
        v_decref(val);
        return;
    }
    if (idx < 0) { Value* s = vm_map_slot(&o->vars, vd->slot); v_decref(*s); *s = val; }
    else array_write(vm_map_slot(&o->vars, vd->slot), idx, val);
}

/* Assume a referência de val. */
static void write_var(Tgt t, const VarDef* vd, int idx, Value val) {
    if (t.kind == TG_BUILTIN) t = builtin_scope(vd);
    if (vd->builtin >= 0 && (t.kind != TG_OBJ || t.o->kind != OBJ_STRUCT)) {
        int bv = vd->builtin;
        if (bv >= BV_ARGUMENT0 && bv <= BV_ARGUMENT15) { arg_set(bv - BV_ARGUMENT0, val); v_decref(val); return; }
        if (bv == BV_ARGUMENT && idx >= 0) { arg_set(idx, val); v_decref(val); return; }
        if (bv_is_global(bv)) { bv_set(vm_self_inst(), bv, idx, val); v_decref(val); return; }
    }
    switch (t.kind) {
    case TG_LOCAL:
        if (!g_frame) { v_decref(val); return; }
        if (idx < 0) { Value* s = vm_map_slot(&g_frame->locals, vd->var_id); v_decref(*s); *s = val; }
        else array_write(vm_map_slot(&g_frame->locals, vd->var_id), idx, val);
        return;
    case TG_ARG:
        arg_set(idx >= 0 ? idx : 0, val); v_decref(val);
        return;
    case TG_OBJ:
        write_to_obj(t.o, vd, idx, val);
        return;
    case TG_OBJECT: case TG_ALL: {
        GMObj* buf[64]; GMObj** list; int n = targets_of(t, &list, buf, 64), i;
        if (n == 0) vm_error("escrita em objeto sem instâncias");
        for (i = 0; i < n; i++) write_to_obj(list[i], vd, idx, v_copy(val));
        if (list != buf) free(list);
        v_decref(val);
        return;
    }
    default: {
        char msg[160];
        snprintf(msg, sizeof msg, "escrita de %s em alvo inexistente", vd->name);
        vm_error(msg);
        v_decref(val);
    }
    }
}

/* [arraypopaf]: devolve (com ref) o sub-array var[idx], criando o que faltar. */
static Value array_ref_for_write(Tgt t, const VarDef* vd, int idx) {
    Value* slot = NULL;
    Value* sub;
    if (t.kind == TG_BUILTIN) t = builtin_scope(vd);
    if (t.kind == TG_LOCAL && g_frame) slot = vm_map_slot(&g_frame->locals, vd->var_id);
    else if (t.kind == TG_OBJ && !(vd->builtin >= 0 && t.o->kind == OBJ_INSTANCE)) slot = vm_map_slot(&t.o->vars, vd->slot);
    else if (t.kind == TG_OBJECT || t.kind == TG_ALL) {
        GMObj* buf[4]; GMObj** list; int n = targets_of(t, &list, buf, 4);
        if (n > 0) slot = vm_map_slot(&list[0]->vars, vd->slot);
        if (list != buf) free(list);
    }
    if (!slot) { vm_error("arraypopaf em alvo inválido"); return v_arr(arr_new(0)); }
    if (slot->t != VT_ARRAY) { v_decref(*slot); *slot = v_arr(arr_new(idx + 1)); slot->u.a->owner = g_array_owner; }
    else if (slot->u.a->owner != g_array_owner) {
        GMArray* c = arr_copy(slot->u.a); c->owner = g_array_owner; v_decref(*slot); *slot = v_arr(c);
    }
    if (idx >= slot->u.a->len || slot->u.a->d[idx].t != VT_ARRAY) {
        GMArray* na = arr_new(4); na->owner = g_array_owner;
        arr_set(slot->u.a, idx, v_arr(na));
    }
    sub = &slot->u.a->d[idx];
    if (sub->u.a->owner != g_array_owner && sub->u.a->rc > 1) {
        GMArray* c = arr_copy(sub->u.a); c->owner = g_array_owner; v_decref(*sub); *sub = v_arr(c);
    }
    return v_copy(*sub);
}

/* ================================================================ aritmética */
static int cmp_values(Value a, Value b, int kind) {
    int c;  /* -1, 0, 1; 2 = incomparável */
    if (v_is_number(a) && v_is_number(b)) {
        if (a.t == VT_INT64 && b.t == VT_INT64) c = a.u.l < b.u.l ? -1 : (a.u.l > b.u.l ? 1 : 0);
        else {
            double x = v_to_real(a), y = v_to_real(b);
            if (fabs(x - y) <= GM_EPSILON) c = 0; else c = x < y ? -1 : 1;
        }
    } else if (a.t == VT_STRING && b.t == VT_STRING) {
        c = strcmp(a.u.s->s, b.u.s->s); c = c < 0 ? -1 : (c > 0 ? 1 : 0);
    } else if (a.t == VT_UNDEF || b.t == VT_UNDEF) {
        c = (a.t == b.t) ? 0 : 2;
    } else if (a.t == b.t && (a.t == VT_ARRAY || a.t == VT_STRUCT || a.t == VT_PTR)) {
        c = a.u.p == b.u.p ? 0 : 2;
    } else if (a.t == VT_METHOD && b.t == VT_METHOD) {
        c = (a.u.m->code == b.u.m->code && a.u.m->builtin == b.u.m->builtin) ? 0 : 2;
    } else if (a.t == VT_PTR || b.t == VT_PTR) {
        c = (v_to_real(a) == v_to_real(b)) ? 0 : 2;
    } else c = 2;
    switch (kind) {
    case 1: return c == -1;
    case 2: return c == -1 || c == 0;
    case 3: return c == 0;
    case 4: return c != 0;
    case 5: return c == 1 || c == 0;
    case 6: return c == 1;
    }
    return 0;
}

static Value num_result(Value a, Value b, double r, int64_t l, int use_int) {
    if (use_int && (a.t == VT_INT64 || b.t == VT_INT64)) return v_int64(l);
    return v_real(r);
}

static Value binop(int op, int t1, int t2, Value a, Value b) {
    Value r;
    int ints = (a.t == VT_INT64 || b.t == VT_INT64) && a.t != VT_REAL && b.t != VT_REAL;
    switch (op) {
    case 0x0C: /* add */
        if (a.t == VT_STRING || b.t == VT_STRING) {
            GMString* x = v_to_gms(a); GMString* y = v_to_gms(b);
            GMString* s = gms_new("", 0);
            free(s);
            s = (GMString*)pt_malloc(sizeof(GMString) + (size_t)(x->len + y->len));
            s->rc = 1; s->len = x->len + y->len; s->ascii = 0;
            memcpy(s->s, x->s, (size_t)x->len);
            memcpy(s->s + x->len, y->s, (size_t)y->len + 1);
            if (a.t != VT_STRING || b.t != VT_STRING) vm_error("soma de string com não-string");
            v_decref(v_str_take(x)); v_decref(v_str_take(y));
            return v_str_take(s);
        }
        return num_result(a, b, v_to_real(a) + v_to_real(b), v_to_int64(a) + v_to_int64(b), ints);
    case 0x0D: return num_result(a, b, v_to_real(a) - v_to_real(b), v_to_int64(a) - v_to_int64(b), ints);
    case 0x08:
        if (a.t == VT_STRING && v_is_number(b)) {
            int n = v_to_int(b), i; GMString* s;
            if (n < 0) n = 0;
            s = gms_new("", 0); free(s);
            s = (GMString*)pt_malloc(sizeof(GMString) + (size_t)a.u.s->len * (size_t)n);
            s->rc = 1; s->len = a.u.s->len * n; s->ascii = 0;
            for (i = 0; i < n; i++) memcpy(s->s + i * a.u.s->len, a.u.s->s, (size_t)a.u.s->len);
            s->s[s->len] = 0;
            return v_str_take(s);
        }
        return num_result(a, b, v_to_real(a) * v_to_real(b), v_to_int64(a) * v_to_int64(b), ints);
    case 0x09: {
        double d = v_to_real(b);
        if (d == 0) { vm_error("divisão por zero"); return v_real(0); }
        return v_real(v_to_real(a) / d);
    }
    case 0x0A: { /* div (inteira, trunca) */
        double d = v_to_real(b);
        if (d == 0) { vm_error("div por zero"); return v_real(0); }
        if (ints) { int64_t y = v_to_int64(b); return y ? v_int64(v_to_int64(a) / y) : v_int64(0); }
        r = v_real(trunc(v_to_real(a) / d));
        return r;
    }
    case 0x0B: { /* mod */
        double d = v_to_real(b);
        if (d == 0) { vm_error("mod por zero"); return v_real(0); }
        if (ints) { int64_t y = v_to_int64(b); return y ? v_int64(v_to_int64(a) % y) : v_int64(0); }
        return v_real(fmod(v_to_real(a), d));
    }
    case 0x0E: case 0x0F: case 0x10: {
        if (t1 == T_B && t2 == T_B) {
            int x = v_to_bool(a), y = v_to_bool(b);
            return v_bool(op == 0x0E ? (x && y) : op == 0x0F ? (x || y) : (x != y));
        } else {
            int64_t x = v_to_int64(a), y = v_to_int64(b), z = op == 0x0E ? (x & y) : op == 0x0F ? (x | y) : (x ^ y);
            return num_result(a, b, (double)z, z, 1);
        }
    }
    case 0x13: { int64_t z = v_to_int64(a) << (v_to_int64(b) & 63); return num_result(a, b, (double)z, z, 1); }
    case 0x14: { int64_t z = v_to_int64(a) >> (v_to_int64(b) & 63); return num_result(a, b, (double)z, z, 1); }
    }
    (void)t2;
    return v_undef();
}

static Value convert(Value v, int to) {
    Value r;
    switch (to) {
    case T_V:
        if (v.t == VT_INT32) return v_real((double)v.u.i);
        return v;
    case T_B: r = v_bool(v_to_bool(v)); v_decref(v); return r;
    case T_I:
        if (v.t == VT_STRUCT || v.t == VT_ARRAY || v.t == VT_METHOD || v.t == VT_PTR || v.t == VT_STRING || v.t == VT_UNDEF) return v;
        r = v_int(v_to_int(v)); return r;
    case T_D: case T_F:
        if (!v_is_number(v)) return v;
        return v_real(v_to_real(v));
    case T_L:
        if (!v_is_number(v)) return v;
        return v_int64(v_to_int64(v));
    case T_S:
        return v;
    }
    return v;
}

/* Valor guardado numa variável: inteiros de 32 bits viram reais (typeof == "number"). */
PT_INLINE Value store_norm(Value v) {
    if (v.t == VT_INT32) return v_real((double)v.u.i);
    return v;
}

/* ======================================================================= dup */
static void op_dup(int t, int n, int extra) {
    int sz = tsize(t);
    if (extra & 0x80) {
        int top_bytes = n * sz, below_bytes = ((extra >> 3) & 0xF) * sz;
        int a = 0, b = 0, acc = 0, i;
        Value tmpv[64]; uint8_t tmps[64];
        while (acc < top_bytes && a < g_sp) acc += g_ssz[g_sp - 1 - a++];
        if (acc != top_bytes) { vm_error("dup-swap desalinhado (topo)"); return; }
        acc = 0;
        while (acc < below_bytes && a + b < g_sp) acc += g_ssz[g_sp - 1 - a - b++];
        if (acc != below_bytes || a > 64) { vm_error("dup-swap desalinhado (baixo)"); return; }
        /* [... B(b) A(a)] -> [... A(a) B(b)] */
        for (i = 0; i < a; i++) { tmpv[i] = g_stk[g_sp - a + i]; tmps[i] = g_ssz[g_sp - a + i]; }
        memmove(&g_stk[g_sp - a - b + a], &g_stk[g_sp - a - b], sizeof(Value) * (size_t)b);
        memmove(&g_ssz[g_sp - a - b + a], &g_ssz[g_sp - a - b], (size_t)b);
        for (i = 0; i < a; i++) { g_stk[g_sp - a - b + i] = tmpv[i]; g_ssz[g_sp - a - b + i] = tmps[i]; }
        return;
    } else {
        int bytes = (n + 1) * sz, k = 0, acc = 0, i, base;
        if (extra) vm_error("dup com byte extra desconhecido");
        while (acc < bytes && k < g_sp) acc += g_ssz[g_sp - 1 - k++];
        if (acc != bytes) { vm_error("dup desalinhado"); }
        base = g_sp - k;
        for (i = 0; i < k; i++) push(v_copy(g_stk[base + i]), g_ssz[base + i]);
    }
}

/* =============================================================== chamadas */
Value builtin_call(int id, int argc, Value* argv);

/* ------------------------------------------------------------------ perfil leve (PS3)
 * Tempo "self" por código GML e por built-in, medido com o timebase do Cell (mftb, ~80 MHz,
 * sem syscall). vm_prof_report() loga os mais caros e zera. Só no build do PS3. */
#if defined(__PPU__) && defined(PT_PROFILE)   /* make PROFILE=1: na release, medir cada chamada custava CPU */
#define GPROF 1
#define MAX_BI_PROF 1024
static uint64_t* g_gp_self;     /* [ncode + MAX_BI_PROF] */
static uint32_t* g_gp_calls;
static uint64_t g_gp_child;     /* tempo dos filhos do frame atual */
static inline uint64_t gp_tb(void) { uint64_t t; __asm__ volatile("mftb %0" : "=r"(t)); return t; }
static void gp_init(void) {
    if (!g_gp_self) {
        g_gp_self = (uint64_t*)pt_calloc((size_t)g_pkg.ncode + MAX_BI_PROF, sizeof(uint64_t));
        g_gp_calls = (uint32_t*)pt_calloc((size_t)g_pkg.ncode + MAX_BI_PROF, sizeof(uint32_t));
    }
}
#define GP_ENTER uint64_t gp_t0 = (gp_init(), gp_tb()), gp_saved = g_gp_child; g_gp_child = 0
#define GP_LEAVE(slot) do { uint64_t gp_dt = gp_tb() - gp_t0; g_gp_self[slot] += gp_dt - g_gp_child; g_gp_calls[slot]++; \
                            g_gp_child = gp_saved + gp_dt; } while (0)
void vm_prof_report(void) {
    int n = (int)g_pkg.ncode + MAX_BI_PROF, i, k, best[15];
    uint64_t total = 0;
    if (!g_gp_self) return;
    for (i = 0; i < n; i++) total += g_gp_self[i];
    for (k = 0; k < 15; k++) {
        best[k] = -1;
        for (i = 0; i < n; i++) {
            int j, dup = 0;
            for (j = 0; j < k; j++) if (best[j] == i) dup = 1;
            if (!dup && g_gp_self[i] && (best[k] < 0 || g_gp_self[i] > g_gp_self[best[k]])) best[k] = i;
        }
        if (best[k] < 0) break;
        /* timebase do Cell: 79.8 MHz */
        pt_log("  [gml] %5.2f ms/5s %6u chamadas  %s%s", g_gp_self[best[k]] / 79800.0, g_gp_calls[best[k]],
               best[k] < (int)g_pkg.ncode ? "" : "bi:",
               best[k] < (int)g_pkg.ncode ? g_pkg.code[best[k]].name : builtin_name(best[k] - (int)g_pkg.ncode));
    }
    pt_log("  [gml] total medido %.1f ms em 5 s", total / 79800.0);
    memset(g_gp_self, 0, sizeof(uint64_t) * (size_t)n);
    memset(g_gp_calls, 0, sizeof(uint32_t) * (size_t)n);
}
#else
#define GP_ENTER
#define GP_LEAVE(slot)
void vm_prof_report(void) {}
#endif

static Value call_fun(int fun, int argc, Value* args) {
    const FunDef* fd = &g_pkg.fun[fun];
    if (fd->code >= 0) return vm_run(fd->code, vm_self(), vm_other(), argc, args);
    if (fd->builtin >= 0) {
        static const char* trace_bi = (const char*)1;
        Value r;
        if (trace_bi == (const char*)1) trace_bi = getenv("PT_TRACE_BI");
        {
            GP_ENTER;
            r = builtin_call(fd->builtin, argc, args);
            GP_LEAVE((int)g_pkg.ncode + (fd->builtin < MAX_BI_PROF ? fd->builtin : MAX_BI_PROF - 1));
        }
        if (trace_bi && !strcmp(trace_bi, fd->name)) {
            /* PT_TRACE_BI=nome: loga argumentos e retorno de um built-in */
            char buf[400];
            int n = snprintf(buf, sizeof buf, "[bi] %s(", fd->name), i;
            for (i = 0; i < argc && n < 300; i++) {
                GMString* gs = v_to_gms(args[i]);
                n += snprintf(buf + n, sizeof buf - (size_t)n, "%s%s:%.24s", i ? ", " : "", v_type_name(args[i]), gs->s);
                v_decref(v_str_take(gs));
            }
            { GMString* gs = v_to_gms(r); snprintf(buf + n, sizeof buf - (size_t)n, ") -> %s:%.30s", v_type_name(r), gs->s); v_decref(v_str_take(gs)); }
            for (i = 0; buf[i]; i++) if (buf[i] == '\n' || buf[i] == '\r') buf[i] = '|';
            pt_log("%s", buf);
        }
        return r;
    }
    {
        char key[128];
        snprintf(key, sizeof key, "nobi|%s", fd->name);
        pt_log_once(key, "built-in não implementada: %s", fd->name);
    }
    return v_real(0);
}

static GMObj* self_from_value(Value v) {
    Tgt t = tgt_val(v);
    if (t.kind == TG_OBJ) return t.o;
    if (t.kind == TG_OBJECT) { Instance* in = inst_first_of(t.obj); return in ? &in->base : NULL; }
    return NULL;
}

Value vm_call_value(Value fn, GMObj* self, GMObj* other, int argc, Value* argv) {
    GMMethod* m;
    GMObj* s = self;
    if (fn.t == VT_METHOD) {
        m = fn.u.m;
        /* Métodos presos ao struct de statics (static f = function) usam o self de quem chama,
         * como no GM; os demais usam o self preso. */
        if (m->self.t != VT_UNDEF) {
            GMObj* b = self_from_value(m->self);
            if (b && !(b->is_static && self)) s = b;
        }
        if (m->code >= 0) return vm_run(m->code, s ? s : vm_self(), other ? other : vm_self(), argc, argv);
        if (m->builtin >= 0) {
            Frame tmp; Value r; Frame* saved = g_frame;
            if (s && g_frame && s != g_frame->self) {
                memset(&tmp, 0, sizeof tmp);
                tmp = *g_frame; tmp.self = s; tmp.other = g_frame->self; tmp.parent = g_frame;
                g_frame = &tmp;
            }
            r = builtin_call(m->builtin, argc, argv);
            g_frame = saved;
            return r;
        }
        if (m->fun >= 0) return call_fun(m->fun, argc, argv);
    } else if (v_is_number(fn)) {
        /* índice de script (script_execute com número) */
        int idx = v_to_int(fn);
        if (idx >= 0 && idx < g_pkg.nscript && g_pkg.script[idx].code >= 0)
            return vm_run(g_pkg.script[idx].code, self, other, argc, argv);
    }
    {
        char msg[120];
        snprintf(msg, sizeof msg, "chamada de valor não chamável (%s %g)", v_type_name(fn), v_to_real(fn));
        vm_error(msg);
    }
    return v_undef();
}

/* ======================================================================= with */
typedef struct {
    GMObj** list; GMObj* buf[8];
    int n, i;
    GMObj* saved_self; GMObj* saved_other;
} Env;

/* ===================================================================== exec */
static Value exec(Frame* f, const uint8_t* base, uint32_t start, uint32_t end) {
    const uint8_t* pc = base + start;
    const uint8_t* pend = base + end;
    Env envs[32];
    int nenv = 0;
    int sp0 = g_sp;
    Value ret = v_undef();

    while (pc < pend) {
        uint32_t w = be_u32(pc);
        int op = (int)(w >> 24);
        int t1 = (int)((w >> 16) & 0xF), t2 = (int)((w >> 20) & 0xF);
        int16_t lo = (int16_t)(w & 0xFFFF);

        switch (op) {
        /* ---------------------------------------------------------- push */
        case 0xC0: case 0xC1: case 0xC2: case 0xC3: case 0x84: {
            const uint8_t* o = pc + 4;
            switch (t1) {
            case T_E: push(v_int(lo), 4); pc += 4; break;
            case T_D: push(v_real(be_f64(o)), 8); pc += 12; break;
            case T_F: push(v_real(be_f32(o)), 4); pc += 8; break;
            case T_I:
                if ((w & FUNCREF_FLAG) && op == 0xC0) {
                    int fun = (int)be_u32(o);
                    const FunDef* fd = &g_pkg.fun[fun];
                    push(v_method(method_new(fd->code, fd->builtin, fun, v_undef())), 4);
                } else push(v_int(be_i32(o)), 4);
                pc += 8; break;
            case T_L: push(v_int64(be_i64(o)), 8); pc += 12; break;
            case T_B: push(v_bool(be_u32(o) != 0), 4); pc += 8; break;
            case T_S: {
                uint32_t si = be_u32(o);
                if (!g_pkg.gstr[si]) g_pkg.gstr[si] = gms_immortal(g_pkg.str[si], (int)strlen(g_pkg.str[si]));
                push(v_str_take(g_pkg.gstr[si]), 16); pc += 8; break;
            }
            case T_V: {
                uint32_t opnd = be_u32(o);
                int ref = (int)((opnd >> 24) & 0xF8);
                const VarDef* vd = &g_pkg.var[opnd & 0xFFFFFF];
                Tgt t; Value v;
                if (op == 0xC1) t = tgt_num(-7);
                else if (op == 0xC2) t = tgt_num(-5);
                else t = tgt_num(lo);
                if (ref == 0x80 || (ref != 0x00 && ref != 0x10 && ref != 0x90 && lo == -9)) {
                    /* [stacktop] ou instância -9: o alvo vem da pilha */
                    Value tv = pop();
                    if (tv.t == VT_INT32 && tv.u.i == -9) tv = pop();
                    t = tgt_val(tv);
                    if (t.kind == TG_NONE) {
                        char msg[200];
                        snprintf(msg, sizeof msg, "stacktop %s: alvo é %s (%g)", vd->name, v_type_name(tv), v_to_real(tv));
                        vm_error(msg);
                    }
                    v = read_var(t, vd, -1);
                    v_decref(tv);
                } else if (ref == 0x00 || ref == 0x10) {
                    Value iv = pop(), tv = pop_target();
                    int idx = v_to_int(iv);
                    t = tgt_val(tv);
                    v = read_var(t, vd, idx);
                    v_decref(iv); v_decref(tv);
                } else if (ref == 0x90) {
                    Value iv = pop(), tv = pop_target();
                    t = tgt_val(tv);
                    v = array_ref_for_write(t, vd, v_to_int(iv));
                    v_decref(iv); v_decref(tv);
                } else {
                    v = read_var(t, vd, -1);
                }
                push(v, 16);
                pc += 8;
                break;
            }
            default:
                vm_error("push com tipo inválido");
                pc += 4;
            }
            break;
        }
        /* ----------------------------------------------------------- pop */
        case 0x45: {
            if (t1 == T_E) {
                /* pop.e.v N: troca (não aparece neste jogo) */
                vm_error("pop.e não implementado");
                pc += 4; break;
            } else {
                uint32_t opnd = be_u32(pc + 4);
                int ref = (int)((opnd >> 24) & 0xF8);
                const VarDef* vd = &g_pkg.var[opnd & 0xFFFFFF];
                Value val;
                if (ref == 0x00) {
                    Value iv, tv;
                    if (t1 == T_I) { val = pop(); iv = pop(); tv = pop_target(); }
                    else { iv = pop(); tv = pop_target(); val = pop(); }
                    write_var(tgt_val(tv), vd, v_to_int(iv), store_norm(convert(val, t1 == T_I ? T_V : t1)));
                    v_decref(iv); v_decref(tv);
                } else if (ref == 0x80 || lo == -9) {
                    Value tv;
                    if (t1 == T_I) {
                        /* valor no topo; o alvo pode vir com o marcador -9 antes */
                        val = pop(); tv = pop();
                        if (tv.t == VT_INT32 && tv.u.i == -9) tv = pop();
                    }
                    else {
                        tv = pop();
                        if (tv.t == VT_INT32 && tv.u.i == -9) tv = pop();
                        val = pop();
                    }
                    write_var(tgt_val(tv), vd, -1, store_norm(convert(val, t1 == T_I ? T_V : t1)));
                    v_decref(tv);
                } else {
                    Tgt t = tgt_num(lo);
                    val = pop();
                    write_var(t, vd, -1, store_norm(convert(val, t1)));
                }
                pc += 8;
            }
            break;
        }
        case 0x86: op_dup(t1, (int)(w & 0xFF), (int)((w >> 8) & 0xFF)); pc += 4; break;
        case 0x9E: v_decref(pop()); pc += 4; break;
        case 0x07: { Value v = pop(); push(convert(v, t2), tsize(t2)); pc += 4; break; }
        case 0x08: case 0x09: case 0x0A: case 0x0B: case 0x0C: case 0x0D:
        case 0x0E: case 0x0F: case 0x10: case 0x13: case 0x14: {
            Value b = pop(), a = pop(), r;
            r = binop(op, t1, t2, a, b);
            v_decref(a); v_decref(b);
            push(r, (t1 == T_V || t2 == T_V) ? 16 : tsize(t1 > t2 && t1 != T_E ? t1 : t2 == T_E ? t1 : t2));
            pc += 4; break;
        }
        case 0x11: {
            Value a = pop();
            if (a.t == VT_INT64) push(v_int64(-a.u.l), tsize(t1));
            else push(v_real(-v_to_real(a)), tsize(t1));
            v_decref(a); pc += 4; break;
        }
        case 0x12: {
            Value a = pop();
            if (t1 == T_B || a.t == VT_BOOL) push(v_bool(!v_to_bool(a)), 4);
            else push(v_real((double)(~v_to_int64(a))), tsize(t1));
            v_decref(a); pc += 4; break;
        }
        case 0x15: {
            Value b = pop(), a = pop();
            push(v_bool(cmp_values(a, b, (int)((w >> 8) & 0xFF))), 4);
            v_decref(a); v_decref(b); pc += 4; break;
        }
        /* -------------------------------------------------------- desvios */
        case 0xB6: case 0xB7: case 0xB8: {
            int32_t off = (int32_t)(w & 0x7FFFFF);
            if (off & 0x400000) off -= 0x800000;
            if (op == 0xB6) { pc += off * 4; break; }
            {
                Value c = pop();
                int b = v_to_bool(c);
                v_decref(c);
                if ((op == 0xB7) == (b != 0)) pc += off * 4; else pc += 4;
            }
            break;
        }
        case 0xBA: { /* pushenv */
            int32_t off = (int32_t)(w & 0x7FFFFF);
            Value tv = pop();
            Env* e;
            Tgt t;
            if (off & 0x400000) off -= 0x800000;
            if (tv.t == VT_INT32 && tv.u.i == -9) { tv = pop(); }
            t = tgt_val(tv);
            v_decref(tv);
            if (nenv >= 32) pt_fatal("with nested too deep");
            e = &envs[nenv];
            e->n = targets_of(t, &e->list, e->buf, 8);
            if (e->list != e->buf && e->n <= 8) { memcpy(e->buf, e->list, sizeof(GMObj*) * (size_t)e->n); free(e->list); e->list = e->buf; }
            /* sem alvos: o desvio aponta para o popenv; pula para depois dele */
            if (e->n == 0) { if (e->list != e->buf) free(e->list); pc += off * 4 + 4; break; }
            e->i = 0; e->saved_self = f->self; e->saved_other = f->other;
            f->other = f->self; f->self = e->list[0];
            nenv++;
            pc += 4;
            break;
        }
        case 0xBB: { /* popenv */
            Env* e;
            if (nenv == 0) { vm_error("popenv sem pushenv"); pc += 4; break; }
            e = &envs[nenv - 1];
            if ((w & 0xFFFFFF) != 0xF00000) {
                int32_t off = (int32_t)(w & 0x7FFFFF);
                if (off & 0x400000) off -= 0x800000;
                e->i++;
                while (e->i < e->n && e->list[e->i]->kind == OBJ_INSTANCE && ((Instance*)e->list[e->i])->destroyed) e->i++;
                if (e->i < e->n) { f->self = e->list[e->i]; pc += off * 4; break; }
            }
            f->self = e->saved_self; f->other = e->saved_other;
            if (e->list != e->buf) free(e->list);
            nenv--;
            pc += 4;
            break;
        }
        /* -------------------------------------------------------- chamadas */
        case 0xD9: {
            int fun = (int)be_u32(pc + 4), argc = (int)(w & 0xFFFF), i;
            Value abuf[64], *args = abuf, r;
            if (argc > 64) args = (Value*)pt_malloc(sizeof(Value) * (size_t)argc);   /* ex.: array literal com 416 itens */
            for (i = 0; i < argc; i++) args[i] = pop();
            r = call_fun(fun, argc, args);
            for (i = 0; i < argc; i++) v_decref(args[i]);
            if (args != abuf) free(args);
            push(r, 16);
            pc += 8;
            break;
        }
        case 0x99: {
            int argc = (int)(w & 0xFFFF), i;
            Value abuf[64], *args = abuf, fn, sv, r;
            GMObj* s;
            fn = pop(); sv = pop();
            if (argc > 64) args = (Value*)pt_malloc(sizeof(Value) * (size_t)argc);
            for (i = 0; i < argc; i++) args[i] = pop();
            s = self_from_value(sv);
            r = vm_call_value(fn, s ? s : f->self, f->self, argc, args);
            for (i = 0; i < argc; i++) v_decref(args[i]);
            if (args != abuf) free(args);
            v_decref(fn); v_decref(sv);
            push(r, 16);
            pc += 4;
            break;
        }
        case 0x9C: ret = pop(); goto done;
        case 0x9D: goto done;
        case 0xFF: {
            switch (lo) {
            case -1: break; /* chkindex */
            case -2: case -4: { /* pushaf / pushac */
                Value iv = pop(), av = pop(), r;
                if (av.t == VT_ARRAY) r = arr_get(av.u.a, v_to_int(iv));
                else { vm_error("pushaf em não-array"); r = v_undef(); }
                v_decref(iv); v_decref(av);
                push(r, 16);
                break;
            }
            case -3: { /* popaf */
                Value iv = pop(), av = pop(), val = pop();
                if (av.t == VT_ARRAY) arr_set(av.u.a, v_to_int(iv), store_norm(val));
                else { vm_error("popaf em não-array"); v_decref(val); }
                v_decref(iv); v_decref(av);
                break;
            }
            case -5: { Value o = pop(); g_array_owner = v_to_int(o); v_decref(o); break; }
            case -6: statics_of(f->code); push(v_bool(g_static_done[f->code]), 4); break;
            case -7: statics_of(f->code); g_static_done[f->code] = 1; break;
            case -8: case -9: break; /* savearef / restorearef */
            case -10: push(v_bool(g_sp > 0 && g_stk[g_sp - 1].t == VT_UNDEF), 4); break;
            case -11: push(v_real(be_i32(pc + 4)), 4); break;
            default: vm_error("break desconhecido");
            }
            pc += (t1 == T_I) ? 8 : 4;
            break;
        }
        default: {
            char msg[64];
            snprintf(msg, sizeof msg, "opcode desconhecido 0x%02x", op);
            vm_error(msg);
            goto done;
        }
        }
    }
done:
    while (nenv > 0) {
        Env* e = &envs[--nenv];
        f->self = e->saved_self; f->other = e->saved_other;
        if (e->list != e->buf) free(e->list);
    }
    if (g_sp != sp0) {
        if (g_sp > sp0) {
            /* sobra na pilha (ex.: exit dentro de expressão) */
            while (g_sp > sp0) v_decref(g_stk[--g_sp]);
        } else {
            vm_error("pilha abaixo do início do frame");
            g_sp = sp0;
        }
    }
    return ret;
}

static Value run_frame(Frame* f) {
    const CodeDef* c = &g_pkg.code[f->code];
    const BlobDef* b = &g_pkg.blob[c->blob];
    Value r;
    Frame* saved = g_frame;
    GP_ENTER;
    if (++g_depth > 400) pt_fatal("recursion too deep in %s", c->name);
    f->parent = saved;
    g_frame = f;
    r = exec(f, b->bc, c->offset, b->len);
    g_frame = saved;
    g_depth--;
    GP_LEAVE(f->code);
    return r;
}

Value vm_run(int code, GMObj* self, GMObj* other, int argc, Value* argv) {
    Frame f;
    Value r;
    int i, n;
    if (g_trace_fn == (const char*)1) g_trace_fn = getenv("PT_TRACE_FN");
    if (code < 0 || code >= g_pkg.ncode) return v_undef();
    f.code = code; f.self = self; f.other = other;
    f.parent = NULL;
    n = argc;
    if (n <= 8) { f.args = f.abuf; f.args_inl = 1; }
    else { f.args = (Value*)pt_malloc(sizeof(Value) * (size_t)n); f.args_inl = 0; }
    for (i = 0; i < argc; i++) f.args[i] = v_copy(argv[i]);
    f.argc = argc;
    vm_map_init_inline(&f.locals, f.lkeys, f.lvals, 16);
    f.ev_obj = g_frame ? g_frame->ev_obj : -1;
    f.ev_type = g_frame ? g_frame->ev_type : -1;
    f.ev_sub = g_frame ? g_frame->ev_sub : 0;
    r = run_frame(&f);
    if (g_trace_fn && strstr(g_pkg.code[code].name, g_trace_fn)) {
        /* PT_TRACE_FN=trecho: loga argumentos e retorno das funções cujo nome contém o trecho */
        char buf[600];
        int n = snprintf(buf, sizeof buf, "[fn] %s(", g_pkg.code[code].name);
        for (i = 0; i < argc && n < 500; i++) {
            GMString* gs = v_to_gms(argv[i]);
            n += snprintf(buf + n, sizeof buf - (size_t)n, "%s%s:%.40s", i ? ", " : "", v_type_name(argv[i]), gs->s);
            v_decref(v_str_take(gs));
        }
        {
            GMString* gs = v_to_gms(r);
            snprintf(buf + n, sizeof buf - (size_t)n, ") -> %s:%.400s", v_type_name(r), gs->s);
            v_decref(v_str_take(gs));
        }
        pt_log("%s", buf);
    }
    for (i = 0; i < f.argc; i++) v_decref(f.args[i]);
    if (!f.args_inl) free(f.args);
    vm_map_free(&f.locals);
    return r;
}

Value vm_run_event(int code, Instance* self, Instance* other, int ev_obj, int ev_type, uint32_t ev_sub) {
    Frame f;
    Value r;
    f.code = code;
    f.self = &self->base;
    f.other = other ? &other->base : &self->base;
    f.parent = NULL;
    f.args = NULL; f.argc = 0; f.args_inl = 0;
    vm_map_init_inline(&f.locals, f.lkeys, f.lvals, 16);
    f.ev_obj = ev_obj; f.ev_type = ev_type; f.ev_sub = ev_sub;
    r = run_frame(&f);
    while (f.argc > 0) v_decref(f.args[--f.argc]);   /* argumentos criados por arg_set num evento */
    if (!f.args_inl) free(f.args);
    vm_map_free(&f.locals);
    return r;
}
