/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef PT_JSON_H
#define PT_JSON_H

#include "value.h"
#include "vm.h"

Value json_parse_text(const char* text);
Value json_stringify_value(Value v);

#endif
