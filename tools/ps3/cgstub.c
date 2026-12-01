/* SPDX-License-Identifier: GPL-3.0-or-later
 * libCg.so vazia para o cgcomp do PSL1GHT. No modo -a (entrada em assembly NV40) o cgcomp
 * carrega a libCg da NVIDIA mas não chama nada dela; o Cg Toolkit não está mais disponível,
 * então os shaders do PS3 são escritos em assembly e esta biblioteca basta. */
#include <stdio.h>
#include <stdlib.h>
static void die(void) { fprintf(stderr, "cgstub: compilador Cg indisponível (use -a)\n"); exit(1); }
void* cgCreateContext(void) { die(); return 0; }
void* cgCreateProgramFromFile(void* a, int b, const char* c, int d, const char* e, const char** f) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; die(); return 0; }
void cgDestroyContext(void* a) { (void)a; }
const char* cgGetLastListing(void* a) { (void)a; return ""; }
const char* cgGetProgramString(void* a, int b) { (void)a; (void)b; die(); return 0; }
