/* SPDX-License-Identifier: GPL-3.0-or-later
 * Dados do pacote numa pasta ou num .zip. Ver vfs.h. */
#include "vfs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

typedef struct { char* name; uint64_t off, csize, usize; int method; } ZEntry;

static char g_root[600];
static int g_zip;
static PlatFile* g_zf;   /* leitura com offset de 64 bits pela plataforma (no PS3, direto no lv2) */
static PlatFile* g_zf_bg; /* arquivo do zip da thread de fundo */
static PlatFile* g_zf_au; /* arquivo do zip da thread de carregamento de áudio */
static PlatFile* g_zf_sp; /* arquivo do zip da thread da paleta por software */
static ZEntry* g_ent;
static char g_err[200];
static int g_nent;
static int* g_hash;
static int g_hcap;
static char g_prefix[256];   /* subpasta dentro do zip onde está game.ptp ("" ou "pkg/") */

const char* vfs_root(void) { return g_root; }
const char* vfs_error(void) { return g_err; }
int vfs_is_zip(void) { return g_zip; }

/* ---- bytes little-endian do formato zip (independe da ordem de bytes da CPU) ---- */
static uint32_t le16(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8); }
static uint32_t le32(const uint8_t* p) { return le16(p) | (le16(p + 2) << 16); }
static uint64_t le64(const uint8_t* p) { return (uint64_t)le32(p) | ((uint64_t)le32(p + 4) << 32); }

static int fseek64(FILE* f, uint64_t off) {
#ifdef _WIN32
    return _fseeki64(f, (long long)off, SEEK_SET);
#else
    return fseeko(f, (off_t)off, SEEK_SET);
#endif
}
static uint64_t fsize64(FILE* f) {
#ifdef _WIN32
    _fseeki64(f, 0, SEEK_END);
    return (uint64_t)_ftelli64(f);
#else
    fseeko(f, 0, SEEK_END);
    return (uint64_t)ftello(f);
#endif
}

static void norm(char* s) { for (; *s; s++) if (*s == '\\') *s = '/'; }
static int ends_with_ci(const char* s, const char* suf) {
    size_t a = strlen(s), b = strlen(suf), i;
    if (a < b) return 0;
    for (i = 0; i < b; i++) {
        char x = s[a - b + i], y = suf[i];
        if (x >= 'A' && x <= 'Z') x = (char)(x + 32);
        if (x != y) return 0;
    }
    return 1;
}

static uint32_t hstr(const char* s) { uint32_t h = 2166136261u; while (*s) h = (h ^ (uint8_t)*s++) * 16777619u; return h; }
static int zfind(const char* name) {
    uint32_t i;
    if (!g_hcap) return -1;
    for (i = hstr(name) & (uint32_t)(g_hcap - 1); g_hash[i] >= 0; i = (i + 1) & (uint32_t)(g_hcap - 1))
        if (!strcmp(g_ent[g_hash[i]].name, name)) return g_hash[i];
    return -1;
}

static void zip_close(void) {
    int i;
    if (g_zf) plat_file_close(g_zf);
    g_zf = NULL;
    if (g_zf_bg) plat_file_close(g_zf_bg);
    g_zf_bg = NULL;
    if (g_zf_au) plat_file_close(g_zf_au);
    g_zf_au = NULL;
    if (g_zf_sp) plat_file_close(g_zf_sp);
    g_zf_sp = NULL;
    for (i = 0; i < g_nent; i++) free(g_ent[i].name);
    free(g_ent); free(g_hash);
    g_ent = NULL; g_hash = NULL; g_nent = g_hcap = 0;
    g_prefix[0] = 0;
}

static int zip_open(const char* path) {
    static uint8_t tail[65557];   /* estático: a pilha da thread principal do PS3 é pequena */
    uint8_t* cd = NULL;
    uint64_t size, tpos, cdoff, cdsize, nent;
    size_t tlen, i;
    long e = -1;
    const uint8_t* p;
    PlatFile* f;
#define ZFAIL(...) do { snprintf(g_err, sizeof g_err, __VA_ARGS__); pt_log("zip: %s: %s", path, g_err); \
                        free(cd); plat_file_close(f); return 0; } while (0)
    g_err[0] = 0;
    f = plat_file_open(path);
    if (!f) { snprintf(g_err, sizeof g_err, "não consegui abrir o arquivo"); pt_log("zip: %s: %s", path, g_err); return 0; }
    size = plat_file_size(f);
    pt_log("zip: %s tem %llu bytes", path, (unsigned long long)size);
    tlen = size < sizeof tail ? (size_t)size : sizeof tail;
    tpos = size - tlen;
    if (tlen < 22) ZFAIL("arquivo pequeno demais (%llu bytes)", (unsigned long long)size);
    if (!plat_file_read_at(f, tpos, tail, tlen)) ZFAIL("falha ao ler o fim do arquivo (%.2f GB)", size / 1073741824.0);
    for (i = tlen - 22 + 1; i-- > 0;) if (le32(tail + i) == 0x06054b50) { e = (long)i; break; }
    if (e < 0) ZFAIL("fim do zip não encontrado: cópia incompleta? (%.2f GB)", size / 1073741824.0);
    nent = le16(tail + e + 10); cdsize = le32(tail + e + 12); cdoff = le32(tail + e + 16);
    if (nent == 0xFFFF || cdoff == 0xFFFFFFFFu || cdsize == 0xFFFFFFFFu) {   /* zip64 */
        uint8_t z[56];
        if (e < 20 || le32(tail + e - 20) != 0x07064b50) ZFAIL("zip64 sem localizador");
        if (!plat_file_read_at(f, le64(tail + e - 20 + 8), z, 56) || le32(z) != 0x06064b50) ZFAIL("zip64: registro final ilegível");
        nent = le64(z + 32); cdsize = le64(z + 40); cdoff = le64(z + 48);
    }
    if (cdsize > 64u << 20 || nent > 1000000 || cdoff + cdsize > size) ZFAIL("diretório inválido (%llu entradas)", (unsigned long long)nent);
    cd = (uint8_t*)pt_malloc((size_t)cdsize + 1);
    if (!plat_file_read_at(f, cdoff, cd, (size_t)cdsize)) ZFAIL("falha ao ler o diretório do zip");
    if (le32(cd) != 0x02014b50) ZFAIL("diretório do zip corrompido");
#undef ZFAIL
    zip_close();
    g_ent = (ZEntry*)pt_calloc((size_t)nent + 1, sizeof(ZEntry));
    for (p = cd; p + 46 <= cd + cdsize && le32(p) == 0x02014b50 && (uint64_t)g_nent < nent;) {
        uint32_t nl = le16(p + 28), xl = le16(p + 30), cl = le16(p + 32);
        ZEntry* z = &g_ent[g_nent];
        const uint8_t* x;
        if (p + 46 + nl + xl > cd + cdsize) break;
        z->method = (int)le16(p + 10);
        z->csize = le32(p + 20); z->usize = le32(p + 24); z->off = le32(p + 42);
        for (x = p + 46 + nl; x + 4 <= p + 46 + nl + xl;) {   /* campo extra zip64 */
            uint32_t id = le16(x), sz = le16(x + 2);
            const uint8_t* v = x + 4;
            if (id == 1) {
                if (z->usize == 0xFFFFFFFFu) { z->usize = le64(v); v += 8; }
                if (z->csize == 0xFFFFFFFFu) { z->csize = le64(v); v += 8; }
                if (z->off == 0xFFFFFFFFu) { z->off = le64(v); }
            }
            x += 4 + sz;
        }
        z->name = (char*)pt_malloc(nl + 1);
        memcpy(z->name, p + 46, nl); z->name[nl] = 0;
        norm(z->name);
        p += 46 + nl + xl + cl;
        if (nl && z->name[nl - 1] == '/') { free(z->name); continue; }   /* pasta */
        g_nent++;
    }
    free(cd);
    for (g_hcap = 16; g_hcap < g_nent * 2; g_hcap <<= 1) {}
    g_hash = (int*)pt_malloc(sizeof(int) * (size_t)g_hcap);
    memset(g_hash, 0xff, sizeof(int) * (size_t)g_hcap);
    for (i = 0; i < (size_t)g_nent; i++) {
        uint32_t h = hstr(g_ent[i].name) & (uint32_t)(g_hcap - 1);
        while (g_hash[h] >= 0) h = (h + 1) & (uint32_t)(g_hcap - 1);
        g_hash[h] = (int)i;
    }
    g_zf = f;
    /* game.ptp na raiz ou numa subpasta (zip feito a partir da pasta pkg/) */
    if (zfind("game.ptp") < 0) {
        int best = -1;
        for (i = 0; i < (size_t)g_nent; i++) {
            size_t l = strlen(g_ent[i].name);
            if (l > 9 && !strcmp(g_ent[i].name + l - 9, "/game.ptp") && (best < 0 || l < strlen(g_ent[best].name))) best = (int)i;
        }
        if (best < 0) {
            snprintf(g_err, sizeof g_err, "%d arquivos, mas nenhum game.ptp", g_nent);
            pt_log("zip: %s: %s", path, g_err);
            zip_close();
            return 0;
        }
        snprintf(g_prefix, sizeof g_prefix, "%.*s", (int)(strlen(g_ent[best].name) - 8), g_ent[best].name);
    }
    pt_log("zip: %s, %d arquivos%s%s", path, g_nent, g_prefix[0] ? ", subpasta " : "", g_prefix);
    return 1;
}

int vfs_mount(const char* path) {
    char p[700];
    FILE* f;
    if (ends_with_ci(path, ".zip")) {
        if (!zip_open(path)) return 0;
        snprintf(g_root, sizeof g_root, "%s", path);
        norm(g_root);
        g_zip = 1;
        return 1;
    }
    snprintf(p, sizeof p, "%s/game.ptp", path);
    f = fopen(p, "rb");
    if (!f) return 0;
    fclose(f);
    zip_close();
    snprintf(g_root, sizeof g_root, "%s", path);
    norm(g_root);
    g_zip = 0;
    return 1;
}

/* caminho dentro do zip montado, ou NULL se o caminho é de fora */
static const char* zrel(const char* path, char* buf, size_t n) {
    size_t rl = strlen(g_root);
    char tmp[1200];
    if (!g_zip) return NULL;
    snprintf(tmp, sizeof tmp, "%s", path);
    norm(tmp);
    if (strncmp(tmp, g_root, rl) || (tmp[rl] != '/' && tmp[rl] != 0)) return NULL;
    snprintf(buf, n, "%s%s", g_prefix, tmp[rl] ? tmp + rl + 1 : "");
    return buf;
}

static uint8_t* read_impl(PlatFile* zf, int bg, const char* path, size_t* n) {
    char rel[1200];
    uint8_t* out;
    if (zrel(path, rel, sizeof rel)) {
        int k = zfind(rel);
        uint8_t lh[30];
        ZEntry* z;
        uint64_t data;
        if (k < 0) return NULL;
        z = &g_ent[k];
        if (!plat_file_read_at(zf, z->off, lh, 30) || le32(lh) != 0x04034b50) { if (!bg) pt_log("zip: %s: cabeçalho ilegível", rel); return NULL; }
        data = z->off + 30 + le16(lh + 26) + le16(lh + 28);
        out = (uint8_t*)pt_malloc((size_t)z->usize + 1);
        if (z->method == 0) {
            if (!plat_file_read_at(zf, data, out, (size_t)z->usize)) { if (!bg) pt_log("zip: falha ao ler %s", rel); free(out); return NULL; }
        } else if (z->method == 8) {
            uint8_t* c = (uint8_t*)pt_malloc((size_t)z->csize + 1);
            long r;
            if (!plat_file_read_at(zf, data, c, (size_t)z->csize)) { if (!bg) pt_log("zip: falha ao ler %s", rel); free(c); free(out); return NULL; }
            r = vfs_inflate(c, (size_t)z->csize, out, (size_t)z->usize);
            free(c);
            if (r != (long)z->usize) { if (!bg) pt_log("zip: %s corrompido", rel); free(out); return NULL; }
        } else {
            if (!bg) pt_log_once(rel, "zip: %s usa compressão %d (não suportada)", rel, z->method);
            free(out);
            return NULL;
        }
        out[z->usize] = 0;
        if (n) *n = (size_t)z->usize;
        return out;
    } else {
        FILE* f = fopen(path, "rb");
        uint64_t sz;
        if (!f) return NULL;
        sz = fsize64(f);
        fseek64(f, 0);
        out = (uint8_t*)pt_malloc((size_t)sz + 1);
        if (fread(out, 1, (size_t)sz, f) != (size_t)sz) { fclose(f); free(out); return NULL; }
        fclose(f);
        out[sz] = 0;
        if (n) *n = (size_t)sz;
        return out;
    }
}

uint8_t* vfs_read(const char* path, size_t* n) { return read_impl(g_zf, 0, path, n); }

/* Para a thread de carregamento em segundo plano: mesma leitura, com um arquivo do zip aberto só
 * para ela (a posição de leitura não é compartilhada com a thread principal) e sem log. */
uint8_t* vfs_read_bg(const char* path, size_t* n) {
    if (g_zip && !g_zf_bg) g_zf_bg = plat_file_open(g_root);
    if (g_zip && !g_zf_bg) return NULL;
    return read_impl(g_zf_bg, 1, path, n);
}

/* idem, para a thread de carregamento de áudio (outro arquivo aberto) */
uint8_t* vfs_read_au(const char* path, size_t* n) {
    if (g_zip && !g_zf_au) g_zf_au = plat_file_open(g_root);
    if (g_zip && !g_zf_au) return NULL;
    return read_impl(g_zf_au, 1, path, n);
}

/* idem, para a thread da paleta por software */
uint8_t* vfs_read_sp(const char* path, size_t* n) {
    if (g_zip && !g_zf_sp) g_zf_sp = plat_file_open(g_root);
    if (g_zip && !g_zf_sp) return NULL;
    return read_impl(g_zf_sp, 1, path, n);
}

/* tamanho do arquivo sem ler (no zip, pelo diretório central); -1 se não existir */
long vfs_size(const char* path) {
    char rel[1200];
    FILE* f;
    long n;
    if (zrel(path, rel, sizeof rel)) { int k = zfind(rel); return k < 0 ? -1 : (long)g_ent[k].usize; }
    f = fopen(path, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END); n = ftell(f); fclose(f);
    return n;
}

int vfs_exists(const char* path) {
    char rel[1200];
    FILE* f;
    if (zrel(path, rel, sizeof rel)) return zfind(rel) >= 0;
    f = fopen(path, "rb");
    if (f) fclose(f);
    return f != NULL;
}

int vfs_list(const char* dir, PlatDirCb cb, void* ud) {
    char rel[1200];
    size_t rl;
    int i, j, found = 0;
    if (!zrel(dir, rel, sizeof rel)) return plat_dir_list(dir, cb, ud);
    rl = strlen(rel);
    if (rl && rel[rl - 1] != '/') { rel[rl++] = '/'; rel[rl] = 0; }
    for (i = 0; i < g_nent; i++) {
        const char* n = g_ent[i].name;
        const char* sl;
        if (strncmp(n, rel, rl)) continue;
        found = 1;
        n += rl;
        sl = strchr(n, '/');
        if (!sl) { cb(n, 0, ud); continue; }
        {   /* subpasta: informa só na primeira entrada dela */
            char sub[256];
            int seen = 0;
            snprintf(sub, sizeof sub, "%.*s", (int)(sl - n), n);
            for (j = 0; j < i && !seen; j++)
                seen = !strncmp(g_ent[j].name, rel, rl) && !strncmp(g_ent[j].name + rl, sub, strlen(sub)) &&
                       g_ent[j].name[rl + strlen(sub)] == '/';
            if (!seen) cb(sub, 1, ud);
        }
    }
    return found;
}

char* vfs_gets(char* line, int n, const char** cur) {
    int i = 0;
    const char* s = *cur;
    if (!s || !*s || n < 2) return NULL;
    while (*s && i < n - 1) { line[i++] = *s; if (*s++ == '\n') break; }
    line[i] = 0;
    *cur = s;
    return line;
}

/* vfs_inflate: runtime/core/inflate.c */
