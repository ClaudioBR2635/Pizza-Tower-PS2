/* SPDX-License-Identifier: GPL-3.0-or-later
 * Troca de paleta por software (backends sem shaders). Ver softpal.c. */
#ifndef PT_SOFTPAL_H
#define PT_SOFTPAL_H

#include "common.h"
#include "pkg.h"

typedef struct GfxTex GfxTex;

void softpal_begin(void);
void softpal_end(void);
int softpal_active(void);
void softpal_set_uvs(float u0, float v0, float u1, float v1);
void softpal_set_index(float i);
void softpal_set_texel(float tx, float ty);
void softpal_set_palette_page(int page);
/* textura com a região da TPAG já recolorida (UV 0..1 = a região inteira), ou NULL */
GfxTex* softpal_region(int tpag_index);
void softpal_use_async(int on);
void softpal_flush_regions(void);   /* solta as texturas recoloridas (memória de vídeo) */
int softpal_gpu_params(int* palpage, float* p, float* nrows);   /* 1 = paleta ativa (ver gfx_palswap) */   /* recoloração numa thread (PS3): o frame não espera */

#endif
