/* SPDX-License-Identifier: GPL-3.0-or-later
 * Helpers comuns das funções built-in. */
#ifndef PT_BI_H
#define PT_BI_H

#include "../core/common.h"
#include "../core/value.h"
#include "../core/vm.h"
#include "../core/pkg.h"
#include "../core/inst.h"
#include "../core/game.h"
#include "../core/names.h"

typedef struct { const char* name; BuiltinFn fn; } BuiltinEntry;

#define BI(n) static Value bi_##n(int argc, Value* argv)
#define REG(n) { #n, bi_##n }
#define REGN(str, n) { str, bi_##n }
#define UNUSED_ARGS (void)argc; (void)argv

PT_INLINE double AR(int argc, Value* argv, int i) { return i < argc ? v_to_real(argv[i]) : 0.0; }
PT_INLINE int32_t AI(int argc, Value* argv, int i) { return i < argc ? v_to_int(argv[i]) : 0; }
PT_INLINE int AB(int argc, Value* argv, int i) { return i < argc ? v_to_bool(argv[i]) : 0; }
PT_INLINE Value AV(int argc, Value* argv, int i) { return i < argc ? argv[i] : v_undef(); }
/* Texto do argumento; números viram texto num buffer rotativo. */
const char* AS(int argc, Value* argv, int i);

#define R_REAL(x) return v_real((double)(x))
#define R_BOOL(x) return v_bool((x) ? 1 : 0)
#define R_UNDEF return v_undef()

/* recursos com handle (ds_*, buffers ...) */
Instance* bi_target_inst(Value v);   /* id/objeto/self -> primeira instância */

/* estado de entrada (bi_io.c) */
void input_frame_begin(void);

#endif
