/* SPDX-License-Identifier: GPL-3.0-or-later
 * plat_file_* com stdio e offsets de 64 bits (PC/Windows e o backend nulo de testes).
 * O PS3 tem a própria versão (lv2) em ps3/main_ps3.c. */
#ifndef _WIN32
#define _FILE_OFFSET_BITS 64
#endif
#include <stdio.h>
#include <stdlib.h>
#include <sys/types.h>
#include "platform.h"

struct PlatFile { FILE* f; uint64_t size; };

static int seek64(FILE* f, uint64_t off, int whence) {
#ifdef _WIN32
    return _fseeki64(f, (long long)off, whence);
#else
    return fseeko(f, (off_t)off, whence);
#endif
}

PlatFile* plat_file_open(const char* path) {
    PlatFile* p;
    FILE* f = fopen(path, "rb");
    if (!f) return NULL;
    p = (PlatFile*)calloc(1, sizeof *p);
    if (!p) { fclose(f); return NULL; }
    p->f = f;
    seek64(f, 0, SEEK_END);
#ifdef _WIN32
    p->size = (uint64_t)_ftelli64(f);
#else
    p->size = (uint64_t)ftello(f);
#endif
    return p;
}
uint64_t plat_file_size(PlatFile* p) { return p ? p->size : 0; }
int plat_file_read_at(PlatFile* p, uint64_t off, void* buf, size_t n) {
    if (!p || off + n > p->size || seek64(p->f, off, SEEK_SET)) return 0;
    return fread(buf, 1, n, p->f) == n;
}
void plat_file_close(PlatFile* p) { if (p) { fclose(p->f); free(p); } }
