/* SPDX-License-Identifier: GPL-3.0-or-later
 * Valores dinâmicos do GML: real, string, array, struct, método etc.
 * Memória por contagem de referências (ciclos vazam; aceitável por enquanto). */
#ifndef PT_VALUE_H
#define PT_VALUE_H

#include "common.h"

typedef enum {
    VT_UNDEF = 0,
    VT_REAL,
    VT_STRING,
    VT_ARRAY,
    VT_PTR,
    VT_STRUCT,
    VT_INT32,
    VT_INT64,
    VT_BOOL,
    VT_METHOD
} VType;

typedef struct GMString GMString;
typedef struct GMArray GMArray;
typedef struct GMObj GMObj;
typedef struct GMMethod GMMethod;

typedef struct Value {
    uint32_t t;
    union {
        double r;
        int32_t i;
        int64_t l;
        GMString* s;
        GMArray* a;
        GMObj* o;
        GMMethod* m;
        void* p;
    } u;
} Value;

struct GMString {
    int32_t rc;    /* < 0: imortal (strings do pacote) */
    int32_t len;
    int32_t ascii; /* 0 ainda não visto, 1 só ASCII (índice de caractere = de byte), 2 tem UTF-8 */
    char s[1];     /* termina em NUL */
};

struct GMArray {
    int32_t rc;
    int32_t owner;  /* copy-on-write: dono atual (setowner) */
    int32_t len, cap;
    Value* d;
};

/* Tabela de variáveis com chave inteira (var_id). Endereçamento aberto. */
typedef struct VarMap {
    int32_t* keys;   /* -1 = vazio */
    Value* vals;
    uint32_t cap, count;
    uint8_t inl;     /* keys/vals são de quem criou o mapa (ex.: locais na pilha do frame) */
} VarMap;

enum { OBJ_STRUCT = 0, OBJ_INSTANCE = 1, OBJ_GLOBAL = 2 };

/* Base comum de struct, instância e global. */
struct GMObj {
    int32_t rc;       /* só structs usam; instâncias pertencem à lista de instâncias */
    uint8_t kind;
    VarMap vars;
    GMObj* statics;   /* cadeia de statics (construtores / funções) */
    int32_t ctor;     /* código do construtor, -1 se não houver */
    uint8_t is_static; /* struct de statics de uma função */
};

/* Função chamável: script (código) ou built-in, com self opcional. */
struct GMMethod {
    int32_t rc;
    int32_t code;     /* id do código, ou -1 */
    int32_t builtin;  /* id do built-in, ou -1 */
    int32_t fun;      /* índice em FUN (para nome / script_get_name) */
    Value self;       /* VT_UNDEF = sem self (usa o atual) */
};

/* ---- construtores ---- */
PT_INLINE Value v_undef(void) { Value v; v.t = VT_UNDEF; v.u.l = 0; return v; }
PT_INLINE Value v_real(double d) { Value v; v.t = VT_REAL; v.u.r = d; return v; }
PT_INLINE Value v_int(int32_t i) { Value v; v.t = VT_INT32; v.u.l = 0; v.u.i = i; return v; }
PT_INLINE Value v_int64(int64_t l) { Value v; v.t = VT_INT64; v.u.l = l; return v; }
PT_INLINE Value v_bool(int b) { Value v; v.t = VT_BOOL; v.u.l = 0; v.u.i = b ? 1 : 0; return v; }
PT_INLINE Value v_ptr(void* p) { Value v; v.t = VT_PTR; v.u.l = 0; v.u.p = p; return v; }

Value v_str(const char* s);                 /* copia */
Value v_strn(const char* s, int len);
GMString* gms_new(const char* s, int len);
GMString* gms_immortal(const char* s, int len);
Value v_str_take(GMString* s);              /* assume a referência */

GMArray* arr_new(int cap);
Value v_arr(GMArray* a);                    /* assume a referência */
Value arr_get(GMArray* a, int idx);         /* devolve cópia com ref */
void arr_set(GMArray* a, int idx, Value v); /* assume a referência de v */
GMArray* arr_copy(GMArray* a);

GMObj* obj_new_struct(void);
Value v_struct(GMObj* o);                   /* assume a referência */

GMMethod* method_new(int code, int builtin, int fun, Value self);
Value v_method(GMMethod* m);

/* ---- refcount ---- */
void v_incref(Value v);
void v_decref(Value v);
PT_INLINE Value v_copy(Value v) { v_incref(v); return v; }
PT_INLINE void v_assign(Value* dst, Value src) { v_incref(src); v_decref(*dst); *dst = src; }

/* ---- conversões ---- */
double v_to_real(Value v);
int32_t v_to_int(Value v);
int64_t v_to_int64(Value v);
int v_to_bool(Value v);
int v_is_number(Value v);
/* Converte para texto (como string() do GML). Devolve string com ref. */
GMString* v_to_gms(Value v);
const char* v_type_name(Value v);

/* ---- VarMap ---- */
void vm_map_init(VarMap* m);
void vm_map_init_inline(VarMap* m, int32_t* keys, Value* vals, uint32_t cap);
void vm_map_free(VarMap* m);
Value* vm_map_find(VarMap* m, int32_t key);
Value* vm_map_slot(VarMap* m, int32_t key);  /* cria (undefined) se faltar */
int vm_map_remove(VarMap* m, int32_t key);

#endif
