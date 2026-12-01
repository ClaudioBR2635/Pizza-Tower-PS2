#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <kernel.h>
#include <sifrpc.h>
#include <loadfile.h>
#include <libpad.h>
#include <iopcontrol.h>
#include <sbv_patches.h>
#include <pthread.h>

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

/* PS2 tem 32 MB RAM e 4 MB VRAM: reservamos 10 MB na RAM para cache de texturas */
#define PS2_TEX_BUDGET_MB 10

void input_frame_begin(void);
void builtins_resolve(void);

static char g_usrdir[256] = "mass:/PizzaTower";
static char g_data_dir[300], g_save_dir[300];
static char padBuf[256] __attribute__((aligned(64)));
static struct padButtonStatus g_pad;
static int g_pad_ok = 0;

/* ---- Tempo ---- */
int64_t plat_time_us(void) {
    return (int64_t)(clock() * (1000000LL / CLOCKS_PER_SEC));
}
void plat_sleep_us(int64_t us) {
    if (us > 0) usleep((useconds_t)us);
}

const char* plat_data_dir(void) { return g_data_dir; }
const char* plat_save_dir(void) { return g_save_dir; }
const char* plat_cache_dir(void) { return NULL; }
void plat_save_changed(void) {}

/* ---- Diretórios e Arquivos (USB mass:/ ou mc0:/) ---- */
int plat_dir_list(const char* dir, PlatDirCb cb, void* ud) {
    DIR* d = opendir(dir);
    struct dirent* e;
    if (!d) return 0;
    while ((e = readdir(d)) != NULL) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char full[512];
        struct stat st;
        snprintf(full, sizeof(full), "%s/%s", dir, e->d_name);
        int is_dir = (stat(full, &st) == 0 && S_ISDIR(st.st_mode));
        cb(e->d_name, is_dir, ud);
    }
    closedir(d);
    return 1;
}

struct PlatFile { FILE* fp; uint64_t size; };
PlatFile* plat_file_open(const char* path) {
    FILE* fp = fopen(path, "rb");
    if (!fp) return NULL;
    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (sz <= 0) { fclose(fp); return NULL; }
    PlatFile* f = (PlatFile*)calloc(1, sizeof(*f));
    f->fp = fp;
    f->size = (uint64_t)sz;
    return f;
}
uint64_t plat_file_size(PlatFile* f) { return f ? f->size : 0; }
int plat_file_read_at(PlatFile* f, uint64_t off, void* buf, size_t n) {
    if (!f || off + n > f->size) return 0;
    if (fseek(f->fp, (long)off, SEEK_SET) != 0) return 0;
    return fread(buf, 1, n, f->fp) == n;
}
void plat_file_close(PlatFile* f) {
    if (f) { fclose(f->fp); free(f); }
}

/* ---- Threads e Mutex (via pthread do PS2SDK) ---- */
struct PlatMutex { pthread_mutex_t m; };
typedef struct { void (*fn)(void*); void* arg; } ThrArg;
static void* thr_wrap(void* p) {
    ThrArg a = *(ThrArg*)p;
    free(p);
    a.fn(a.arg);
    return NULL;
}
int plat_thread_start(void (*fn)(void*), void* arg) {
    pthread_t th;
    ThrArg* a = (ThrArg*)malloc(sizeof(*a));
    a->fn = fn; a->arg = arg;
    if (pthread_create(&th, NULL, thr_wrap, a) != 0) { free(a); return 0; }
    pthread_detach(th);
    return 1;
}
PlatMutex* plat_mutex_create(void) {
    PlatMutex* m = (PlatMutex*)calloc(1, sizeof(*m));
    pthread_mutex_init(&m->m, NULL);
    return m;
}
void plat_mutex_lock(PlatMutex* m) { pthread_mutex_lock(&m->m); }
void plat_mutex_unlock(PlatMutex* m) { pthread_mutex_unlock(&m->m); }

/* ---- Controles (DualShock 2) ---- */
int plat_poll(void) {
    int state = padGetState(0, 0);
    g_pad_ok = (state == PAD_STATE_STABLE || state == PAD_STATE_FINDCTP1);
    if (g_pad_ok) padRead(0, 0, &g_pad);
    return 1;
}
int plat_key_down(int vk) { (void)vk; return 0; }
int plat_pad_connected(int pad) { return pad == 0 && g_pad_ok; }
int plat_pad_button(int pad, int btn) {
    if (pad != 0 || !g_pad_ok) return 0;
    u32 b = 0xffff ^ g_pad.btns;
    switch (btn) {
        case 32769: return (b & PAD_CROSS) != 0;
        case 32770: return (b & PAD_CIRCLE) != 0;
        case 32771: return (b & PAD_SQUARE) != 0;
        case 32772: return (b & PAD_TRIANGLE) != 0;
        case 32773: return (b & PAD_L1) != 0;
        case 32774: return (b & PAD_R1) != 0;
        case 32775: return (b & PAD_L2) != 0;
        case 32776: return (b & PAD_R2) != 0;
        case 32777: return (b & PAD_SELECT) != 0;
        case 32778: return (b & PAD_START) != 0;
        case 32779: return (b & PAD_L3) != 0;
        case 32780: return (b & PAD_R3) != 0;
        case 32781: return (b & PAD_UP) != 0;
        case 32782: return (b & PAD_DOWN) != 0;
        case 32783: return (b & PAD_LEFT) != 0;
        case 32784: return (b & PAD_RIGHT) != 0;
    }
    return 0;
}
double plat_pad_axis(int pad, int axis) {
    if (pad != 0 || !g_pad_ok) return 0.0;
    int v = 128;
    switch (axis) {
        case 32785: v = g_pad.ljoy_h; break;
        case 32786: v = g_pad.ljoy_v; break;
        case 32787: v = g_pad.rjoy_h; break;
        case 32788: v = g_pad.rjoy_v; break;
        default: return 0.0;
    }
    return (v - 128) / 127.0;
}
void plat_mouse(double* x, double* y, int* buttons) { *x = 0; *y = 0; *buttons = 0; }

/* ---- Inicialização IOP e USB ---- */
static void init_iop_modules(void) {
    SifInitRpc(0);
    sbv_patch_enable_lmb();
    sbv_patch_disable_prefix_check();
    SifLoadModule("rom0:SIO2MAN", 0, NULL);
    SifLoadModule("rom0:PADMAN", 0, NULL);
    SifLoadModule("rom0:MCMAN", 0, NULL);
    SifLoadModule("rom0:MCSERV", 0, NULL);
    SifLoadModule("rom0:LIBSD", 0, NULL);
    /* Drivers USB (usbd + bdm + mass) embutidos ou carregados se disponíveis */
    padInit(0);
    padPortOpen(0, 0, padBuf);
}

int main(int argc, char** argv) {
    char path[512];
    (void)argc; (void)argv;

    init_iop_modules();
    mkdir("mass:/PizzaTower", 0777);
    snprintf(g_save_dir, sizeof(g_save_dir), "%s/save", g_usrdir);
    mkdir(g_save_dir, 0777);

    snprintf(path, sizeof(path), "%s/runtime.log", g_usrdir);
    pt_log_open(path);
    pt_log("ptrun PS2: iniciando...");

    if (!gfx_init(960, 540, 640, 448, "Pizza Tower PS2")) return 1;

    /* Tenta montar mass:/PizzaTower/PizzaTower.zip ou pasta mass:/PizzaTower/pkg */
    if (!vfs_mount("mass:/PizzaTower/PizzaTower.zip") && !vfs_mount("mass:/PizzaTower/pkg")) {
        const char* roots[] = { "mass:/", "mc0:/" };
        if (!picker_run(roots, 2, "Selecione PizzaTower.zip ou pasta pkg no USB", path, sizeof(path), NULL)) {
            gfx_shutdown();
            return 0;
        }
    }

    snprintf(g_data_dir, sizeof(g_data_dir), "%s", vfs_root());
    picker_message("Carregando game.ptp no PS2...", NULL);
    snprintf(path, sizeof(path), "%s/game.ptp", g_data_dir);
    if (!pkg_load(path)) pt_fatal("game.ptp invalido em %s", g_data_dir);

    inst_system_init();
    builtins_resolve();
    tex_init((int64_t)PS2_TEX_BUDGET_MB << 20);
    tex_use_dxt(0);       /* PS2 não suporta DXT5; usa QOI/RGBA direto */
    tex_use_async(0);     /* Carregamento síncrono evita disputa de USB no IOP do PS2 */
    softpal_use_async(0); /* Paleta por software na CPU */
    draw_init(g_pkg.window_w, g_pkg.window_h);

    game_init();
    pt_log("jogo iniciado no PS2!");

    while (!g_game.quit) {
        if (!plat_poll()) break;
        input_frame_begin();
        game_step();
    }

    pt_log_flush();
    gfx_shutdown();
    return 0;
}
