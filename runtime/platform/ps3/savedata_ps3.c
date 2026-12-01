/* SPDX-License-Identifier: GPL-3.0-or-later
 * Saves no "Utilitário de dados salvos" do PS3 (sysutil savedata, sem interface: AutoSave/AutoLoad).
 *
 * O jogo continua lendo e gravando arquivos comuns na pasta de saves (USRDIR/save: opções em
 * saveData.ini, progresso em saves/saveDataN.ini...). Este módulo guarda uma cópia dessa pasta
 * inteira nos Dados salvos do sistema (diretório <TITLEID>-SAVE, arquivo DATA.BIN + ICON0.PNG):
 *   - ao abrir o jogo, se a cópia do sistema existe, ela é restaurada na pasta de saves;
 *   - quando o jogo grava algo (plat_save_changed), a cópia é atualizada ~1,5 s depois (o jogo
 *     costuma gravar vários arquivos seguidos) e também ao sair pelo XMB.
 * Assim o progresso aparece no XMB, pode ser copiado para pendrive e sobrevive a reinstalar ou
 * atualizar o pkg. Se o utilitário falhar, os arquivos da pasta de saves continuam valendo.
 *
 * DATA.BIN (big-endian): "PTSV", u32 versão (1), u32 quantidade; por arquivo: u16 tamanho do
 * nome, nome (relativo, com '/'), u32 tamanho, dados. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sysutil/save.h>
#include <sysmodule/sysmodule.h>
#include <sys/file.h>
#include "../platform.h"
#include "../../core/common.h"

#ifndef PT_TITLE_ID
#define PT_TITLE_ID "PZTW00001"
#endif
#define SAVE_DIRNAME PT_TITLE_ID "-SAVE"
#define MAX_FILES 64
#define MAX_PACK (4u << 20)
#define CONTAINER_DEFAULT 0xFFFFFFFFu   /* SYS_MEMORY_CONTAINER_ID_INVALID: memória padrão do utilitário */

static char g_dir[600];
static int g_ok, g_dirty, g_busy;
static int64_t g_dirty_t;
static uint8_t* g_icon;
static u32 g_icon_size;

/* buffers do utilitário (os campos de ponteiro das estruturas são de 32 bits: memória comum serve) */
static uint8_t* g_pack;
static u32 g_pack_size, g_pack_cap;
static int g_step;
static sysSaveFileStatus g_list[8];

void plat_save_changed(void) {
    g_dirty = 1;
    g_dirty_t = plat_time_us();
}

/* ------------------------------------------------------------- pacote */
static void put32(uint8_t* p, u32 v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static u32 get32(const uint8_t* p) { return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3]; }

static int pack_room(u32 n) {
    if (g_pack_size + n > MAX_PACK) return 0;
    if (g_pack_size + n > g_pack_cap) {
        g_pack_cap = (g_pack_size + n) * 2 + 4096;
        g_pack = (uint8_t*)pt_realloc(g_pack, g_pack_cap);
    }
    return 1;
}

typedef struct { char rel[256]; } WalkCtx;
static u32 g_nfiles;
static void walk(const char* rel);
static void walk_cb(const char* name, int is_dir, void* ud) {
    const WalkCtx* c = (const WalkCtx*)ud;
    char rel[256], full[900];
    FILE* f;
    long n;
    size_t ln;
    if (snprintf(rel, sizeof rel, "%s%s%s", c->rel, c->rel[0] ? "/" : "", name) >= (int)sizeof rel) return;
    if (is_dir) { walk(rel); return; }
    if (!strcmp(rel, "builtins_missing.txt") || g_nfiles >= MAX_FILES) return;
    snprintf(full, sizeof full, "%s/%s", g_dir, rel);
    f = fopen(full, "rb");
    if (!f) return;
    fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
    ln = strlen(rel);
    if (n < 0 || !pack_room((u32)(2 + ln + 4 + (size_t)n))) { fclose(f); return; }
    g_pack[g_pack_size] = (uint8_t)(ln >> 8); g_pack[g_pack_size + 1] = (uint8_t)ln;
    memcpy(g_pack + g_pack_size + 2, rel, ln);
    put32(g_pack + g_pack_size + 2 + ln, (u32)n);
    if (fread(g_pack + g_pack_size + 2 + ln + 4, 1, (size_t)n, f) != (size_t)n) { fclose(f); return; }
    fclose(f);
    g_pack_size += (u32)(2 + ln + 4 + (size_t)n);
    g_nfiles++;
}
static void walk(const char* rel) {
    WalkCtx c;
    char full[900];
    snprintf(c.rel, sizeof c.rel, "%s", rel);
    snprintf(full, sizeof full, "%s%s%s", g_dir, rel[0] ? "/" : "", rel);
    plat_dir_list(full, walk_cb, &c);
}

static int build_pack(void) {
    g_pack_size = 0;
    g_nfiles = 0;
    if (!pack_room(12)) return 0;
    memcpy(g_pack, "PTSV", 4); put32(g_pack + 4, 1);
    g_pack_size = 12;
    walk("");
    put32(g_pack + 8, g_nfiles);
    return g_nfiles > 0;
}

static void mkdirs_for(const char* full) {
    char p[900];
    char* s;
    snprintf(p, sizeof p, "%s", full);
    for (s = p + strlen(g_dir) + 1; (s = strchr(s, '/')) != NULL; s++) { *s = 0; sysLv2FsMkdir(p, 0755); *s = '/'; }
}

static int unpack(const uint8_t* d, u32 n) {
    u32 i, cnt, off = 12;
    if (n < 12 || memcmp(d, "PTSV", 4) || get32(d + 4) != 1) return 0;
    cnt = get32(d + 8);
    for (i = 0; i < cnt; i++) {
        char rel[256], full[900];
        u32 ln, sz;
        FILE* f;
        if (off + 2 > n) return 0;
        ln = ((u32)d[off] << 8) | d[off + 1];
        if (ln == 0 || ln >= sizeof rel || off + 2 + ln + 4 > n) return 0;
        memcpy(rel, d + off + 2, ln); rel[ln] = 0;
        sz = get32(d + off + 2 + ln);
        if (off + 2 + ln + 4 + sz > n || strstr(rel, "..")) return 0;
        snprintf(full, sizeof full, "%s/%s", g_dir, rel);
        mkdirs_for(full);
        f = fopen(full, "wb");
        if (f) { fwrite(d + off + 2 + ln + 4, 1, sz, f); fclose(f); }
        off += 2 + ln + 4 + sz;
    }
    pt_log("dados salvos: %u arquivos restaurados do sistema", (unsigned)cnt);
    return 1;
}

/* ------------------------------------------------------------- callbacks */
static void status_save(sysSaveCallbackResult* r, sysSaveStatusIn* in, sysSaveStatusOut* out) {
    static sysSaveSystemFileParam param;
    (void)in;
    memset(&param, 0, sizeof param);
    strcpy(param.title, "Pizza Tower");
    strcpy(param.subtitle, "Progresso e opções");
    strcpy(param.detail, "Saves do runtime de GameMaker para PS3 (ptrun).");
    param.copyProtected = 0;
    param.parentalLevel = 0;
    out->setParam = &param;
    out->recreateMode = SYS_SAVE_RECREATE_MODE_OVERWRITE_NOT_CORRUPTED;
    r->result = SYS_SAVE_CALLBACK_RESULT_CONTINUE;
}
static void file_save(sysSaveCallbackResult* r, sysSaveFileIn* in, sysSaveFileOut* out) {
    (void)in;
    memset(out, 0, sizeof *out);
    r->result = SYS_SAVE_CALLBACK_RESULT_CONTINUE;
    if (g_step == 0 && !g_icon) g_step = 1;
    switch (g_step++) {
    case 0:
        out->fileOperation = SYS_SAVE_FILE_OPERATION_WRITE;
        out->fileType = SYS_SAVE_FILETYPE_CONTENT_ICON0;
        out->size = out->bufferSize = g_icon_size;
        out->buffer = g_icon;
        break;
    case 1:
        out->fileOperation = SYS_SAVE_FILE_OPERATION_WRITE;
        out->fileType = SYS_SAVE_FILETYPE_STANDARD_FILE;
        out->filename = (char*)"DATA.BIN";
        out->size = out->bufferSize = g_pack_size;
        out->buffer = g_pack;
        break;
    default:
        r->result = SYS_SAVE_CALLBACK_RESULT_DONE;
    }
}

static void status_load(sysSaveCallbackResult* r, sysSaveStatusIn* in, sysSaveStatusOut* out) {
    u32 i;
    (void)out;
    r->result = SYS_SAVE_CALLBACK_RESULT_NOT_FOUND;
    if (in->isNew) return;
    for (i = 0; i < in->numFiles; i++)
        if (!strcmp(in->fileList[i].filename, "DATA.BIN") && in->fileList[i].fileSize <= MAX_PACK) {
            g_pack_size = 0;
            if (!pack_room((u32)in->fileList[i].fileSize + 1)) return;
            g_pack_cap = (u32)in->fileList[i].fileSize + 1;
            r->result = SYS_SAVE_CALLBACK_RESULT_CONTINUE;
            return;
        }
}
static void file_load(sysSaveCallbackResult* r, sysSaveFileIn* in, sysSaveFileOut* out) {
    memset(out, 0, sizeof *out);
    if (g_step++ == 0) {
        out->fileOperation = SYS_SAVE_FILE_OPERATION_READ;
        out->fileType = SYS_SAVE_FILETYPE_STANDARD_FILE;
        out->filename = (char*)"DATA.BIN";
        out->size = out->bufferSize = g_pack_cap;
        out->buffer = g_pack;
        r->result = SYS_SAVE_CALLBACK_RESULT_CONTINUE;
    } else {
        g_pack_size = in->previousOperationResultSize;
        r->result = SYS_SAVE_CALLBACK_RESULT_DONE;
    }
}

static sysSaveBufferSettings* buffer_settings(void) {
    static sysSaveBufferSettings b;
    memset(&b, 0, sizeof b);
    b.maxDirectories = 1;
    b.maxFiles = sizeof g_list / sizeof g_list[0];
    b.bufferSize = sizeof g_list;
    b.buffer = g_list;
    return &b;
}

/* ------------------------------------------------------------- interface do PS3 */
void ps3_save_init(const char* save_dir, const char* icon_path) {
    s32 rc;
    FILE* f;
    snprintf(g_dir, sizeof g_dir, "%s", save_dir);
    if (sysModuleLoad(SYSMODULE_SAVEDATA) != 0) { pt_log("dados salvos: módulo indisponível; saves só na pasta"); return; }
    g_ok = 1;
    f = fopen(icon_path, "rb");
    if (f) {
        long n;
        fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
        if (n > 0 && n < (1 << 20)) {
            g_icon = (uint8_t*)pt_malloc((size_t)n);
            if (fread(g_icon, 1, (size_t)n, f) == (size_t)n) g_icon_size = (u32)n;
            else { free(g_icon); g_icon = NULL; }
        }
        fclose(f);
    }
    g_step = 0;
    g_busy = 1;
    rc = sysSaveAutoLoad2(SYS_SAVE_CURRENT_VERSION, SAVE_DIRNAME, SYS_SAVE_ERROR_DIALOG_NONE, buffer_settings(),
                          status_load, file_load, CONTAINER_DEFAULT, NULL);
    g_busy = 0;
    if (rc == 0 && g_pack_size > 0) unpack(g_pack, g_pack_size);
    else pt_log("dados salvos: nada no sistema ainda (0x%08x); usando a pasta de saves", (unsigned)rc);
}

/* A gravação (sysSaveAutoSave2, ~3 s no HD) roda numa thread: os callbacks do utilitário rodam na
 * thread que chama, e o jogo segue desenhando. O pacote é montado antes, na thread principal. */
static volatile int g_thr_done;
static int g_thr_running;
static s32 g_thr_rc;
static int64_t g_thr_t0;
static void save_thread(void* ud) {
    (void)ud;
    g_thr_rc = sysSaveAutoSave2(SYS_SAVE_CURRENT_VERSION, SAVE_DIRNAME, SYS_SAVE_ERROR_DIALOG_NONE, buffer_settings(),
                                status_save, file_save, CONTAINER_DEFAULT, NULL);
    __sync_synchronize();
    g_thr_done = 1;
}
static void save_finish(void) {
    if (!g_thr_running || !g_thr_done) return;
    g_thr_running = 0;
    g_busy = 0;
    if (g_thr_rc == 0) pt_log("dados salvos: %u arquivos gravados no sistema (%u bytes, %.0f ms, em segundo plano)",
                              (unsigned)g_nfiles, (unsigned)g_pack_size, (plat_time_us() - g_thr_t0) / 1000.0);
    else pt_log("dados salvos: falhou (0x%08x); os arquivos continuam na pasta de saves", (unsigned)g_thr_rc);
}

/* chamado todo frame; force = salvar já (saindo do jogo: espera a gravação em andamento) */
void ps3_save_tick(int force) {
    s32 rc;
    int64_t t0;
    save_finish();
    if (force) while (g_thr_running && !g_thr_done) plat_sleep_us(10000);
    save_finish();
    if (!g_ok || g_busy || !g_dirty) return;
    if (!force && plat_time_us() - g_dirty_t < 1500000) return;
    g_dirty = 0;
    if (!build_pack()) return;
    g_step = 0;
    g_busy = 1;
    if (!force) {
        g_thr_done = 0;
        g_thr_running = 1;
        g_thr_t0 = plat_time_us();
        if (plat_thread_start(save_thread, NULL)) return;
        g_thr_running = 0;   /* sem thread: grava aqui mesmo */
    }
    t0 = plat_time_us();
    rc = sysSaveAutoSave2(SYS_SAVE_CURRENT_VERSION, SAVE_DIRNAME, SYS_SAVE_ERROR_DIALOG_NONE, buffer_settings(),
                          status_save, file_save, CONTAINER_DEFAULT, NULL);
    g_busy = 0;
    if (rc == 0) pt_log("dados salvos: %u arquivos gravados no sistema (%u bytes, %.0f ms)", (unsigned)g_nfiles,
                        (unsigned)g_pack_size, (plat_time_us() - t0) / 1000.0);
    else pt_log("dados salvos: falhou (0x%08x); os arquivos continuam na pasta de saves", (unsigned)rc);
}
