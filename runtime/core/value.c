/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "value.h"
#include "names.h"
#include <math.h>
#include <stdarg.h>
#include "../platform/platform.h"

/* ======================================================================= log */
static FILE* g_logf;
#define ONCE_CAP 8192
static uint32_t g_once[ONCE_CAP];
static int g_once_n;

void pt_log_open(const char* path) { g_logf = fopen(path, "w"); }

/* PS3: o log vai para o HD. Gravar a cada linha custava uma escrita por mensagem, e descer o buffer
 * 1x por segundo na thread principal dava um tranco por segundo (a escrita no HD leva dezenas de ms;
 * nas cenas de abertura isso ainda segurava a música). Com pt_log_lazy(1) as linhas vão para a
 * memória e uma thread grava no HD a cada meio segundo; pt_fatal grava na hora. */
static int g_log_lazy;
static PlatMutex *g_lm, *g_fm;   /* buffer / arquivo */
static char* g_lb;
static size_t g_ln, g_lcap;
void pt_log_flush(void) {
    char* b = NULL;
    size_t n = 0;
    if (!g_logf) return;
    if (g_lm) { plat_mutex_lock(g_lm); b = g_lb; n = g_ln; g_lb = NULL; g_ln = g_lcap = 0; plat_mutex_unlock(g_lm); }
    if (g_fm) plat_mutex_lock(g_fm);
    if (b) { fwrite(b, 1, n, g_logf); free(b); }
    fflush(g_logf);
    if (g_fm) plat_mutex_unlock(g_fm);
}
static void log_writer(void* ud) { (void)ud; for (;;) { plat_sleep_us(500000); pt_log_flush(); } }
void pt_log_lazy(int on) {
    if (on && !g_lm) {
        g_lm = plat_mutex_create(); g_fm = plat_mutex_create();
        if (!g_lm || !g_fm || !plat_thread_start(log_writer, NULL)) { g_lm = g_fm = NULL; return; }
    }
    if (!on) pt_log_flush();
    g_log_lazy = on && g_lm;
}
static void vlog(const char* fmt, va_list ap) {
    va_list ap2;
    va_copy(ap2, ap);
    if (g_logf && g_log_lazy) {
        char line[1024];
        int k = vsnprintf(line, sizeof line - 1, fmt, ap);
        if (k < 0) k = 0;
        if (k > (int)sizeof line - 2) k = (int)sizeof line - 2;
        line[k++] = '\n';
        plat_mutex_lock(g_lm);
        if (g_ln + (size_t)k > g_lcap && g_ln < (4u << 20)) {
            size_t nc = g_lcap ? g_lcap * 2 : 65536;
            char* nb;
            while (nc < g_ln + (size_t)k) nc *= 2;
            nb = (char*)realloc(g_lb, nc);
            if (nb) { g_lb = nb; g_lcap = nc; }
        }
        if (g_ln + (size_t)k <= g_lcap) { memcpy(g_lb + g_ln, line, (size_t)k); g_ln += (size_t)k; }
        plat_mutex_unlock(g_lm);
    } else if (g_logf) { vfprintf(g_logf, fmt, ap); fputc('\n', g_logf); fflush(g_logf); }
#ifndef PT_PS3
    vfprintf(stderr, fmt, ap2); fputc('\n', stderr);
#endif
    va_end(ap2);
}

void pt_log(const char* fmt, ...) { va_list ap; va_start(ap, fmt); vlog(fmt, ap); va_end(ap); }

void (*pt_fatal_hook)(void);
char pt_fatal_msg[256];   /* o motivo, para a tela de erro mostrar (o log nem sempre chega) */
void pt_fatal(const char* fmt, ...) {
    va_list ap; va_start(ap, fmt); vsnprintf(pt_fatal_msg, sizeof pt_fatal_msg, fmt, ap); va_end(ap);
    va_start(ap, fmt); vlog(fmt, ap); va_end(ap);
    pt_log_flush();
    if (pt_fatal_hook) pt_fatal_hook();   /* ex.: tela de erro no PS3 */
    exit(1);
}

static uint32_t hash_str(const char* s) {
    uint32_t h = 2166136261u;
    while (*s) { h ^= (uint8_t)*s++; h *= 16777619u; }
    return h ? h : 1;
}

void pt_log_once(const char* key, const char* fmt, ...) {
    uint32_t h = hash_str(key);
    uint32_t i = h & (ONCE_CAP - 1);
    va_list ap;
    while (g_once[i]) {
        if (g_once[i] == h) return;
        i = (i + 1) & (ONCE_CAP - 1);
    }
    if (g_once_n >= ONCE_CAP - 1) return;
    g_once[i] = h; g_once_n++;
    va_start(ap, fmt); vlog(fmt, ap); va_end(ap);
}

/* pouca memória: os caches (áudio, paleta...) se registram aqui e são esvaziados antes de desistir */
static void (*g_lowmem[8])(void);
static int g_nlowmem, g_in_lowmem;
void pt_on_low_memory(void (*fn)(void)) { if (g_nlowmem < 8) g_lowmem[g_nlowmem++] = fn; }
static int low_memory(size_t n);
/* esvazia os caches registrados (áudio, paleta...) sem esperar faltar memória */
void pt_release_caches(void) { int i; for (i = 0; i < g_nlowmem; i++) g_lowmem[i](); }
static int low_memory(size_t n) {
    int i;
    if (g_in_lowmem || !g_nlowmem) return 0;
    g_in_lowmem = 1;
    pt_log("pouca memória (%u bytes): esvaziando caches", (unsigned)n);
    for (i = 0; i < g_nlowmem; i++) g_lowmem[i]();
    g_in_lowmem = 0;
    return 1;
}
void* pt_malloc(size_t n) {
    void* p = malloc(n ? n : 1);
    if (!p && low_memory(n)) p = malloc(n ? n : 1);
    if (!p) pt_fatal("out of memory (%u bytes)", (unsigned)n);
    return p;
}
void* pt_calloc(size_t n, size_t sz) {
    void* p = calloc(n ? n : 1, sz ? sz : 1);
    if (!p && low_memory(n * sz)) p = calloc(n ? n : 1, sz ? sz : 1);
    if (!p) pt_fatal("out of memory (calloc)");
    return p;
}
void* pt_realloc(void* p, size_t n) {
    void* q = realloc(p, n ? n : 1);
    if (!q && low_memory(n)) q = realloc(p, n ? n : 1);
    if (!q) pt_fatal("out of memory (realloc %u)", (unsigned)n);
    return q;
}

/* =================================================================== strings */
GMString* gms_new(const char* s, int len) {
    GMString* g = (GMString*)pt_malloc(sizeof(GMString) + (size_t)len);
    g->rc = 1; g->len = len; g->ascii = 0;
    if (len) memcpy(g->s, s, (size_t)len);
    g->s[len] = 0;
    return g;
}
GMString* gms_immortal(const char* s, int len) { GMString* g = gms_new(s, len); g->rc = -1; return g; }
Value v_str_take(GMString* s) { Value v; v.t = VT_STRING; v.u.s = s; return v; }
Value v_strn(const char* s, int len) { return v_str_take(gms_new(s, len)); }
Value v_str(const char* s) { return v_strn(s, (int)strlen(s)); }

/* ==================================================================== arrays */
GMArray* arr_new(int cap) {
    GMArray* a = (GMArray*)pt_calloc(1, sizeof(GMArray));
    a->rc = 1; a->cap = cap > 0 ? cap : 0;
    a->d = a->cap ? (Value*)pt_calloc((size_t)a->cap, sizeof(Value)) : NULL;
    return a;
}
Value v_arr(GMArray* a) { Value v; v.t = VT_ARRAY; v.u.a = a; return v; }

Value arr_get(GMArray* a, int idx) {
    if (idx < 0 || idx >= a->len) return v_undef();
    return v_copy(a->d[idx]);
}

void arr_set(GMArray* a, int idx, Value v) {
    int i;
    if (idx < 0) { v_decref(v); return; }
    if (idx >= a->cap) {
        int nc = a->cap ? a->cap : 4;
        while (nc <= idx) nc *= 2;
        a->d = (Value*)pt_realloc(a->d, sizeof(Value) * (size_t)nc);
        a->cap = nc;
    }
    /* o GML preenche com 0 ao estender */
    for (i = a->len; i < idx; i++) a->d[i] = v_real(0);
    if (idx >= a->len) { a->d[idx] = v_undef(); a->len = idx + 1; }
    v_decref(a->d[idx]);
    a->d[idx] = v;
}

GMArray* arr_copy(GMArray* a) {
    int i;
    GMArray* b = arr_new(a->len);
    for (i = 0; i < a->len; i++) b->d[i] = v_copy(a->d[i]);
    b->len = a->len;
    b->owner = a->owner;
    return b;
}

static void arr_free(GMArray* a) {
    int i;
    for (i = 0; i < a->len; i++) v_decref(a->d[i]);
    free(a->d);
    free(a);
}

/* =================================================================== structs */
GMObj* obj_new_struct(void) {
    GMObj* o = (GMObj*)pt_calloc(1, sizeof(GMObj));
    o->rc = 1; o->kind = OBJ_STRUCT; o->ctor = -1;
    vm_map_init(&o->vars);
    return o;
}
Value v_struct(GMObj* o) { Value v; v.t = VT_STRUCT; v.u.o = o; return v; }

static void obj_free(GMObj* o) {
    vm_map_free(&o->vars);
    free(o);
}

/* =================================================================== methods */
GMMethod* method_new(int code, int builtin, int fun, Value self) {
    GMMethod* m = (GMMethod*)pt_calloc(1, sizeof(GMMethod));
    m->rc = 1; m->code = code; m->builtin = builtin; m->fun = fun;
    m->self = v_copy(self);
    return m;
}
Value v_method(GMMethod* m) { Value v; v.t = VT_METHOD; v.u.m = m; return v; }

/* ================================================================== refcount */
void v_incref(Value v) {
    switch (v.t) {
    case VT_STRING: if (v.u.s->rc >= 0) v.u.s->rc++; break;
    case VT_ARRAY: v.u.a->rc++; break;
    case VT_STRUCT: if (v.u.o->kind == OBJ_STRUCT) v.u.o->rc++; break;
    case VT_METHOD: v.u.m->rc++; break;
    default: break;
    }
}

void v_decref(Value v) {
    switch (v.t) {
    case VT_STRING:
        if (v.u.s->rc > 0 && --v.u.s->rc == 0) free(v.u.s);
        break;
    case VT_ARRAY:
        if (--v.u.a->rc == 0) arr_free(v.u.a);
        break;
    case VT_STRUCT:
        if (v.u.o->kind == OBJ_STRUCT && --v.u.o->rc == 0) obj_free(v.u.o);
        break;
    case VT_METHOD:
        if (--v.u.m->rc == 0) { v_decref(v.u.m->self); free(v.u.m); }
        break;
    default: break;
    }
}

/* ================================================================ conversões */
int v_is_number(Value v) {
    return v.t == VT_REAL || v.t == VT_INT32 || v.t == VT_INT64 || v.t == VT_BOOL;
}

double v_to_real(Value v) {
    switch (v.t) {
    case VT_REAL: return v.u.r;
    case VT_INT32: case VT_BOOL: return (double)v.u.i;
    case VT_INT64: return (double)v.u.l;
    case VT_STRING: return atof(v.u.s->s);  /* lenient: o GM daria erro em contas */
    case VT_PTR: return (double)(intptr_t)v.u.p;
    default: return 0.0;
    }
}

/* Suposição documentada em docs/gm_semantics.md: real -> int trunca. */
int32_t v_to_int(Value v) {
    switch (v.t) {
    case VT_INT32: case VT_BOOL: return v.u.i;
    case VT_INT64: return (int32_t)v.u.l;
    default: { double d = v_to_real(v); return (int32_t)(int64_t)d; }
    }
}

int64_t v_to_int64(Value v) {
    switch (v.t) {
    case VT_INT32: case VT_BOOL: return v.u.i;
    case VT_INT64: return v.u.l;
    default: return (int64_t)v_to_real(v);
    }
}

int v_to_bool(Value v) {
    switch (v.t) {
    case VT_REAL: return v.u.r > 0.5;
    case VT_INT32: case VT_BOOL: return v.u.i > 0;
    case VT_INT64: return v.u.l > 0;
    case VT_PTR: return v.u.p != NULL;
    case VT_ARRAY: case VT_STRUCT: case VT_METHOD: return 1;
    default: return 0;
    }
}

static void fmt_real(char* buf, size_t n, double d) {
    if (d == floor(d) && fabs(d) < 1e15) snprintf(buf, n, "%.0f", d);
    else snprintf(buf, n, "%.2f", d);
    if (strcmp(buf, "-0") == 0) strcpy(buf, "0");
}

GMString* v_to_gms(Value v) {
    char buf[64];
    switch (v.t) {
    case VT_STRING: if (v.u.s->rc >= 0) v.u.s->rc++; return v.u.s;
    case VT_REAL: fmt_real(buf, sizeof buf, v.u.r); break;
    case VT_INT32: snprintf(buf, sizeof buf, "%d", v.u.i); break;
    case VT_BOOL: snprintf(buf, sizeof buf, "%d", v.u.i); break;
    case VT_INT64: snprintf(buf, sizeof buf, "%lld", (long long)v.u.l); break;
    case VT_UNDEF: strcpy(buf, "undefined"); break;
    case VT_PTR: snprintf(buf, sizeof buf, "%p", v.u.p); break;
    case VT_ARRAY: {
        /* [ a,b,c ] como no GM */
        int i, cap = 64, len = 0;
        char* out = (char*)pt_malloc((size_t)cap);
        GMString* r;
        out[len++] = '['; out[len++] = ' ';
        for (i = 0; i < v.u.a->len; i++) {
            GMString* e = v_to_gms(v.u.a->d[i]);
            while (len + e->len + 4 >= cap) { cap *= 2; out = (char*)pt_realloc(out, (size_t)cap); }
            if (i) out[len++] = ',';
            memcpy(out + len, e->s, (size_t)e->len); len += e->len;
            v_decref(v_str_take(e));
        }
        while (len + 3 >= cap) { cap *= 2; out = (char*)pt_realloc(out, (size_t)cap); }
        out[len++] = ' '; out[len++] = ']';
        r = gms_new(out, len); free(out);
        return r;
    }
    case VT_STRUCT: {
        /* "{ a : 1, b : x }" como o GM; métodos e aninhamento profundo abreviados */
        static int depth;
        VarMap* m = &v.u.o->vars;
        int cap = 128, len = 0, first = 1;
        uint32_t i;
        char* out;
        GMString* r;
        if (depth > 2) { strcpy(buf, "{ ... }"); break; }
        depth++;
        out = (char*)pt_malloc((size_t)cap);
        out[len++] = '{';
        for (i = 0; i < m->cap; i++) {
            const char* k;
            GMString* e;
            int kl;
            if (m->keys[i] < 0) continue;
            k = names_get(m->keys[i]); kl = (int)strlen(k);
            e = m->vals[i].t == VT_METHOD ? gms_new("function", 8) : v_to_gms(m->vals[i]);
            while (len + kl + e->len + 8 >= cap) { cap *= 2; out = (char*)pt_realloc(out, (size_t)cap); }
            len += sprintf(out + len, "%s %s : ", first ? "" : ",", k);
            memcpy(out + len, e->s, (size_t)e->len); len += e->len;
            first = 0;
            v_decref(v_str_take(e));
        }
        while (len + 3 >= cap) { cap *= 2; out = (char*)pt_realloc(out, (size_t)cap); }
        out[len++] = ' '; out[len++] = '}';
        r = gms_new(out, len); free(out);
        depth--;
        return r;
    }
    case VT_METHOD: snprintf(buf, sizeof buf, "function %d", v.u.m->fun); break;
    default: strcpy(buf, "?"); break;
    }
    return gms_new(buf, (int)strlen(buf));
}

const char* v_type_name(Value v) {
    switch (v.t) {
    case VT_REAL: return "number";
    case VT_STRING: return "string";
    case VT_ARRAY: return "array";
    case VT_PTR: return "ptr";
    case VT_STRUCT: return "struct";
    case VT_INT32: return "int32";
    case VT_INT64: return "int64";
    case VT_BOOL: return "bool";
    case VT_METHOD: return "method";
    default: return "undefined";
    }
}

/* =================================================================== VarMap */
#define VM_EMPTY (-1)
#define VM_TOMB  (-2)

void vm_map_init(VarMap* m) { m->keys = NULL; m->vals = NULL; m->cap = 0; m->count = 0; m->inl = 0; }
/* Mapa com memória inicial fornecida (cap potência de 2): sem malloc até encher. Usado nas
 * variáveis locais de cada chamada (no PPU do PS3, malloc/free por chamada pesavam). */
void vm_map_init_inline(VarMap* m, int32_t* keys, Value* vals, uint32_t cap) {
    uint32_t i;
    m->keys = keys; m->vals = vals; m->cap = cap; m->count = 0; m->inl = 1;
    for (i = 0; i < cap; i++) keys[i] = VM_EMPTY;
}

void vm_map_free(VarMap* m) {
    uint32_t i;
    for (i = 0; i < m->cap; i++) if (m->keys[i] >= 0) v_decref(m->vals[i]);
    if (!m->inl) { free(m->keys); free(m->vals); }
    vm_map_init(m);
}

PT_INLINE uint32_t key_hash(int32_t k) { return (uint32_t)k * 2654435761u; }

Value* vm_map_find(VarMap* m, int32_t key) {
    uint32_t i, mask;
    if (!m->cap) return NULL;
    mask = m->cap - 1;
    i = key_hash(key) & mask;
    for (;;) {
        int32_t k = m->keys[i];
        if (k == key) return &m->vals[i];
        if (k == VM_EMPTY) return NULL;
        i = (i + 1) & mask;
    }
}

static void vm_map_grow(VarMap* m) {
    uint32_t oc = m->cap, i;
    int32_t* ok = m->keys;
    Value* ov = m->vals;
    m->cap = oc ? oc * 2 : 16;
    m->keys = (int32_t*)pt_malloc(sizeof(int32_t) * m->cap);
    m->vals = (Value*)pt_malloc(sizeof(Value) * m->cap);
    for (i = 0; i < m->cap; i++) m->keys[i] = VM_EMPTY;
    m->count = 0;
    for (i = 0; i < oc; i++) {
        if (ok[i] >= 0) {
            uint32_t mask = m->cap - 1, j = key_hash(ok[i]) & mask;
            while (m->keys[j] != VM_EMPTY) j = (j + 1) & mask;
            m->keys[j] = ok[i]; m->vals[j] = ov[i]; m->count++;
        }
    }
    if (!m->inl) { free(ok); free(ov); }
    m->inl = 0;
}

Value* vm_map_slot(VarMap* m, int32_t key) {
    Value* f = vm_map_find(m, key);
    uint32_t i, mask;
    if (f) return f;
    if ((m->count + 1) * 4 >= m->cap * 3) vm_map_grow(m);
    mask = m->cap - 1;
    i = key_hash(key) & mask;
    while (m->keys[i] >= 0) i = (i + 1) & mask;
    m->keys[i] = key;
    m->vals[i] = v_undef();
    m->count++;
    return &m->vals[i];
}

int vm_map_remove(VarMap* m, int32_t key) {
    Value* f = vm_map_find(m, key);
    if (!f) return 0;
    v_decref(*f);
    m->keys[f - m->vals] = VM_TOMB;
    /* tombstone conta como ocupado até o próximo grow; count não muda */
    return 1;
}
