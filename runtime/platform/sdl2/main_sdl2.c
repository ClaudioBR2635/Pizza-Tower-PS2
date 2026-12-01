/* SPDX-License-Identifier: GPL-3.0-or-later
 * Backend de PC (debug) com SDL2: janela, renderer, entrada e loop principal.
 *
 * Uso: ptrun [--data DIR] [--save DIR] [--room NOME] [--frames N] [--headless]
 *            [--shot FRAME:arquivo.bmp]... [--press FRAME:VK[:DURACAO]]... [--vram MB]
 */
#define SDL_MAIN_HANDLED
#define WIN32_LEAN_AND_MEAN
#include <direct.h>
#include <windows.h>
#include <psapi.h>
#undef DrawState  /* macro do Win32 colide com o tipo do núcleo */
#include <SDL.h>
#include "../platform.h"
#include "../../core/softpal.h"
#include "../../core/common.h"
#include "../../core/pkg.h"
#include "../../core/inst.h"
#include "../../core/vm.h"
#include "../../core/game.h"
#include "../../core/draw.h"
#include "../../core/texmgr.h"
#include "../../core/vfs.h"
#include "../../core/picker.h"
#include "gfx_sdl.h"

void input_frame_begin(void);

static SDL_Window* g_win;   /* da janela do backend gráfico */
static int g_gw, g_gh;
static char g_data_dir[512] = "out/pkg";
static char g_save_dir[512] = "out/save";

#define MAX_PRESS 64
static struct { int frame, vk, dur; } g_press[MAX_PRESS];
static int g_npress;
/* --padpress FRAME:BOTAO:DUR: controle virtual 0 (constantes gp_*), para testar o jogo só com controle */
static struct { int frame, btn, dur; } g_padpress[MAX_PRESS];
static int g_npadpress;
static uint64_t g_frame_no;

/* ================================================================ capturas */
#define MAX_SHOTS 512
static struct { uint64_t frame; char path[256]; } g_shots[MAX_SHOTS];
static int g_nshots;

void sdl_before_present(void) {
    int i;
    for (i = 0; i < g_nshots; i++) {
        SDL_Surface* s;
        if (g_shots[i].frame != g_frame_no) continue;
        s = SDL_CreateRGBSurfaceWithFormat(0, g_gw, g_gh, 32, SDL_PIXELFORMAT_ARGB8888);
        if (s && gfx_read_screen((uint8_t*)s->pixels)) { SDL_SaveBMP(s, g_shots[i].path); pt_log("captura salva: %s", g_shots[i].path); }
        else pt_log("falha na captura");
        if (s) SDL_FreeSurface(s);
    }
}

/* ================================================================= entrada */
static SDL_GameController* g_pads[4];

static SDL_Scancode vk_to_sc(int vk) {
    if (vk >= 'A' && vk <= 'Z') return (SDL_Scancode)(SDL_SCANCODE_A + (vk - 'A'));
    if (vk >= '1' && vk <= '9') return (SDL_Scancode)(SDL_SCANCODE_1 + (vk - '1'));
    if (vk == '0') return SDL_SCANCODE_0;
    if (vk >= 112 && vk <= 123) return (SDL_Scancode)(SDL_SCANCODE_F1 + (vk - 112));
    switch (vk) {
    case 37: return SDL_SCANCODE_LEFT; case 38: return SDL_SCANCODE_UP;
    case 39: return SDL_SCANCODE_RIGHT; case 40: return SDL_SCANCODE_DOWN;
    case 13: return SDL_SCANCODE_RETURN; case 27: return SDL_SCANCODE_ESCAPE;
    case 32: return SDL_SCANCODE_SPACE; case 8: return SDL_SCANCODE_BACKSPACE;
    case 9: return SDL_SCANCODE_TAB; case 16: return SDL_SCANCODE_LSHIFT;
    case 17: return SDL_SCANCODE_LCTRL; case 18: return SDL_SCANCODE_LALT;
    case 160: return SDL_SCANCODE_LSHIFT; case 161: return SDL_SCANCODE_RSHIFT;
    case 162: return SDL_SCANCODE_LCTRL; case 163: return SDL_SCANCODE_RCTRL;
    case 46: return SDL_SCANCODE_DELETE; case 45: return SDL_SCANCODE_INSERT;
    case 36: return SDL_SCANCODE_HOME; case 35: return SDL_SCANCODE_END;
    case 33: return SDL_SCANCODE_PAGEUP; case 34: return SDL_SCANCODE_PAGEDOWN;
    }
    return SDL_SCANCODE_UNKNOWN;
}

int plat_key_down(int vk) {
    const Uint8* ks = SDL_GetKeyboardState(NULL);
    SDL_Scancode sc = vk_to_sc(vk);
    int i;
    for (i = 0; i < g_npress; i++)
        if (g_press[i].vk == vk && g_frame_no >= (uint64_t)g_press[i].frame && g_frame_no < (uint64_t)(g_press[i].frame + g_press[i].dur)) return 1;
    if (vk == 16) return ks[SDL_SCANCODE_LSHIFT] || ks[SDL_SCANCODE_RSHIFT];
    if (vk == 17) return ks[SDL_SCANCODE_LCTRL] || ks[SDL_SCANCODE_RCTRL];
    if (vk == 18) return ks[SDL_SCANCODE_LALT] || ks[SDL_SCANCODE_RALT];
    return sc != SDL_SCANCODE_UNKNOWN && ks[sc];
}

int plat_pad_connected(int pad) { return pad >= 0 && pad < 4 && (g_pads[pad] != NULL || (pad == 0 && g_npadpress > 0)); }
int plat_pad_button(int pad, int btn) {
    SDL_GameController* c = (pad >= 0 && pad < 4) ? g_pads[pad] : NULL;
    int i;
    if (pad == 0)
        for (i = 0; i < g_npadpress; i++)
            if (g_padpress[i].btn == btn && g_frame_no >= (uint64_t)g_padpress[i].frame && g_frame_no < (uint64_t)(g_padpress[i].frame + g_padpress[i].dur)) return 1;
    if (!c) return 0;
    switch (btn) {
    case 32769: return SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_A);
    case 32770: return SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_B);
    case 32771: return SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_X);
    case 32772: return SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_Y);
    case 32773: return SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_LEFTSHOULDER);
    case 32774: return SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER);
    case 32775: return SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_TRIGGERLEFT) > 16000;
    case 32776: return SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 16000;
    case 32777: return SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_BACK);
    case 32778: return SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_START);
    case 32779: return SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_LEFTSTICK);
    case 32780: return SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_RIGHTSTICK);
    case 32781: return SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_DPAD_UP);
    case 32782: return SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
    case 32783: return SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_DPAD_LEFT);
    case 32784: return SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
    }
    return 0;
}
double plat_pad_axis(int pad, int axis) {
    SDL_GameController* c = (pad >= 0 && pad < 4) ? g_pads[pad] : NULL;
    SDL_GameControllerAxis a;
    if (!c) return 0;
    switch (axis) {
    case 32785: a = SDL_CONTROLLER_AXIS_LEFTX; break;
    case 32786: a = SDL_CONTROLLER_AXIS_LEFTY; break;
    case 32787: a = SDL_CONTROLLER_AXIS_RIGHTX; break;
    case 32788: a = SDL_CONTROLLER_AXIS_RIGHTY; break;
    default: return 0;
    }
    return SDL_GameControllerGetAxis(c, a) / 32767.0;
}
void plat_mouse(double* x, double* y, int* buttons) {
    int mx, my, ww, wh;
    Uint32 b = SDL_GetMouseState(&mx, &my);
    SDL_GetWindowSize(g_win, &ww, &wh);
    *x = ww ? (double)mx * g_gw / ww : 0;
    *y = wh ? (double)my * g_gh / wh : 0;
    *buttons = (b & SDL_BUTTON_LMASK ? 1 : 0) | (b & SDL_BUTTON_RMASK ? 2 : 0) | (b & SDL_BUTTON_MMASK ? 4 : 0);
}

int plat_poll(void) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        if (e.type == SDL_QUIT) return 0;
        if (e.type == SDL_CONTROLLERDEVICEADDED) {
            int i;
            for (i = 0; i < 4; i++) if (!g_pads[i]) { g_pads[i] = SDL_GameControllerOpen(e.cdevice.which); pt_log("controle %d conectado", i); break; }
        }
        if (e.type == SDL_CONTROLLERDEVICEREMOVED) {
            int i;
            for (i = 0; i < 4; i++)
                if (g_pads[i] && SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(g_pads[i])) == e.cdevice.which) {
                    SDL_GameControllerClose(g_pads[i]); g_pads[i] = NULL;
                }
        }
    }
    return 1;
}

/* =============================================================== tempo/fs */
int64_t plat_time_us(void) { return (int64_t)(SDL_GetPerformanceCounter() * 1000000.0 / SDL_GetPerformanceFrequency()); }
void plat_sleep_us(int64_t us) { if (us > 1000) SDL_Delay((Uint32)(us / 1000)); }
const char* plat_data_dir(void) { return g_data_dir; }
const char* plat_save_dir(void) { return g_save_dir; }
const char* plat_cache_dir(void) {
    static char dir[700];
    if (!dir[0]) { snprintf(dir, sizeof dir, "%s/cache", g_save_dir); _mkdir(dir); }
    return dir;
}
void plat_save_changed(void) {}   /* PC: os saves já ficam na pasta out/save */
int plat_dir_list(const char* dir, PlatDirCb cb, void* ud) {
    char pat[1100];
    WIN32_FIND_DATAA fd;
    HANDLE h;
    snprintf(pat, sizeof pat, "%s/*", dir);
    h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        if (strcmp(fd.cFileName, ".") && strcmp(fd.cFileName, ".."))
            cb(fd.cFileName, (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0, ud);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    return 1;
}

/* o seletor de dados conta quadros (entrada roteirizada --press/--padpress e --shot funcionam nele) */
static void picker_frame(void) { g_frame_no++; }

/* =================================================================== threads */
struct PlatMutex { SDL_mutex* m; };
typedef struct { void (*fn)(void*); void* arg; } ThrArg;
static int SDLCALL thr_entry(void* p) { ThrArg a = *(ThrArg*)p; free(p); a.fn(a.arg); return 0; }
int plat_thread_start(void (*fn)(void*), void* arg) {
    ThrArg* a = (ThrArg*)pt_malloc(sizeof *a);
    SDL_Thread* t;
    a->fn = fn; a->arg = arg;
    t = SDL_CreateThread(thr_entry, "pt_loader", a);
    if (!t) { free(a); return 0; }
    SDL_DetachThread(t);
    return 1;
}
PlatMutex* plat_mutex_create(void) { PlatMutex* m = (PlatMutex*)pt_calloc(1, sizeof *m); m->m = SDL_CreateMutex(); return m; }
void plat_mutex_lock(PlatMutex* m) { SDL_LockMutex(m->m); }
void plat_mutex_unlock(PlatMutex* m) { SDL_UnlockMutex(m->m); }

/* =================================================================== main */
int main(int argc, char** argv) {
    int i, start_room = -1;
    long max_frames = -1;
    int64_t vram_mb = 192, next, last_title;
    char start_room_name[128] = "", logpath[600];
    int frames_this_sec = 0, use_dxt = 0, use_picker = 0;

    /* Padrão: <projeto>/out/pkg e <projeto>/out/save, a partir da pasta do .exe
     * (build/pc/ptrun.exe), para funcionar de qualquer diretório ou com dois cliques. */
    {
        char exe[512], *p;
        DWORD n = GetModuleFileNameA(NULL, exe, sizeof exe);
        if (n > 0 && n < sizeof exe) {
            for (p = exe; *p; p++) if (*p == '\\') *p = '/';
            p = strrchr(exe, '/');
            if (p) {
                *p = 0;
                snprintf(g_data_dir, sizeof g_data_dir, "%s/../../out/pkg", exe);
                snprintf(g_save_dir, sizeof g_save_dir, "%s/../../out/save", exe);
            }
        }
        CreateDirectoryA(g_save_dir, NULL);
    }

    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--data") && i + 1 < argc) strncpy(g_data_dir, argv[++i], sizeof g_data_dir - 1);
        else if (!strcmp(argv[i], "--save") && i + 1 < argc) strncpy(g_save_dir, argv[++i], sizeof g_save_dir - 1);
        else if (!strcmp(argv[i], "--room") && i + 1 < argc) strncpy(start_room_name, argv[++i], sizeof start_room_name - 1);
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc) max_frames = atol(argv[++i]);
        else if (!strcmp(argv[i], "--vram") && i + 1 < argc) vram_mb = atol(argv[++i]);
        else if (!strcmp(argv[i], "--dxt")) use_dxt = 1;
        else if (!strcmp(argv[i], "--picker")) use_picker = 1;   /* seletor de dados (o mesmo do PS3) */   /* texturas DXT5 (menos VRAM, um pouco de perda) */
        else if (!strcmp(argv[i], "--headless")) { static char h[] = "PT_HEADLESS=1"; _putenv(h); }
        else if (!strcmp(argv[i], "--shot") && i + 1 < argc && g_nshots < MAX_SHOTS) {
            char* a = argv[++i];
            char* c = strchr(a, ':');
            if (c) { g_shots[g_nshots].frame = (uint64_t)atol(a); strncpy(g_shots[g_nshots].path, c + 1, 255); g_nshots++; }
        } else if (!strcmp(argv[i], "--padpress") && i + 1 < argc && g_npadpress < MAX_PRESS) {
            int f = 0, b = 0, d = 4;
            if (sscanf(argv[++i], "%d:%d:%d", &f, &b, &d) >= 2) { g_padpress[g_npadpress].frame = f; g_padpress[g_npadpress].btn = b; g_padpress[g_npadpress].dur = d; g_npadpress++; }
        } else if (!strcmp(argv[i], "--press") && i + 1 < argc && g_npress < MAX_PRESS) {
            int f = 0, vk = 0, d = 2;
            if (sscanf(argv[++i], "%d:%d:%d", &f, &vk, &d) >= 2) { g_press[g_npress].frame = f; g_press[g_npress].vk = vk; g_press[g_npress].dur = d; g_npress++; }
        }
    }

    snprintf(logpath, sizeof logpath, "%s/runtime.log", g_save_dir);
    pt_log_open(logpath);
    pt_log("ptrun: dados=%s saves=%s", g_data_dir, g_save_dir);

    SDL_SetMainReady();
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_TIMER) != 0) pt_fatal("SDL_Init: %s", SDL_GetError());
    /* a janela sobe antes do pacote (o seletor de dados precisa dela); o jogo é 960x540 */
    if (!gfx_init(960, 540, 1280, 720, "Pizza Tower")) pt_fatal("falha ao abrir a janela");
    g_win = gfx_sdl_window(); g_gw = 960; g_gh = 540;
    {
        char path[700];
        if (use_picker || !vfs_mount(g_data_dir)) {
            char outdir[600];
            const char* roots[2];
            snprintf(outdir, sizeof outdir, "%s/..", g_save_dir);
            roots[0] = outdir; roots[1] = "D:";
            if (!picker_run(roots, 2, use_picker ? "" : "Dados não encontrados: escolha a pasta ou o .zip", path, sizeof path, picker_frame))
                return 0;
        }
        snprintf(g_data_dir, sizeof g_data_dir, "%s", vfs_root());
        pt_log("dados: %s%s", g_data_dir, vfs_is_zip() ? " (zip)" : "");
        snprintf(path, sizeof path, "%s/game.ptp", g_data_dir);
        if (!pkg_load(path)) pt_fatal("rode antes: python tools/converter/build_pkg.py");
    }
    if (g_pkg.window_w != 960 || g_pkg.window_h != 540) pt_log("aviso: janela do jogo %dx%d (esperado 960x540)", g_pkg.window_w, g_pkg.window_h);
    inst_system_init();
    builtins_resolve();
    tex_init(vram_mb << 20);
    tex_use_dxt(use_dxt);
    if (getenv("PT_ASYNC")) {
        tex_use_async(1); softpal_use_async(1);
#ifdef PT_AENGINE
        { extern void aud_use_async(int on); aud_use_async(1); }
#endif
    }   /* testa o carregamento em segundo plano do PS3 */
    draw_init(g_pkg.window_w, g_pkg.window_h);

    if (start_room_name[0]) {
        start_room = pkg_find_room(start_room_name);
        if (start_room < 0) pt_log("room '%s' não encontrada", start_room_name);
    }
    { extern void prof_init(void); prof_init(); }
    game_init();
    if (getenv("PT_DUMP_MAP")) { extern void ds_debug_dump_map(int); ds_debug_dump_map(atoi(getenv("PT_DUMP_MAP"))); }
    if (start_room >= 0) game_goto_room(start_room);

    next = plat_time_us();
    last_title = next;
    while (!g_game.quit) {
        int64_t frame_us, now;
        if (!plat_poll()) break;
        input_frame_begin();
        {
            static int64_t acc, worst;
            int64_t t0 = plat_time_us(), dt;
            game_step();
            dt = plat_time_us() - t0;
            acc += dt; if (dt > worst) worst = dt;
            if ((g_frame_no + 1) % 600 == 0) {
                pt_log("[perf f%llu] %s: média %.2f ms/frame, pior %.1f ms (lógica %.2f, desenho %.2f, present %.2f)",
                       (unsigned long long)g_frame_no + 1, g_pkg.room[g_game.room].name, acc / 600000.0, worst / 1000.0,
                       g_time_logic / 600000.0, g_time_draw / 600000.0, g_time_present / 600000.0);
                acc = worst = 0;
                g_time_logic = g_time_draw = g_time_present = 0;
            }
        }
        g_frame_no++;
        { extern void plat_audio_pump(void); plat_audio_pump(); }
        {   /* PT_GOTO=room@frame[,room@frame...]: troca de room em frames dados (depuração) */
            static const char* gt = (const char*)1;
            const char* p;
            if (gt == (const char*)1) {
                gt = getenv("PT_GOTO");
                if (gt && gt[0] == '@') {   /* PT_GOTO=@arquivo: lista longa num arquivo */
                    FILE* lf = fopen(gt + 1, "rb");
                    char* buf = NULL;
                    if (lf) {
                        long n;
                        fseek(lf, 0, SEEK_END); n = ftell(lf); fseek(lf, 0, SEEK_SET);
                        buf = (char*)pt_malloc((size_t)n + 1);
                        buf[fread(buf, 1, (size_t)n, lf)] = 0;
                        fclose(lf);
                    }
                    gt = buf;
                }
            }
            for (p = gt; p && *p; ) {
                const char* at = strchr(p, '@');
                const char* comma = strchr(p, ',');
                if (!at || (comma && comma < at)) break;
                if ((uint64_t)atoll(at + 1) == g_frame_no) {
                    char rn[128]; int r;
                    snprintf(rn, sizeof rn, "%.*s", (int)(at - p), p);
                    r = pkg_find_room(rn);
                    pt_log("PT_GOTO: %s (%d)", rn, r);
                    if (r >= 0) game_goto_room(r);
                }
                p = comma ? comma + 1 : NULL;
            }
        }
        {   /* PT_WARP=objeto@frame[+dx]: põe obj_player1 sobre a 1ª instância do objeto (depuração) */
            static const char* wp = (const char*)1;
            if (wp == (const char*)1) wp = getenv("PT_WARP");
            const char* w;
            for (w = wp; w && *w; w = strchr(w, ',') ? strchr(w, ',') + 1 : NULL)   /* vários: a@f1,b@f2 */
            if (strchr(w, '@') && (uint64_t)atoll(strchr(w, '@') + 1) == g_frame_no) {
                char on[128];
                Instance *t, *pl;
                const char* plus = strchr(w, '+');
                if (plus && strchr(w, ',') && plus > strchr(w, ',')) plus = NULL;
                snprintf(on, sizeof on, "%.*s", (int)(strchr(w, '@') - w), w);
                t = inst_first_of(pkg_find_object(on));
                pl = inst_first_of(pkg_find_object("obj_player1"));
                pt_log("PT_WARP: %s %s", on, t && pl ? "ok" : "não achou");
                if (t && pl) { pl->x = t->x + (plus ? atof(plus + 1) : 0); pl->y = t->y; }
            }
        }
        {   /* PT_KILL=objeto@frame: destrói (com evento Destroy) a 1ª instância do objeto (depuração) */
            static const char* kp = (const char*)1;
            if (kp == (const char*)1) kp = getenv("PT_KILL");
            if (kp && strchr(kp, '@') && (uint64_t)atoll(strchr(kp, '@') + 1) == g_frame_no) {
                char on[128];
                Instance* t;
                snprintf(on, sizeof on, "%.*s", (int)(strchr(kp, '@') - kp), kp);
                t = inst_first_of(pkg_find_object(on));
                pt_log("PT_KILL: %s %s", on, t ? "ok" : "não achou");
                if (t) inst_destroy(t, 1);
            }
        }
        { extern void prof_frame(uint64_t); prof_frame(g_frame_no); }
        frames_this_sec++;
        if (max_frames >= 0 && (long)g_frame_no >= max_frames) break;
        frame_us = (int64_t)(1000000.0 / (g_game.room_speed > 0 ? g_game.room_speed : 60));
        next += frame_us;
        now = plat_time_us();
        if (getenv("PT_HEADLESS")) next = now;          /* testes: sem esperar */
        else if (next > now) plat_sleep_us(next - now);
        /* atrasou (ex.: textura carregada no meio da cena): os próximos frames rodam sem esperar até
         * alcançar o relógio, para a imagem não ficar atrás da música (que toca em tempo real).
         * Só desiste de alcançar se o atraso passar de 2 s. */
        else if (now - next > 2000000) next = now;
        if (now - last_title >= 1000000) {
            char title[256];
            int mb, loads, ev;
            tex_stats(&mb, &loads, &ev);
            g_game.fps_real = frames_this_sec * 1000000.0 / (double)(now - last_title);
            snprintf(title, sizeof title, "%s | %s | %.0f fps | tex %d MB (%d cargas, %d descartes)",
                     g_pkg.game_name, g_pkg.room[g_game.room].name, g_game.fps_real, mb, loads, ev);
            SDL_SetWindowTitle(g_win, title);
            frames_this_sec = 0;
            last_title = now;
        }
    }
    { extern void prof_report(const char*); char pp[600]; snprintf(pp, sizeof pp, "%s/profile.txt", g_save_dir); prof_report(pp); }
    {   /* memória do processo: referência para o orçamento de 256 MB do PS3 */
        PROCESS_MEMORY_COUNTERS_EX pm;
        pm.cb = sizeof pm;
        if (GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&pm, sizeof pm))
            pt_log("memória: privada %u MB, pico do working set %u MB", (unsigned)(pm.PrivateUsage >> 20),
                   (unsigned)(pm.PeakWorkingSetSize >> 20));
    }
    { extern void plat_audio_close(void); plat_audio_close(); }
    pt_log("fim: %llu frames", (unsigned long long)g_frame_no);
    gfx_shutdown();
    SDL_Quit();
    return 0;
}
