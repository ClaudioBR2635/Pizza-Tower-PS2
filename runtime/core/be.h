/* SPDX-License-Identifier: GPL-3.0-or-later
 * Leitura de dados big-endian do pacote convertido.
 * ÚNICO lugar do projeto que lida com ordem de bytes: use sempre estes helpers. */
#ifndef PT_BE_H
#define PT_BE_H

#include "common.h"

PT_INLINE uint16_t be_u16(const uint8_t* p) { return (uint16_t)((p[0] << 8) | p[1]); }
PT_INLINE uint32_t be_u32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}
PT_INLINE int32_t be_i32(const uint8_t* p) { return (int32_t)be_u32(p); }
PT_INLINE uint64_t be_u64(const uint8_t* p) { return ((uint64_t)be_u32(p) << 32) | be_u32(p + 4); }
PT_INLINE int64_t be_i64(const uint8_t* p) { return (int64_t)be_u64(p); }
PT_INLINE float be_f32(const uint8_t* p) {
    uint32_t u = be_u32(p); float f; memcpy(&f, &u, 4); return f;
}
PT_INLINE double be_f64(const uint8_t* p) {
    uint64_t u = be_u64(p); double d; memcpy(&d, &u, 8); return d;
}
/* Reinterpreta um u32 já lido como float (campos f32 dentro de registros u32). */
PT_INLINE float u32_as_f32(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }

#endif
