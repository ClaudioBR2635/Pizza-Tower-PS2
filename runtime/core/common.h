/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef PT_COMMON_H
#define PT_COMMON_H

#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#ifdef _MSC_VER
#define PT_INLINE static __inline
#else
#define PT_INLINE static inline
#endif

/* ---- log ---------------------------------------------------------------
 * Tudo passa por pt_log, que grava em arquivo (no PS3 não há console) e,
 * no PC, também no stderr. */
void pt_log_open(const char* path);
void pt_log(const char* fmt, ...);
void pt_log_lazy(int on);   /* 1 = log em buffer (descer com pt_log_flush) */
void pt_log_flush(void);
void pt_fatal(const char* fmt, ...);
extern char pt_fatal_msg[256];
extern void (*pt_fatal_hook)(void);   /* chamado antes de sair (tela de erro) */
/* Loga a mensagem só na primeira vez que a chave aparece. */
void pt_log_once(const char* key, const char* fmt, ...);

void* pt_malloc(size_t n);
void pt_on_low_memory(void (*fn)(void));
void pt_release_caches(void);   /* esvazia já os caches registrados */   /* chamado quando um malloc falha, antes de tentar de novo */
void* pt_calloc(size_t n, size_t sz);
void* pt_realloc(void* p, size_t n);

#endif
