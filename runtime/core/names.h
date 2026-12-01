/* SPDX-License-Identifier: GPL-3.0-or-later
 * Nome de variável <-> slot inteiro. Os slots 0..N-1 vêm do VARI (var_id);
 * nomes novos (built-ins usados em structs, variable_struct_set dinâmico) ganham slots >= N. */
#ifndef PT_NAMES_H
#define PT_NAMES_H

#include "common.h"

void names_init(int first_dynamic);
void names_register(const char* name, int slot);
int names_intern(const char* name);   /* cria se faltar */
int names_find(const char* name);     /* -1 se não existir */
const char* names_get(int slot);

#endif
