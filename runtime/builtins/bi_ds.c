/* SPDX-License-Identifier: GPL-3.0-or-later
 * Arrays e estruturas ds_* (ids por tipo, começando em 0 como no GM). */
#include "bi.h"
#include <math.h>

/* ===================================================================== arrays */
static GMArray* arg_arr(int argc, Value* argv, int i) { return (i < argc && argv[i].t == VT_ARRAY) ? argv[i].u.a : NULL; }

BI(array_length) { GMArray* a = arg_arr(argc, argv, 0); R_REAL(a ? a->len : 0); }
BI(array_create) {
    int n = AI(argc, argv, 0), i;
    GMArray* a = arr_new(n);
    Value fill = argc > 1 ? argv[1] : v_real(0);
    for (i = 0; i < n; i++) arr_set(a, i, v_copy(fill));
    return v_arr(a);
}
BI(array_push) {
    GMArray* a = arg_arr(argc, argv, 0);
    int i;
    if (a) for (i = 1; i < argc; i++) arr_set(a, a->len, v_copy(argv[i]));
    return v_undef();
}
BI(array_pop) {
    GMArray* a = arg_arr(argc, argv, 0);
    Value v;
    if (!a || a->len == 0) return v_undef();
    v = a->d[--a->len];
    return v;
}
BI(array_delete) {
    GMArray* a = arg_arr(argc, argv, 0);
    int i = AI(argc, argv, 1), n = AI(argc, argv, 2), k;
    if (!a || i < 0 || i >= a->len || n <= 0) return v_undef();
    if (i + n > a->len) n = a->len - i;
    for (k = 0; k < n; k++) v_decref(a->d[i + k]);
    memmove(&a->d[i], &a->d[i + n], sizeof(Value) * (size_t)(a->len - i - n));
    a->len -= n;
    return v_undef();
}
BI(array_insert) {
    GMArray* a = arg_arr(argc, argv, 0);
    int i = AI(argc, argv, 1), n = argc - 2, k;
    if (!a || n <= 0 || i < 0) return v_undef();
    if (i > a->len) i = a->len;
    for (k = 0; k < n; k++) arr_set(a, a->len, v_undef());
    memmove(&a->d[i + n], &a->d[i], sizeof(Value) * (size_t)(a->len - n - i));
    for (k = 0; k < n; k++) a->d[i + k] = v_copy(argv[2 + k]);
    return v_undef();
}
BI(array_copy) {
    GMArray* d = arg_arr(argc, argv, 0);
    GMArray* s = arg_arr(argc, argv, 2);
    int di = AI(argc, argv, 1), si = AI(argc, argv, 3), n = AI(argc, argv, 4), k;
    Value* tmp;
    if (!d || !s || n <= 0) return v_undef();
    if (si + n > s->len) n = s->len - si;
    if (n <= 0) return v_undef();
    tmp = (Value*)pt_malloc(sizeof(Value) * (size_t)n);
    for (k = 0; k < n; k++) tmp[k] = v_copy(s->d[si + k]);
    for (k = 0; k < n; k++) arr_set(d, di + k, tmp[k]);
    free(tmp);
    return v_undef();
}
BI(array_get) { GMArray* a = arg_arr(argc, argv, 0); return a ? arr_get(a, AI(argc, argv, 1)) : v_undef(); }
BI(array_set) { GMArray* a = arg_arr(argc, argv, 0); if (a) arr_set(a, AI(argc, argv, 1), v_copy(AV(argc, argv, 2))); return v_undef(); }

static Value g_sort_fn;
static int sort_cmp(const void* x, const void* y) {
    const Value* a = (const Value*)x;
    const Value* b = (const Value*)y;
    if (g_sort_fn.t == VT_METHOD) {
        Value args[2], r; double d;
        args[0] = *a; args[1] = *b;
        r = vm_call_value(g_sort_fn, vm_self(), vm_other(), 2, args);
        d = v_to_real(r); v_decref(r);
        return d < 0 ? -1 : d > 0;
    }
    if (a->t == VT_STRING && b->t == VT_STRING) return strcmp(a->u.s->s, b->u.s->s);
    { double p = v_to_real(*a), q = v_to_real(*b); return p < q ? -1 : p > q; }
}
BI(array_sort) {
    GMArray* a = arg_arr(argc, argv, 0);
    Value how = AV(argc, argv, 1);
    int i;
    if (!a) return v_undef();
    g_sort_fn = how.t == VT_METHOD ? how : v_undef();
    qsort(a->d, (size_t)a->len, sizeof(Value), sort_cmp);
    if (how.t != VT_METHOD && !v_to_bool(how))
        for (i = 0; i < a->len / 2; i++) { Value t = a->d[i]; a->d[i] = a->d[a->len - 1 - i]; a->d[a->len - 1 - i] = t; }
    g_sort_fn = v_undef();
    return v_undef();
}

/* ====================================================================== ds_* */
typedef struct { int used; Value* d; int n, cap; } DsList;   /* list, queue, stack */
typedef struct {
    int used;
    Value* keys; Value* vals; int n, cap;
    int32_t* idx; uint32_t icap;   /* hash -> posição (+1); 0 vazio */
} DsMap;
typedef struct { int used; int w, h; Value* c; } DsGrid;

#define POOL(T, name) static T* name; static int name##_n
POOL(DsList, g_lists); POOL(DsList, g_queues); POOL(DsList, g_stacks);
POOL(DsMap, g_maps); POOL(DsGrid, g_grids);

static int pool_alloc(void** pool, int* n, size_t sz) {
    int i;
    for (i = 0; i < *n; i++) if (!*(int*)((char*)*pool + sz * (size_t)i)) break;
    if (i == *n) {
        *pool = pt_realloc(*pool, sz * (size_t)(*n + 1));
        (*n)++;
    }
    memset((char*)*pool + sz * (size_t)i, 0, sz);
    *(int*)((char*)*pool + sz * (size_t)i) = 1;
    return i;
}

static DsList* get_list(DsList* pool, int n, int id) { return (id >= 0 && id < n && pool[id].used) ? &pool[id] : NULL; }
static void list_push(DsList* l, Value v) {
    if (l->n == l->cap) { l->cap = l->cap ? l->cap * 2 : 8; l->d = (Value*)pt_realloc(l->d, sizeof(Value) * (size_t)l->cap); }
    l->d[l->n++] = v;
}
static void list_clear(DsList* l) { int i; for (i = 0; i < l->n; i++) v_decref(l->d[i]); l->n = 0; }
static void list_free(DsList* l) { list_clear(l); free(l->d); l->d = NULL; l->cap = 0; l->used = 0; }

#define L(id) get_list(g_lists, g_lists_n, id)
#define Q(id) get_list(g_queues, g_queues_n, id)
#define S(id) get_list(g_stacks, g_stacks_n, id)

static int ds_eq(Value a, Value b) {
    if (a.t == VT_STRING && b.t == VT_STRING) return a.u.s->len == b.u.s->len && memcmp(a.u.s->s, b.u.s->s, (size_t)a.u.s->len) == 0;
    if (v_is_number(a) && v_is_number(b)) return v_to_real(a) == v_to_real(b);
    if (a.t == b.t && (a.t == VT_ARRAY || a.t == VT_STRUCT)) return a.u.p == b.u.p;
    return a.t == VT_UNDEF && b.t == VT_UNDEF;
}

/* ---- list ---- */
BI(ds_list_create) { UNUSED_ARGS; R_REAL(pool_alloc((void**)&g_lists, &g_lists_n, sizeof(DsList))); }
BI(ds_list_destroy) { DsList* l = L(AI(argc, argv, 0)); if (l) list_free(l); return v_undef(); }
BI(ds_list_add) { DsList* l = L(AI(argc, argv, 0)); int i; if (l) for (i = 1; i < argc; i++) list_push(l, v_copy(argv[i])); return v_undef(); }
BI(ds_list_size) { DsList* l = L(AI(argc, argv, 0)); R_REAL(l ? l->n : 0); }
BI(ds_list_empty) { DsList* l = L(AI(argc, argv, 0)); R_BOOL(!l || l->n == 0); }
BI(ds_list_clear) { DsList* l = L(AI(argc, argv, 0)); if (l) list_clear(l); return v_undef(); }
BI(ds_list_find_value) {
    DsList* l = L(AI(argc, argv, 0)); int i = AI(argc, argv, 1);
    if (!l || i < 0 || i >= l->n) return v_undef();
    return v_copy(l->d[i]);
}
BI(ds_list_find_index) {
    DsList* l = L(AI(argc, argv, 0)); int i;
    if (l) for (i = 0; i < l->n; i++) if (ds_eq(l->d[i], AV(argc, argv, 1))) R_REAL(i);
    R_REAL(-1);
}
BI(ds_list_set) {
    DsList* l = L(AI(argc, argv, 0)); int i = AI(argc, argv, 1);
    if (!l || i < 0) return v_undef();
    while (l->n <= i) list_push(l, v_real(0));
    v_assign(&l->d[i], AV(argc, argv, 2));
    return v_undef();
}
BI(ds_list_delete) {
    DsList* l = L(AI(argc, argv, 0)); int i = AI(argc, argv, 1);
    if (!l || i < 0 || i >= l->n) return v_undef();
    v_decref(l->d[i]);
    memmove(&l->d[i], &l->d[i + 1], sizeof(Value) * (size_t)(l->n - i - 1));
    l->n--;
    return v_undef();
}
BI(ds_list_insert) {
    DsList* l = L(AI(argc, argv, 0)); int i = AI(argc, argv, 1);
    if (!l || i < 0) return v_undef();
    if (i > l->n) i = l->n;
    list_push(l, v_undef());
    memmove(&l->d[i + 1], &l->d[i], sizeof(Value) * (size_t)(l->n - 1 - i));
    l->d[i] = v_copy(AV(argc, argv, 2));
    return v_undef();
}
BI(ds_list_copy) {
    DsList* d = L(AI(argc, argv, 0)); DsList* s = L(AI(argc, argv, 1)); int i;
    if (!d || !s || d == s) return v_undef();
    list_clear(d);
    for (i = 0; i < s->n; i++) list_push(d, v_copy(s->d[i]));
    return v_undef();
}
BI(ds_list_shuffle) {
    DsList* l = L(AI(argc, argv, 0)); int i;
    if (!l) return v_undef();
    for (i = l->n - 1; i > 0; i--) { int j = rand() % (i + 1); Value t = l->d[i]; l->d[i] = l->d[j]; l->d[j] = t; }
    return v_undef();
}

/* ---- queue / stack ---- */
BI(ds_queue_create) { UNUSED_ARGS; R_REAL(pool_alloc((void**)&g_queues, &g_queues_n, sizeof(DsList))); }
BI(ds_queue_destroy) { DsList* q = Q(AI(argc, argv, 0)); if (q) list_free(q); return v_undef(); }
BI(ds_queue_enqueue) { DsList* q = Q(AI(argc, argv, 0)); int i; if (q) for (i = 1; i < argc; i++) list_push(q, v_copy(argv[i])); return v_undef(); }
BI(ds_queue_dequeue) {
    DsList* q = Q(AI(argc, argv, 0)); Value v;
    if (!q || !q->n) return v_undef();
    v = q->d[0];
    memmove(&q->d[0], &q->d[1], sizeof(Value) * (size_t)(q->n - 1));
    q->n--;
    return v;
}
BI(ds_queue_head) { DsList* q = Q(AI(argc, argv, 0)); return (q && q->n) ? v_copy(q->d[0]) : v_undef(); }
BI(ds_queue_size) { DsList* q = Q(AI(argc, argv, 0)); R_REAL(q ? q->n : 0); }
BI(ds_queue_empty) { DsList* q = Q(AI(argc, argv, 0)); R_BOOL(!q || !q->n); }
BI(ds_queue_clear) { DsList* q = Q(AI(argc, argv, 0)); if (q) list_clear(q); return v_undef(); }
BI(ds_stack_create) { UNUSED_ARGS; R_REAL(pool_alloc((void**)&g_stacks, &g_stacks_n, sizeof(DsList))); }
BI(ds_stack_destroy) { DsList* s = S(AI(argc, argv, 0)); if (s) list_free(s); return v_undef(); }
BI(ds_stack_push) { DsList* s = S(AI(argc, argv, 0)); int i; if (s) for (i = 1; i < argc; i++) list_push(s, v_copy(argv[i])); return v_undef(); }
BI(ds_stack_pop) { DsList* s = S(AI(argc, argv, 0)); if (!s || !s->n) return v_undef(); return s->d[--s->n]; }
BI(ds_stack_size) { DsList* s = S(AI(argc, argv, 0)); R_REAL(s ? s->n : 0); }
BI(ds_stack_empty) { DsList* s = S(AI(argc, argv, 0)); R_BOOL(!s || !s->n); }
BI(ds_stack_clear) { DsList* s = S(AI(argc, argv, 0)); if (s) list_clear(s); return v_undef(); }

/* ---- map ---- */
static DsMap* M(int id) { return (id >= 0 && id < g_maps_n && g_maps[id].used) ? &g_maps[id] : NULL; }
static uint32_t key_hash(Value k) {
    uint32_t h = 2166136261u;
    if (k.t == VT_STRING) { int i; for (i = 0; i < k.u.s->len; i++) { h ^= (uint8_t)k.u.s->s[i]; h *= 16777619u; } return h; }
    if (v_is_number(k)) { double d = v_to_real(k); uint64_t u; if (d == 0) d = 0; memcpy(&u, &d, 8); return (uint32_t)(u ^ (u >> 32)) * 2654435761u; }
    return (uint32_t)(uintptr_t)k.u.p;
}
static void map_reindex(DsMap* m) {
    int i;
    uint32_t need = 16;
    while (need < (uint32_t)m->n * 2 + 2) need *= 2;
    free(m->idx);
    m->icap = need;
    m->idx = (int32_t*)pt_calloc(need, sizeof(int32_t));
    for (i = 0; i < m->n; i++) {
        uint32_t j = key_hash(m->keys[i]) & (need - 1);
        while (m->idx[j]) j = (j + 1) & (need - 1);
        m->idx[j] = i + 1;
    }
}
static int map_find(DsMap* m, Value k) {
    uint32_t j;
    if (!m->icap) return -1;
    j = key_hash(k) & (m->icap - 1);
    while (m->idx[j]) { if (ds_eq(m->keys[m->idx[j] - 1], k)) return m->idx[j] - 1; j = (j + 1) & (m->icap - 1); }
    return -1;
}
static void map_set(DsMap* m, Value k, Value v, int replace) {
    int i = map_find(m, k);
    if (i >= 0) { if (replace) v_assign(&m->vals[i], v); return; }
    if (m->n == m->cap) {
        m->cap = m->cap ? m->cap * 2 : 8;
        m->keys = (Value*)pt_realloc(m->keys, sizeof(Value) * (size_t)m->cap);
        m->vals = (Value*)pt_realloc(m->vals, sizeof(Value) * (size_t)m->cap);
    }
    m->keys[m->n] = v_copy(k); m->vals[m->n] = v_copy(v); m->n++;
    if ((uint32_t)m->n * 2 + 2 > m->icap) map_reindex(m);
    else {
        uint32_t j = key_hash(k) & (m->icap - 1);
        while (m->idx[j]) j = (j + 1) & (m->icap - 1);
        m->idx[j] = m->n;
    }
}
static void map_clear(DsMap* m) {
    int i;
    for (i = 0; i < m->n; i++) { v_decref(m->keys[i]); v_decref(m->vals[i]); }
    m->n = 0;
    map_reindex(m);
}

BI(ds_map_create) { int id; UNUSED_ARGS; id = pool_alloc((void**)&g_maps, &g_maps_n, sizeof(DsMap)); map_reindex(&g_maps[id]); R_REAL(id); }
BI(ds_map_destroy) {
    DsMap* m = M(AI(argc, argv, 0));
    if (!m) return v_undef();
    map_clear(m); free(m->keys); free(m->vals); free(m->idx);
    memset(m, 0, sizeof *m);
    return v_undef();
}
BI(ds_map_set) { DsMap* m = M(AI(argc, argv, 0)); if (m) map_set(m, AV(argc, argv, 1), AV(argc, argv, 2), 1); return v_undef(); }
BI(ds_map_add) { DsMap* m = M(AI(argc, argv, 0)); if (m) map_set(m, AV(argc, argv, 1), AV(argc, argv, 2), 0); R_BOOL(1); }
BI(ds_map_find_value) { DsMap* m = M(AI(argc, argv, 0)); int i = m ? map_find(m, AV(argc, argv, 1)) : -1; return i >= 0 ? v_copy(m->vals[i]) : v_undef(); }
BI(ds_map_exists) { DsMap* m = M(AI(argc, argv, 0)); R_BOOL(m && map_find(m, AV(argc, argv, 1)) >= 0); }
BI(ds_map_delete) {
    DsMap* m = M(AI(argc, argv, 0)); int i = m ? map_find(m, AV(argc, argv, 1)) : -1;
    if (i < 0) return v_undef();
    v_decref(m->keys[i]); v_decref(m->vals[i]);
    memmove(&m->keys[i], &m->keys[i + 1], sizeof(Value) * (size_t)(m->n - i - 1));
    memmove(&m->vals[i], &m->vals[i + 1], sizeof(Value) * (size_t)(m->n - i - 1));
    m->n--;
    map_reindex(m);
    return v_undef();
}
BI(ds_map_size) { DsMap* m = M(AI(argc, argv, 0)); R_REAL(m ? m->n : 0); }
BI(ds_map_empty) { DsMap* m = M(AI(argc, argv, 0)); R_BOOL(!m || !m->n); }
BI(ds_map_clear) { DsMap* m = M(AI(argc, argv, 0)); if (m) map_clear(m); return v_undef(); }
BI(ds_map_find_first) { DsMap* m = M(AI(argc, argv, 0)); return (m && m->n) ? v_copy(m->keys[0]) : v_undef(); }
BI(ds_map_find_next) {
    DsMap* m = M(AI(argc, argv, 0)); int i = m ? map_find(m, AV(argc, argv, 1)) : -1;
    return (i >= 0 && i + 1 < m->n) ? v_copy(m->keys[i + 1]) : v_undef();
}

/* ---- grid ---- */
static DsGrid* G(int id) { return (id >= 0 && id < g_grids_n && g_grids[id].used) ? &g_grids[id] : NULL; }
BI(ds_grid_create) {
    int id = pool_alloc((void**)&g_grids, &g_grids_n, sizeof(DsGrid)), i;
    DsGrid* g = &g_grids[id];
    g->w = AI(argc, argv, 0); g->h = AI(argc, argv, 1);
    if (g->w < 0) g->w = 0;
    if (g->h < 0) g->h = 0;
    g->c = (Value*)pt_malloc(sizeof(Value) * (size_t)(g->w * g->h + 1));
    for (i = 0; i < g->w * g->h; i++) g->c[i] = v_real(0);
    R_REAL(id);
}
BI(ds_grid_get) {
    DsGrid* g = G(AI(argc, argv, 0)); int x = AI(argc, argv, 1), y = AI(argc, argv, 2);
    if (!g || x < 0 || y < 0 || x >= g->w || y >= g->h) return v_undef();
    return v_copy(g->c[y * g->w + x]);
}
BI(ds_grid_set) {
    DsGrid* g = G(AI(argc, argv, 0)); int x = AI(argc, argv, 1), y = AI(argc, argv, 2);
    if (g && x >= 0 && y >= 0 && x < g->w && y < g->h) v_assign(&g->c[y * g->w + x], AV(argc, argv, 3));
    return v_undef();
}
BI(ds_grid_add) {
    DsGrid* g = G(AI(argc, argv, 0)); int x = AI(argc, argv, 1), y = AI(argc, argv, 2);
    if (g && x >= 0 && y >= 0 && x < g->w && y < g->h) {
        Value* c = &g->c[y * g->w + x];
        *c = v_real(v_to_real(*c) + AR(argc, argv, 3));
    }
    return v_undef();
}
BI(ds_grid_width) { DsGrid* g = G(AI(argc, argv, 0)); R_REAL(g ? g->w : 0); }
BI(ds_grid_height) { DsGrid* g = G(AI(argc, argv, 0)); R_REAL(g ? g->h : 0); }
BI(ds_grid_clear) { DsGrid* g = G(AI(argc, argv, 0)); int i; if (g) for (i = 0; i < g->w * g->h; i++) v_assign(&g->c[i], AV(argc, argv, 1)); return v_undef(); }
static Value grid_value_pos(int argc, Value* argv, int want_x) {
    DsGrid* g = G(AI(argc, argv, 0));
    int x1 = AI(argc, argv, 1), y1 = AI(argc, argv, 2), x2 = AI(argc, argv, 3), y2 = AI(argc, argv, 4), x, y;
    if (!g) R_REAL(-1);
    for (y = y1; y <= y2 && y < g->h; y++)
        for (x = x1; x <= x2 && x < g->w; x++)
            if (x >= 0 && y >= 0 && ds_eq(g->c[y * g->w + x], AV(argc, argv, 5))) R_REAL(want_x ? x : y);
    R_REAL(-1);
}
BI(ds_grid_value_x) { return grid_value_pos(argc, argv, 1); }
BI(ds_grid_value_y) { return grid_value_pos(argc, argv, 0); }

BI(ds_exists) {
    int id = AI(argc, argv, 0), type = AI(argc, argv, 1);
    switch (type) {
    case 1: R_BOOL(M(id) != NULL);
    case 2: R_BOOL(L(id) != NULL);
    case 3: R_BOOL(S(id) != NULL);
    case 4: R_BOOL(Q(id) != NULL);
    case 5: R_BOOL(G(id) != NULL);
    }
    R_BOOL(0);
}

/* depuração: PT_DUMP_MAP=id despeja as primeiras chaves de um ds_map */
void ds_debug_dump_map(int id) {
    DsMap* m = M(id);
    int i;
    if (!m) { pt_log("[map %d] não existe", id); return; }
    pt_log("[map %d] %d chaves", id, m->n);
    for (i = 0; i < m->n && i < 12; i++) {
        GMString* k = v_to_gms(m->keys[i]);
        GMString* v = v_to_gms(m->vals[i]);
        char kh[64] = ""; int j, n = 0;
        for (j = 0; j < k->len && j < 12; j++) n += snprintf(kh + n, sizeof kh - (size_t)n, "%02x", (uint8_t)k->s[j]);
        pt_log("  %s(%s) [%s] = %s:%.40s", v_type_name(m->keys[i]), k->s, kh, v_type_name(m->vals[i]), v->s);
        v_decref(v_str_take(k)); v_decref(v_str_take(v));
    }
}

const BuiltinEntry bi_ds_tab[] = {
    REG(array_length), REGN("array_length_1d", array_length), REG(array_create), REG(array_push), REG(array_pop),
    REG(array_delete), REG(array_insert), REG(array_copy), REG(array_get), REG(array_set), REG(array_sort),
    REG(ds_list_create), REG(ds_list_destroy), REG(ds_list_add), REG(ds_list_size), REG(ds_list_empty),
    REG(ds_list_clear), REG(ds_list_find_value), REG(ds_list_find_index), REG(ds_list_set), REG(ds_list_delete),
    REG(ds_list_insert), REG(ds_list_copy), REG(ds_list_shuffle),
    REG(ds_queue_create), REG(ds_queue_destroy), REG(ds_queue_enqueue), REG(ds_queue_dequeue), REG(ds_queue_head),
    REG(ds_queue_size), REG(ds_queue_empty), REG(ds_queue_clear),
    REG(ds_stack_create), REG(ds_stack_destroy), REG(ds_stack_push), REG(ds_stack_pop), REG(ds_stack_size),
    REG(ds_stack_empty), REG(ds_stack_clear),
    REG(ds_map_create), REG(ds_map_destroy), REG(ds_map_set), REG(ds_map_add), REG(ds_map_find_value),
    REG(ds_map_exists), REG(ds_map_delete), REG(ds_map_size), REG(ds_map_empty), REG(ds_map_clear),
    REG(ds_map_find_first), REG(ds_map_find_next),
    REG(ds_grid_create), REG(ds_grid_get), REG(ds_grid_set), REG(ds_grid_add), REG(ds_grid_width),
    REG(ds_grid_height), REG(ds_grid_clear), REG(ds_grid_value_x), REG(ds_grid_value_y), REG(ds_exists),
    { NULL, NULL }
};
