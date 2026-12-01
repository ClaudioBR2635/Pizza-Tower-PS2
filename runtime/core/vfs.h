/* SPDX-License-Identifier: GPL-3.0-or-later
 * Acesso aos dados do pacote (saída do conversor), numa pasta ou dentro de um .zip.
 *
 * vfs_mount aceita uma pasta com game.ptp ou um .zip que tenha game.ptp (na raiz ou numa
 * única subpasta). Depois do mount, plat_data_dir() deve devolver vfs_root(): os caminhos
 * continuam sendo montados como "<dados>/tex/001.dxt"; se <dados> é um .zip, vfs_read busca
 * a entrada lá dentro. Caminhos fora do .zip (saves) vão direto para o sistema de arquivos.
 *
 * Zip: entradas sem compressão (store, o que tools/make_zip.py gera: leitura direta) ou
 * deflate (zip feito por outro programa; funciona, só é mais lento). Zip64 suportado.
 * Só a thread principal lê arquivos. */
#ifndef PT_VFS_H
#define PT_VFS_H

#include "common.h"
#include "../platform/platform.h"

int vfs_mount(const char* path);          /* 1 = ok (achou game.ptp) */
const char* vfs_root(void);               /* caminho montado ("" se nenhum) */
const char* vfs_error(void);              /* motivo da última falha do vfs_mount num .zip */
int vfs_is_zip(void);

/* arquivo inteiro, alocado com pt_malloc (+1 byte 0 no fim); NULL se não existe */
uint8_t* vfs_read(const char* path, size_t* n);
/* o mesmo, para a thread de carregamento em segundo plano (arquivo do zip próprio, sem log) */
uint8_t* vfs_read_au(const char* path, size_t* n);   /* thread de áudio */
uint8_t* vfs_read_sp(const char* path, size_t* n);   /* thread da paleta */
uint8_t* vfs_read_bg(const char* path, size_t* n);
long vfs_size(const char* path);   /* -1 se não existir */
int vfs_exists(const char* path);
/* como plat_dir_list, também para pastas dentro do .zip */
int vfs_list(const char* dir, PlatDirCb cb, void* ud);

/* próxima linha (com a quebra de linha, como fgets) de um texto lido por vfs_read; NULL no fim */
char* vfs_gets(char* line, int n, const char** cur);

/* descomprime deflate puro (RFC 1951); devolve bytes escritos ou -1 */
long vfs_inflate(const uint8_t* src, size_t slen, uint8_t* dst, size_t dlen);

#endif
