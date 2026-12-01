/* SPDX-License-Identifier: GPL-3.0-or-later
 * Interpretador do bytecode v17 (formato resolvido pelo conversor). */
#ifndef PT_VM_H
#define PT_VM_H

#include "common.h"
#include "value.h"
#include "inst.h"

typedef struct Frame {
    int code;
    GMObj* self;
    GMObj* other;
    Value* args;
    int argc;
    VarMap locals;
    int ev_obj, ev_type;      /* contexto de evento (event_inherited) */
    uint32_t ev_sub;
    struct Frame* parent;
    /* memória do próprio frame (pilha) para o caso comum: sem malloc por chamada */
    uint8_t args_inl;          /* args aponta para abuf */
    Value abuf[8];
    int32_t lkeys[16];
    Value lvals[16];
} Frame;

/* Executa um código. self/other podem ser instância, struct ou global.
 * Devolve o valor de retorno (com referência). */
Value vm_run(int code, GMObj* self, GMObj* other, int argc, Value* argv);
Value vm_run_event(int code, Instance* self, Instance* other, int ev_obj, int ev_type, uint32_t ev_sub);

/* Chama um valor chamável (método, índice de função). */
Value vm_call_value(Value fn, GMObj* self, GMObj* other, int argc, Value* argv);

GMObj* vm_statics(int code);   /* struct de statics de uma função */

extern Frame* g_frame;        /* frame atual (para built-ins) */
extern int32_t g_array_owner; /* setowner */

/* Built-ins */
typedef Value (*BuiltinFn)(int argc, Value* argv);
int builtin_find(const char* name);
BuiltinFn builtin_fn(int id);
const char* builtin_name(int id);
Value builtin_call(int id, int argc, Value* argv);
void vm_prof_report(void);   /* PS3: loga os códigos/built-ins mais caros dos últimos segundos */
void builtins_resolve(void);  /* liga FUN -> built-in */

/* Helpers para built-ins */
GMObj* vm_self(void);
GMObj* vm_other(void);
Instance* vm_self_inst(void);   /* NULL se self não for instância */
PT_INLINE Instance* obj_as_inst(GMObj* o) { return (o && o->kind == OBJ_INSTANCE) ? (Instance*)o : NULL; }

/* Converte um valor de "alvo" (id, objeto, self=-1, other=-2 ...) numa lista de alvos.
 * Retorna quantos foram escritos em out (até cap). */
int vm_resolve_targets(Value target, GMObj** out, int cap);
Value vm_obj_value(GMObj* o);   /* instância -> id real; struct -> struct; global -> -5 */

/* Variáveis por nome (variable_instance_get etc.) */
Value obj_get_var(GMObj* o, int slot);
void obj_set_var(GMObj* o, int slot, Value v);   /* não assume a referência */

#endif
