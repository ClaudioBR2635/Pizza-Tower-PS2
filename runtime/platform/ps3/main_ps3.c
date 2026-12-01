/* SPDX-License-Identifier: GPL-3.0-or-later
 * Backend do PS3 (PSL1GHT): loop principal, controle (libpad), XMB, tempo e arquivos.
 *
 * Dados do jogo: uma pasta com game.ptp ou o .zip de tools/make_zip.py, em qualquer lugar (HD ou
 * pendrive). Na abertura, segurar SELECT abre o seletor; a escolha fica em USRDIR/datapath.txt.
 * Sem escolha salva, usa USRDIR/pkg se existir; senão abre o seletor.
 * Arquivos em /dev_hdd0/game/<TITLEID>/USRDIR/ (ou na pasta do EBOOT):
 *   datapath.txt  pasta ou .zip escolhido
 *   save/      saves e configurações do jogo
 *   runtime.log
 * O log é gravado a cada linha (fflush), então sobrevive a travamentos. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <io/pad.h>
#include <sysutil/sysutil.h>
#include <sys/systime.h>
#include <sys/file.h>
#include <lv2/systime.h>
#include <sys/process.h>
#include <lv2/sysfs.h>
#include <sys/thread.h>
#include <sys/mutex.h>
#include <sysmodule/sysmodule.h>
#include "../platform.h"
#include "../../core/softpal.h"
#include "../../core/uitext.h"
#include "../../core/common.h"
#include "../../core/pkg.h"
#include "../../core/inst.h"
#include "../../core/vm.h"
#include "../../core/game.h"
#include "../../core/draw.h"
#include "../../core/texmgr.h"
#include "../../core/vfs.h"
#include "../../core/picker.h"

#ifndef PT_TITLE_ID
#define PT_TITLE_ID "PZTW00001"
#endif
/* orçamento de texturas na memória local da RSX (o resto é tela, surfaces e programas) */
#define PS3_TEX_BUDGET_MB 150

void input_frame_begin(void);
void ps3_save_init(const char* save_dir, const char* icon_path);
void ps3_save_tick(int force);
void builtins_resolve(void);

static char g_usrdir[512] = "/dev_hdd0/game/" PT_TITLE_ID "/USRDIR";
static char g_data_dir[600], g_save_dir[600];
static volatile int g_quit;
static padData g_pad[4];
static int g_pad_ok[4];

/* =============================================================== sistema */
static void sysutil_cb(u64 status, u64 param, void* ud) {
    (void)ud;
    /* 0x101 sair, 0x121/0x122 o XMB começa/para de desenhar por cima, 0x131/0x132 menu aberto/fechado */
    pt_log("sysutil: evento 0x%llx (param 0x%llx)", (unsigned long long)status, (unsigned long long)param);
    if (status == SYSUTIL_EXIT_GAME) g_quit = 1;
    { extern int g_ps3_xmb; if (status == 0x121) g_ps3_xmb = 1; else if (status == 0x122) g_ps3_xmb = 0; }
}

int64_t plat_time_us(void) { return (int64_t)sysGetSystemTime(); }
void plat_sleep_us(int64_t us) { if (us > 0) sysUsleep((u32)us); }
const char* plat_data_dir(void) { return g_data_dir; }
const char* plat_save_dir(void) { return g_save_dir; }
/* USRDIR/cache: fora da pasta de saves (que é copiada para os Dados salvos do sistema) */
const char* plat_cache_dir(void) {
    static char dir[600];
    if (!dir[0]) { snprintf(dir, sizeof dir, "%s/cache", g_usrdir); sysLv2FsMkdir(dir, 0755); }
    return dir;
}

int plat_dir_list(const char* dir, PlatDirCb cb, void* ud) {
    s32 fd;
    sysFSDirent e;
    u64 n = 0;
    if (sysLv2FsOpenDir(dir, &fd) != 0) return 0;
    while (sysLv2FsReadDir(fd, &e, &n) == 0 && n > 0) {
        if (strcmp(e.d_name, ".") && strcmp(e.d_name, ".."))
            cb(e.d_name, e.d_type == 1 /* diretório */, ud);
    }
    sysLv2FsCloseDir(fd);
    return 1;
}

/* arquivo grande (o .zip dos dados) direto pelo lv2, com offset de 64 bits (sem o stdio da newlib) */
struct PlatFile { s32 fd; uint64_t size; };
PlatFile* plat_file_open(const char* path) {
    s32 fd;
    sysFSStat st;
    PlatFile* f;
    if (sysLv2FsOpen(path, SYS_O_RDONLY, &fd, 0, NULL, 0) != 0) return NULL;
    if (sysLv2FsFStat(fd, &st) != 0) { sysLv2FsClose(fd); return NULL; }
    f = (PlatFile*)calloc(1, sizeof *f);
    if (!f) { sysLv2FsClose(fd); return NULL; }
    f->fd = fd;
    f->size = st.st_size;
    return f;
}
uint64_t plat_file_size(PlatFile* f) { return f ? f->size : 0; }
int plat_file_read_at(PlatFile* f, uint64_t off, void* buf, size_t n) {
    u64 pos = 0;
    uint8_t* p = (uint8_t*)buf;
    if (!f || off + n > f->size) return 0;
    if (sysLv2FsLSeek64(f->fd, off, 0 /* SEEK_SET */, &pos) != 0 || pos != off) return 0;
    while (n > 0) {
        u64 got = 0, want = n > (4u << 20) ? (4u << 20) : n;
        if (sysLv2FsRead(f->fd, p, want, &got) != 0 || got == 0) return 0;
        p += got;
        n -= (size_t)got;
    }
    return 1;
}
void plat_file_close(PlatFile* f) { if (f) { sysLv2FsClose(f->fd); free(f); } }

/* threads (carregamento em segundo plano): prioridade abaixo da principal (1001) */
struct PlatMutex { sys_mutex_t m; };
typedef struct { void (*fn)(void*); void* arg; } ThrArg;
static void thr_entry(void* p) { ThrArg a = *(ThrArg*)p; free(p); a.fn(a.arg); sysThreadExit(0); }
int plat_thread_start(void (*fn)(void*), void* arg) {
    sys_ppu_thread_t id;
    ThrArg* a = (ThrArg*)pt_malloc(sizeof *a);
    a->fn = fn; a->arg = arg;
    if (sysThreadCreate(&id, thr_entry, a, 1200, 0x10000, 0, (char*)"pt_loader") != 0) { free(a); return 0; }
    return 1;
}
PlatMutex* plat_mutex_create(void) {
    PlatMutex* m = (PlatMutex*)pt_calloc(1, sizeof *m);
    sys_mutex_attr_t ma;
    sysMutexAttrInitialize(ma);
    sysMutexCreate(&m->m, &ma);
    return m;
}
void plat_mutex_lock(PlatMutex* m) { sysMutexLock(m->m, 0); }
void plat_mutex_unlock(PlatMutex* m) { sysMutexUnlock(m->m); }

/* ================================================================ entrada */
int plat_poll(void) {
    padInfo info;
    int i;
    sysUtilCheckCallback();
    if (ioPadGetInfo(&info) == 0) {
        for (i = 0; i < 4; i++) {
            g_pad_ok[i] = info.status[i] != 0;
            if (g_pad_ok[i]) {
                padData d;
                if (ioPadGetData((u32)i, &d) == 0 && d.len > 0) g_pad[i] = d;   /* len 0 = sem mudança */
            } else memset(&g_pad[i], 0, sizeof g_pad[i]);
        }
    }
    return !g_quit;
}
int plat_key_down(int vk) { (void)vk; return 0; }
int plat_pad_connected(int pad) { return pad >= 0 && pad < 4 && g_pad_ok[pad]; }
/* constantes gp_* do GameMaker -> DualShock 3 (A = ✕, B = ○, X = ▢, Y = △) */
int plat_pad_button(int pad, int btn) {
    const padData* d;
    if (pad < 0 || pad >= 4 || !g_pad_ok[pad]) return 0;
    d = &g_pad[pad];
    switch (btn) {
    case 32769: return d->BTN_CROSS;
    case 32770: return d->BTN_CIRCLE;
    case 32771: return d->BTN_SQUARE;
    case 32772: return d->BTN_TRIANGLE;
    case 32773: return d->BTN_L1;
    case 32774: return d->BTN_R1;
    case 32775: return d->BTN_L2;
    case 32776: return d->BTN_R2;
    case 32777: return d->BTN_SELECT;
    case 32778: return d->BTN_START;
    case 32779: return d->BTN_L3;
    case 32780: return d->BTN_R3;
    case 32781: return d->BTN_UP;
    case 32782: return d->BTN_DOWN;
    case 32783: return d->BTN_LEFT;
    case 32784: return d->BTN_RIGHT;
    }
    return 0;
}
double plat_pad_axis(int pad, int axis) {
    const padData* d;
    int v;
    if (pad < 0 || pad >= 4 || !g_pad_ok[pad]) return 0;
    d = &g_pad[pad];
    switch (axis) {
    case 32785: v = d->ANA_L_H; break;
    case 32786: v = d->ANA_L_V; break;
    case 32787: v = d->ANA_R_H; break;
    case 32788: v = d->ANA_R_V; break;
    default: return 0;
    }
    return (v - 128) / 127.0;
}
void plat_mouse(double* x, double* y, int* buttons) { *x = 0; *y = 0; *buttons = 0; }

/* Erro fatal: tela vermelha por 8 s (o motivo está no runtime.log) e volta ao XMB. */

/* ---- importar saves do pendrive: pasta PizzaTowerSave na raiz (o mesmo conteúdo de
 * %LOCALAPPDATA%\PizzaTower_GM2 do PC: saveData.ini e a pasta saves). É copiada para a pasta de
 * saves, vai para os Dados salvos do sistema e a pasta do pendrive é renomeada para
 * PizzaTowerSave_importado (não importa de novo a cada abertura). */
typedef struct { const char* src; const char* dst; int n; } ImportCtx;
static int copy_file_plain(const char* a, const char* b) {
    FILE *f = fopen(a, "rb"), *g;
    char buf[16384];
    size_t k;
    int ok = 1;
    if (!f) return 0;
    if (!(g = fopen(b, "wb"))) { fclose(f); return 0; }
    while ((k = fread(buf, 1, sizeof buf, f)) > 0) if (fwrite(buf, 1, k, g) != k) { ok = 0; break; }
    fclose(f); fclose(g);
    return ok;
}
static void import_cb(const char* name, int is_dir, void* ud) {
    ImportCtx* c = (ImportCtx*)ud;
    char a[700], b[700];
    if (name[0] == '.') return;
    snprintf(a, sizeof a, "%s/%s", c->src, name);
    snprintf(b, sizeof b, "%s/%s", c->dst, name);
    if (is_dir) {
        ImportCtx sub = { a, b, 0 };
        sysLv2FsMkdir(b, 0755);
        plat_dir_list(a, import_cb, &sub);
        c->n += sub.n;
    } else if (copy_file_plain(a, b)) c->n++;
}
static void import_usb_saves(void) {
    int i;
    for (i = 0; i < 8; i++) {
        char src[64], done[80];
        ImportCtx c;
        snprintf(src, sizeof src, "/dev_usb%03d/PizzaTowerSave", i);
        c.src = src; c.dst = g_save_dir; c.n = 0;
        if (!plat_dir_list(src, import_cb, &c) || !c.n) continue;
        snprintf(done, sizeof done, "/dev_usb%03d/PizzaTowerSave_importado", i);
        sysLv2FsRename(src, done);
        plat_save_changed();
        pt_log("saves: %d arquivos importados de %s", c.n, src);
        return;
    }
}

static int g_gfx_up;
static void fatal_screen(void) {
    int i;
    if (!g_gfx_up) g_gfx_up = gfx_init(960, 540, 1280, 720, "");
    if (!g_gfx_up) return;
    for (i = 0; i < 8 * 60 && !g_quit; i++) {
        picker_error(pt_fatal_msg[0] ? pt_fatal_msg : "unknown error", NULL);
        sysUtilCheckCallback();
    }
}

/* =================================================================== main */
/* pilha da thread principal: 1 MB (o padrão de 64 KB não aguenta a VM nem o leitor de zip) */
SYS_PROCESS_PARAM(1001, 0x100000);

static const char* const k_roots[] = {
    "/dev_hdd0", "/dev_usb000", "/dev_usb001", "/dev_usb002", "/dev_usb003",
    "/dev_usb004", "/dev_usb005", "/dev_usb006", "/dev_usb007",
};

#define DATA_ZIP "PizzaTower-PS3.zip"

static u64 file_size(const char* p) { sysFSStat st; return sysLv2FsStat(p, &st) == 0 ? st.st_size : 0; }

static void save_choice(const char* path) {
    char p[700];
    FILE* f;
    snprintf(p, sizeof p, "%s/datapath.txt", g_usrdir);
    f = fopen(p, "wb");
    if (f) { fprintf(f, "%s\n", path); fclose(f); }
}

/* .zip com os dados do jogo na raiz de um pendrive (de preferência com o nome padrão) */
typedef struct { char found[700]; const char* dev; } UsbScan;
static void usb_cb(const char* name, int is_dir, void* ud) {
    UsbScan* u = (UsbScan*)ud;
    size_t n = strlen(name);
    char p[700];
    if (u->found[0] || is_dir || n < 5 || strcasecmp(name + n - 4, ".zip")) return;
    snprintf(p, sizeof p, "%s/%s", u->dev, name);
    if (vfs_mount(p)) snprintf(u->found, sizeof u->found, "%s", p);
}
static int find_usb_zip(char* out, size_t n) {
    int d;
    for (d = 0; d < 8; d++) {
        char dev[32], p[700];
        UsbScan u;
        snprintf(dev, sizeof dev, "/dev_usb%03d", d);
        snprintf(p, sizeof p, "%s/%s", dev, DATA_ZIP);
        if (file_size(p) && vfs_mount(p)) { snprintf(out, n, "%s", p); return 1; }
        u.found[0] = 0; u.dev = dev;
        plat_dir_list(dev, usb_cb, &u);
        if (u.found[0]) { snprintf(out, n, "%s", u.found); return 1; }
    }
    return 0;
}

/* copia o .zip do pendrive para o HD (mais rápido de ler; o pendrive pode sair depois) */
static int copy_with_progress(const char* src, const char* dst) {
    char tmp[720];
    s32 in = -1, out = -1;
    u64 total = file_size(src), done = 0, got = 0, wrote = 0;
    uint8_t* buf;
    int64_t last = 0;
    int ok = 1;
    if (!total) return 0;
    snprintf(tmp, sizeof tmp, "%s.tmp", dst);
    buf = (uint8_t*)pt_malloc(4u << 20);
    if (sysLv2FsOpen(src, SYS_O_RDONLY, &in, 0, NULL, 0) != 0) { free(buf); return 0; }
    if (sysLv2FsOpen(tmp, SYS_O_WRONLY | SYS_O_CREAT | SYS_O_TRUNC, &out, 0644, NULL, 0) != 0) { sysLv2FsClose(in); free(buf); return 0; }
    pt_log("copiando %s -> %s (%llu bytes)", src, dst, (unsigned long long)total);
    while (done < total) {
        if (sysLv2FsRead(in, buf, 4u << 20, &got) != 0 || got == 0) { ok = 0; break; }
        if (sysLv2FsWrite(out, buf, got, &wrote) != 0 || wrote != got) { ok = 0; break; }
        done += got;
        if (plat_time_us() - last > 250000) {
            last = plat_time_us();
            plat_poll();
            if (g_quit) { ok = 0; break; }
            picker_progress(ut(UT_COPYING), ut(UT_COPY_NOTE),
                            (double)done / (double)total, NULL);
        }
    }
    sysLv2FsClose(in);
    sysLv2FsClose(out);
    free(buf);
    if (ok) { sysLv2FsUnlink(dst); ok = sysLv2FsRename(tmp, dst) == 0; }
    if (!ok) { sysLv2FsUnlink(tmp); pt_log("cópia para o HD falhou"); }
    return ok;
}

/* Escolhe e monta os dados do jogo, sem perguntar sempre que der (plug-and-play):
 *   1. .zip num pendrive: copia para USRDIR/PizzaTower-PS3.zip se o HD não tiver essa versão
 *      (tamanho diferente) e houver espaço, e usa a cópia do HD;
 *   2. escolha salva, cópia no HD, USRDIR/pkg, /dev_hdd0/packages, /dev_hdd0, /dev_hdd0/tmp;
 *   3. se nada achar (ou se SELECT foi segurado), o seletor.
 * Retorna 0 se o usuário saiu pelo XMB. */
static int choose_data(void) {
    char p[700], saved[700] = "", usb[700], hdd[700];
    int pick, i;
    FILE* f;
    snprintf(p, sizeof p, "%s/datapath.txt", g_usrdir);
    f = fopen(p, "rb");
    if (f) {
        if (fgets(saved, sizeof saved, f)) saved[strcspn(saved, "\r\n")] = 0;
        fclose(f);
    }
    snprintf(hdd, sizeof hdd, "%s/%s", g_usrdir, DATA_ZIP);
    pick = picker_splash(45, NULL);
    if (g_quit) return 0;
    if (!pick) {
        if (find_usb_zip(usb, sizeof usb)) {
            u64 us = file_size(usb), hs = file_size(hdd);
            pt_log("dados no pendrive: %s (%llu bytes; no HD: %llu)", usb, (unsigned long long)us, (unsigned long long)hs);
            if (us != hs) {
                u32 bs = 0;
                u64 fb = 0;
                if (sysFsGetFreeSize(g_usrdir, &bs, &fb) == 0 && (u64)bs * fb > us + (256ull << 20)) copy_with_progress(usb, hdd);
                else pt_log("pouco espaço no HD: os dados ficam no pendrive");
                if (g_quit) return 0;
            }
            if (file_size(hdd) == us && vfs_mount(hdd)) { save_choice(hdd); pt_log("dados: %s", hdd); return 1; }
            if (vfs_mount(usb)) { save_choice(usb); pt_log("dados: %s", usb); return 1; }
        }
        {
            const char* cand[6];
            char c2[700], c3[700];
            snprintf(c2, sizeof c2, "%s/pkg", g_usrdir);
            snprintf(c3, sizeof c3, "/dev_hdd0/packages/%s", DATA_ZIP);
            cand[0] = saved; cand[1] = hdd; cand[2] = c2; cand[3] = c3;
            cand[4] = "/dev_hdd0/" DATA_ZIP; cand[5] = "/dev_hdd0/tmp/" DATA_ZIP;
            for (i = 0; i < 6; i++)
                if (cand[i][0] && vfs_mount(cand[i])) {
                    if (strcmp(cand[i], saved)) save_choice(cand[i]);
                    pt_log("dados: %s", cand[i]);
                    return 1;
                }
        }
        if (saved[0]) pt_log("dados salvos não encontrados: %s", saved);
    }
    if (!picker_run(k_roots, (int)(sizeof k_roots / sizeof k_roots[0]),
                    pick ? "" : ut(UT_NOTFOUND), p, sizeof p, NULL)) return 0;
    pt_log("dados (escolhidos): %s", p);
    save_choice(p);
    return 1;
}

int main(int argc, char** argv) {
    char path[700];
    int64_t last_log, acc_us = 0, worst_us = 0, next;
    int held_ms = 0;
    int64_t dt = 0;   /* duração do frame anterior */
    int frames = 0;

    /* pasta do EBOOT (ps3load/HEN) ou a padrão do pacote */
    if (argc > 0 && argv[0] && !strncmp(argv[0], "/dev_", 5)) {
        char* p;
        strncpy(g_usrdir, argv[0], sizeof g_usrdir - 1);
        p = strrchr(g_usrdir, '/');
        if (p) *p = 0;
    }
    snprintf(g_save_dir, sizeof g_save_dir, "%s/save", g_usrdir);
    sysLv2FsMkdir(g_save_dir, 0755);
    snprintf(path, sizeof path, "%s/runtime.log", g_usrdir);
    pt_log_open(path);
    pt_log("ptrun PS3: pasta=%s saves=%s", g_usrdir, g_save_dir);

    sysUtilRegisterCallback(SYSUTIL_EVENT_SLOT0, sysutil_cb, NULL);
    {   /* menu de dados/carregamento no idioma do sistema */
        s32 lang = 1;
        if (sysUtilGetSystemParamInt(SYSUTIL_SYSTEMPARAM_ID_LANG, &lang) == 0) ui_lang_set_ps3(lang);
        pt_log("idioma do sistema: %d", (int)lang);
    }
    pt_fatal_hook = fatal_screen;
    ioPadInit(7);
    sysModuleLoad(SYSMODULE_FS);   /* sysFsGetFreeSize (espaço livre antes de copiar os dados para o HD) */

    /* a tela sobe antes do pacote: o seletor de dados precisa dela (o jogo é 960x540) */
    if (!gfx_init(960, 540, 1280, 720, "Pizza Tower")) pt_fatal("falha ao iniciar a RSX");
    g_gfx_up = 1;
    if (!choose_data()) { gfx_shutdown(); ioPadEnd(); return 0; }
    snprintf(g_data_dir, sizeof g_data_dir, "%s", vfs_root());
    picker_message(ut(UT_LOADING), NULL);
    snprintf(path, sizeof path, "%s/game.ptp", g_data_dir);
    if (!pkg_load(path)) pt_fatal("pacote inválido em %s (gere de novo com o conversor)", g_data_dir);
    pt_log("pacote carregado: %u MB", (unsigned)(g_pkg.size >> 20));
    if (g_pkg.window_w != 960 || g_pkg.window_h != 540) pt_log("aviso: janela do jogo %dx%d (esperado 960x540)", g_pkg.window_w, g_pkg.window_h);
    inst_system_init();
    builtins_resolve();
    tex_init((int64_t)PS3_TEX_BUDGET_MB << 20);
    tex_use_dxt(1);   /* tex/NNN.dxt do tools/texconv: 4x menos memória de vídeo */
    tex_use_async(1);
    softpal_use_async(1);   /* páginas novas do Peppino separadas por região numa thread */
    /* páginas novas chegam em segundo plano (pop-in em vez de travar) */
    { extern void aud_use_async(int on); aud_use_async(1); }   /* efeitos sonoros sem travar o frame */
    draw_init(g_pkg.window_w, g_pkg.window_h);
    {   /* Dados salvos do sistema: restaura a pasta de saves antes do jogo ler (savedata_ps3.c) */
        char icon[700];
        snprintf(icon, sizeof icon, "%s/../ICON0.PNG", g_usrdir);
        ps3_save_init(g_save_dir, icon);
    }
    import_usb_saves();   /* saves trazidos do PC num pendrive (pasta PizzaTowerSave) */
    game_init();
    pt_log("jogo iniciado");

    last_log = plat_time_us();
    next = last_log;
    pt_log_lazy(1);   /* daqui em diante o log é gravado por uma thread (e na hora antes de erro fatal) */
    while (!g_quit && !g_game.quit) {
        int64_t t0, now = plat_time_us();
        if (!plat_poll()) break;
        {   /* L3+R3: lista os objetos no log (diagnóstico de tela preta) */
            static int held;
            extern void game_request_dump(void);
            int both = g_pad_ok[0] && g_pad[0].BTN_L3 && g_pad[0].BTN_R3;
            if (both && !held) { game_request_dump(); pt_log("diagnóstico pedido (L3+R3)"); }
            held = both;
        }
        {   /* XMB aberto: jogo pausado, só o flip do último quadro (ver gfx_ps3_xmb_frame) */
            extern int g_ps3_xmb;
            extern void gfx_ps3_xmb_frame(void);
            if (g_ps3_xmb) {
                static int logged;
                if (!logged) { pt_log("xmb: jogo pausado enquanto o menu do sistema está aberto"); logged = 1; }
                gfx_ps3_xmb_frame();
                next = plat_time_us();
                continue;
            }
        }
        input_frame_begin();
        /* Relógio do jogo: ele avança por frames e a música toca em tempo real. Nas cenas de
         * abertura (rooms com "intro" no nome), quando um frame atrasa (ex.: textura carregando), a
         * música é segurada pelo mesmo tempo (aud_hold_music) e imagem e música seguem juntas.
         * Fora delas, atraso só ajusta o relógio. (Pular frames para "alcançar" a música deixava a
         * tela sem atualizar nas fases: no console, ~250 de cada 300 frames não apareciam.) */
        {   /* cenas de abertura: música carregada na hora, para começar junto com a imagem */
            extern int g_aud_music_sync;
            g_aud_music_sync = strstr(g_pkg.room[g_game.room].name, "intro") != NULL;
        }
        {
            int64_t lag = now - next;
            if (lag > 0) {
                if (lag > 12000 && lag < 2000000 && strstr(g_pkg.room[g_game.room].name, "intro")) {
                    aud_hold_music((int)(lag / 1000));
                    held_ms += (int)(lag / 1000);
                }
                next = now;
            }
        }
        next += (int64_t)(1000000.0 / (g_game.room_speed > 0 ? g_game.room_speed : 60));
        t0 = plat_time_us();
        {
            int64_t l0 = g_time_logic, d0 = g_time_draw, p0 = g_time_present;
            int mb0, ld0, ev0, mb1, ld1, ev1;
            uint32_t room0 = (uint32_t)g_game.room;
            tex_stats(&mb0, &ld0, &ev0);
            game_step();   /* o gfx_present dentro dele espera o vsync */
            ps3_save_tick(0);
            dt = plat_time_us() - t0;
            /* pico: loga de onde veio (lógica/desenho/RSX, texturas carregadas, troca de room) */
            if (dt > 40000) {
                tex_stats(&mb1, &ld1, &ev1);
                pt_log("[pico] %.0f ms em %s: lógica %.0f, desenho %.0f, RSX/vsync %.0f; %d texturas carregadas%s",
                       dt / 1000.0, g_pkg.room[g_game.room].name, (g_time_logic - l0) / 1000.0, (g_time_draw - d0) / 1000.0,
                       (g_time_present - p0) / 1000.0, ld1 - ld0, room0 != (uint32_t)g_game.room ? " (troca de room)" : "");
            }
        }
        acc_us += dt; if (dt > worst_us) worst_us = dt;
        frames++;
        if (plat_time_us() - last_log >= 5000000) {
            int mb, loads, ev;
            tex_stats(&mb, &loads, &ev);
            pt_log("[perf] %s: %d quadros em 5 s, média %.1f ms, pior %.1f ms, tex %d MB (%d cargas, %d descartes), música segurada %d ms; por frame: lógica %.1f ms, desenho %.1f ms, RSX/vsync %.1f ms",
                   g_pkg.room[g_game.room].name, frames, acc_us / 1000.0 / (frames ? frames : 1), worst_us / 1000.0,
                   mb, loads, ev, held_ms, g_time_logic / 1000.0 / (frames ? frames : 1),
                   g_time_draw / 1000.0 / (frames ? frames : 1), g_time_present / 1000.0 / (frames ? frames : 1));
            vm_prof_report();
            g_time_logic = g_time_draw = g_time_present = 0;
            frames = 0; acc_us = worst_us = 0; held_ms = 0;
            last_log = plat_time_us();
        }
    }
    ps3_save_tick(1);   /* saindo: grava o que faltar nos Dados salvos */
    pt_log_flush();
    pt_log("fim");
    gfx_shutdown();
    ioPadEnd();
    return 0;
}
