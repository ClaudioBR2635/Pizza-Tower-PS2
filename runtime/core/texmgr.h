/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef PT_TEXMGR_H
#define PT_TEXMGR_H

#include "common.h"

typedef struct GfxTex GfxTex;

void tex_init(int64_t budget_bytes);
GfxTex* tex_page(int page);
void tex_frame_end(void);
void tex_stats(int* loaded_mb, int* loads, int* evictions);
void tex_flush_all(void);
void tex_request(int page);    /* troca de room: pede a página à thread de carregamento (sem esperar) */
void tex_prefetch(int page);   /* texture_prefetch do jogo (respeita o orçamento) */
void tex_flush(int page);
/* carregamento de páginas .dxt em segundo plano (pop-in em vez de travar; ver texmgr.c) */
void tex_use_async(int on);
void tex_room_start(void);   /* começo de room: cargas na hora por alguns frames */      /* texture_flush do jogo */
void tex_use_dxt(int on);   /* prefere tex/NNN.dxt (DXT5, gerado por tools/texconv) */
uint8_t* qoi_gm_decode(const uint8_t* b, size_t size, int* w, int* h);
/* página em RGBA exato (decodificada do QOI), para a troca de paleta na GPU. Com a thread de
 * carregamento, a primeira chamada só pede e devolve NULL; depois de pronta, tex_page também passa
 * a devolvê-la (melhor que o DXT) e o DXT da página é liberado. */
GfxTex* tex_page_exact(int page);

#endif
