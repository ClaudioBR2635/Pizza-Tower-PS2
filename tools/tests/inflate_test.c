/* SPDX-License-Identifier: GPL-3.0-or-later
 * Teste do descompressor (runtime/core/inflate.c): para cada par NOME.raw (deflate puro) +
 * NOME.orig da pasta dada, descomprime e compara byte a byte. Mede o tempo.
 * Gerar os pares: python tools/tests/inflate_test.py PASTA (comprime arquivos do pacote). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../../runtime/core/vfs.h"

static unsigned char* rd(const char* p, size_t* n) {
    FILE* f = fopen(p, "rb");
    unsigned char* b;
    long s;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); s = ftell(f); fseek(f, 0, SEEK_SET);
    b = (unsigned char*)malloc((size_t)s + 1);
    *n = fread(b, 1, (size_t)s, f);
    fclose(f);
    return b;
}

int main(int argc, char** argv) {
    int i, bad = 0, ok = 0;
    double t = 0;
    for (i = 2; i < argc; i++) {
        char p1[1024], p2[1024];
        size_t nr, no;
        unsigned char *r, *o, *out;
        long got;
        clock_t c0;
        snprintf(p1, sizeof p1, "%s/%s.raw", argv[1], argv[i]);
        snprintf(p2, sizeof p2, "%s/%s.orig", argv[1], argv[i]);
        r = rd(p1, &nr); o = rd(p2, &no);
        if (!r || !o) { printf("faltou %s\n", argv[i]); bad++; continue; }
        out = (unsigned char*)malloc(no + 1);
        c0 = clock();
        got = vfs_inflate(r, nr, out, no);
        t += (double)(clock() - c0) / CLOCKS_PER_SEC;
        if (got != (long)no || memcmp(out, o, no)) { printf("ERRO %s (%ld de %zu)\n", argv[i], got, no); bad++; }
        else ok++;
        free(r); free(o); free(out);
    }
    printf("%d ok, %d com erro, %.3f s descomprimindo\n", ok, bad, t);
    return bad != 0;
}
