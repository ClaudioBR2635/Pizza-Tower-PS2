/* SPDX-License-Identifier: GPL-3.0-or-later
 * Áudio do PC: usa o FMOD Studio (fmodstudio.dll/fmod.dll) da instalação do próprio usuário,
 * carregado em runtime. Nada do FMOD é distribuído com o projeto; se a DLL não existir,
 * o jogo roda mudo. A pasta da instalação vem de out/pkg/pc_gamedir.txt (gravado pelo
 * conversor). Serve também de referência para a mini-engine do PS3.
 *
 * Variáveis de depuração: PT_AUDIO_LOG=1 loga cada evento novo; no modo --headless a
 * saída é muda (FMOD_OUTPUTTYPE_NOSOUND), mas a lógica dos eventos roda igual. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../platform.h"
#include "../../core/common.h"

#define FMOD_HEADER_VERSION 0x00020209   /* 2.02.09, a versão que o jogo traz */

typedef struct { float x, y, z; } FVec;
typedef struct { FVec position, velocity, forward, up; } F3D;
typedef int FRes;
typedef void FSys;    /* FMOD_STUDIO_SYSTEM */
typedef void FCore;   /* FMOD_SYSTEM */
typedef void FBank;
typedef void FDesc;
typedef void FInst;

#define FN(ret, name, args) static ret (__stdcall* p_##name) args;
#define FMOD_STUDIO_FUNCS(X) \
    X(FRes, FMOD_Studio_System_Create, (FSys**, unsigned)) \
    X(FRes, FMOD_Studio_System_GetCoreSystem, (FSys*, FCore**)) \
    X(FRes, FMOD_Studio_System_Initialize, (FSys*, int, unsigned, unsigned, void*)) \
    X(FRes, FMOD_Studio_System_Release, (FSys*)) \
    X(FRes, FMOD_Studio_System_Update, (FSys*)) \
    X(FRes, FMOD_Studio_System_LoadBankFile, (FSys*, const char*, unsigned, FBank**)) \
    X(FRes, FMOD_Studio_Bank_LoadSampleData, (FBank*)) \
    X(FRes, FMOD_Studio_System_GetEvent, (FSys*, const char*, FDesc**)) \
    X(FRes, FMOD_Studio_System_SetParameterByName, (FSys*, const char*, float, int)) \
    X(FRes, FMOD_Studio_System_GetParameterByName, (FSys*, const char*, float*, float*)) \
    X(FRes, FMOD_Studio_System_SetNumListeners, (FSys*, int)) \
    X(FRes, FMOD_Studio_System_SetListenerAttributes, (FSys*, int, const F3D*, const FVec*)) \
    X(FRes, FMOD_Studio_EventDescription_CreateInstance, (FDesc*, FInst**)) \
    X(FRes, FMOD_Studio_EventDescription_GetLength, (FDesc*, int*)) \
    X(FRes, FMOD_Studio_EventInstance_Start, (FInst*)) \
    X(FRes, FMOD_Studio_EventInstance_Stop, (FInst*, int)) \
    X(FRes, FMOD_Studio_EventInstance_Release, (FInst*)) \
    X(FRes, FMOD_Studio_EventInstance_GetPlaybackState, (FInst*, int*)) \
    X(FRes, FMOD_Studio_EventInstance_SetParameterByName, (FInst*, const char*, float, int)) \
    X(FRes, FMOD_Studio_EventInstance_GetParameterByName, (FInst*, const char*, float*, float*)) \
    X(FRes, FMOD_Studio_EventInstance_SetPaused, (FInst*, int)) \
    X(FRes, FMOD_Studio_EventInstance_GetPaused, (FInst*, int*)) \
    X(FRes, FMOD_Studio_EventInstance_Set3DAttributes, (FInst*, const F3D*)) \
    X(FRes, FMOD_Studio_EventInstance_SetTimelinePosition, (FInst*, int)) \
    X(FRes, FMOD_Studio_EventInstance_GetTimelinePosition, (FInst*, int*)) \
    X(int, FMOD_Studio_EventInstance_IsValid, (FInst*))
FMOD_STUDIO_FUNCS(FN)
static FRes (__stdcall* p_FMOD_System_SetOutput)(FCore*, int);

static FSys* g_sys;
static int g_ok;
static FInst** g_inst;      /* handle h -> g_inst[h - 1]; nunca reaproveitados */
static const char** g_ipath; /* caminho do evento (log) */
static int g_ninst, g_cap;
static char g_gamedir[600];
static int g_log = -1;

static int load_dlls(void) {
    char path[700];
    FILE* f;
    HMODULE core, studio;
    snprintf(path, sizeof path, "%s/pc_gamedir.txt", plat_data_dir());
    f = fopen(path, "r");
    if (!f) { pt_log("áudio: %s não existe (rode o conversor de novo); jogo mudo", path); return 0; }
    if (!fgets(g_gamedir, sizeof g_gamedir, f)) g_gamedir[0] = 0;
    fclose(f);
    g_gamedir[strcspn(g_gamedir, "\r\n")] = 0;
    snprintf(path, sizeof path, "%s\\fmod.dll", g_gamedir);
    core = LoadLibraryExA(path, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    snprintf(path, sizeof path, "%s\\fmodstudio.dll", g_gamedir);
    studio = LoadLibraryExA(path, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!core || !studio) { pt_log("áudio: FMOD não encontrado em %s; jogo mudo", g_gamedir); return 0; }
#define LOADF(ret, name, args) p_##name = (ret (__stdcall*) args)(void*)GetProcAddress(studio, #name); \
    if (!p_##name) { pt_log("áudio: falta %s na fmodstudio.dll", #name); return 0; }
    FMOD_STUDIO_FUNCS(LOADF)
    p_FMOD_System_SetOutput = (FRes (__stdcall*)(FCore*, int))(void*)GetProcAddress(core, "FMOD_System_SetOutput");
    return 1;
}

int aud_init(int max_channels) {
    FRes r;
    FCore* core = NULL;
    if (g_ok) return 1;
    g_log = getenv("PT_AUDIO_LOG") != NULL;
    if (!load_dlls()) return 0;
    r = p_FMOD_Studio_System_Create(&g_sys, FMOD_HEADER_VERSION);
    if (r) { pt_log("áudio: FMOD_Studio_System_Create = %d", r); return 0; }
    if (getenv("PT_HEADLESS") && p_FMOD_Studio_System_GetCoreSystem(g_sys, &core) == 0 && p_FMOD_System_SetOutput)
        p_FMOD_System_SetOutput(core, 2 /* NOSOUND */);
    r = p_FMOD_Studio_System_Initialize(g_sys, max_channels > 0 ? max_channels : 256, 0, 0, NULL);
    if (r) { pt_log("áudio: Initialize = %d", r); return 0; }
    g_ok = 1;
    pt_log("áudio: FMOD Studio da instalação do usuário (%s)", g_gamedir);
    return 1;
}
void aud_shutdown(void) { if (g_ok) { p_FMOD_Studio_System_Release(g_sys); g_ok = 0; } }
void aud_update(void) { if (g_ok) p_FMOD_Studio_System_Update(g_sys); }

/* "…/sound/Desktop/x.bank" do jogo -> pasta da instalação */
static const char* bank_path(const char* p) {
    static char b[900];
    const char* s = strstr(p, "sound/");
    if (!s) s = strstr(p, "sound\\");
    snprintf(b, sizeof b, "%s/%s", g_gamedir, s ? s : p);
    return b;
}
#define MAX_BANKS 16
static struct { char name[96]; FBank* b; } g_banks[MAX_BANKS];
static int g_nbanks;
int aud_bank_load(const char* path) {
    FBank* b = NULL;
    FRes r;
    if (!g_ok) return 0;
    r = p_FMOD_Studio_System_LoadBankFile(g_sys, bank_path(path), 0, &b);
    if (r || !b) { pt_log("áudio: bank %s falhou (%d)", bank_path(path), r); return 0; }
    if (g_nbanks < MAX_BANKS) { strncpy(g_banks[g_nbanks].name, path, 95); g_banks[g_nbanks].b = b; g_nbanks++; }
    pt_log("áudio: bank %s", bank_path(path));
    return 1;
}
int aud_bank_load_samples(const char* path) {
    int i;
    if (!g_ok) return 0;
    for (i = 0; i < g_nbanks; i++)
        if (!strcmp(g_banks[i].name, path)) return p_FMOD_Studio_Bank_LoadSampleData(g_banks[i].b) == 0;
    return 0;
}

/* caminhos repetem muito: guarda uma cópia por texto distinto */
static const char* path_intern(const char* p) {
    static char** tab;
    static int n, cap;
    int k;
    for (k = n - 1; k >= 0; k--) if (!strcmp(tab[k], p)) return tab[k];
    if (n == cap) { cap = cap ? cap * 2 : 256; tab = (char**)pt_realloc(tab, sizeof(char*) * (size_t)cap); }
    tab[n] = (char*)pt_malloc(strlen(p) + 1);
    strcpy(tab[n], p);
    return tab[n++];
}

static FDesc* desc(const char* path) {
    FDesc* d = NULL;
    if (!g_ok || p_FMOD_Studio_System_GetEvent(g_sys, path, &d)) {
        if (g_ok) pt_log_once(path, "áudio: evento não existe: %s", path);
        return NULL;
    }
    return d;
}
static FInst* get(int h) {
    FInst* i;
    if (!g_ok || h < 1 || h > g_ninst) return NULL;
    i = g_inst[h - 1];
    return (i && p_FMOD_Studio_EventInstance_IsValid(i)) ? i : NULL;
}
static void attrs(F3D* a, double x, double y) {
    memset(a, 0, sizeof *a);
    a->position.x = (float)x; a->position.y = (float)y;
    a->forward.z = 1; a->up.y = 1;
}

int aud_event_create(const char* path) {
    FDesc* d = desc(path);
    FInst* i = NULL;
    if (!d || p_FMOD_Studio_EventDescription_CreateInstance(d, &i) || !i) return 0;
    if (g_log) pt_log_once(path, "[áudio] instância: %s", path);
    if (g_ninst == g_cap) {
        g_cap = g_cap ? g_cap * 2 : 256;
        g_inst = (FInst**)pt_realloc(g_inst, sizeof(FInst*) * (size_t)g_cap);
        g_ipath = (const char**)pt_realloc((void*)g_ipath, sizeof(char*) * (size_t)g_cap);
    }
    g_ipath[g_ninst] = path_intern(path);
    g_inst[g_ninst++] = i;
    return g_ninst;
}
void aud_event_oneshot(const char* path, int is3d, double x, double y) {
    FDesc* d = desc(path);
    FInst* i = NULL;
    if (!d || p_FMOD_Studio_EventDescription_CreateInstance(d, &i) || !i) return;
    if (g_log) pt_log_once(path, "[áudio] one-shot: %s", path);
    if (is3d) { F3D a; attrs(&a, x, y); p_FMOD_Studio_EventInstance_Set3DAttributes(i, &a); }
    p_FMOD_Studio_EventInstance_Start(i);
    p_FMOD_Studio_EventInstance_Release(i);
}
int aud_event_length(const char* path) {
    FDesc* d = desc(path);
    int ms = 0;
    if (d) p_FMOD_Studio_EventDescription_GetLength(d, &ms);
    return ms;
}
void aud_inst_start(int h) {
    FInst* i = get(h);
    if (!i) return;
    if (g_log && !strncmp(g_ipath[h - 1], "event:/music", 12)) pt_log("[áudio] toca %s", g_ipath[h - 1]);
    p_FMOD_Studio_EventInstance_Start(i);
}
void aud_inst_stop(int h, int immediate) { FInst* i = get(h); if (i) p_FMOD_Studio_EventInstance_Stop(i, immediate ? 1 : 0); }
void aud_inst_release(int h) { FInst* i = get(h); if (i) p_FMOD_Studio_EventInstance_Release(i); }
int aud_inst_playing(int h) {
    FInst* i = get(h);
    int st = 2;
    if (!i) return 0;
    p_FMOD_Studio_EventInstance_GetPlaybackState(i, &st);
    return st != 2;   /* STOPPED */
}
void aud_inst_set_param(int h, const char* name, double v, int ignore_seek) {
    FInst* i = get(h);
    if (i) p_FMOD_Studio_EventInstance_SetParameterByName(i, name, (float)v, ignore_seek);
}
double aud_inst_get_param(int h, const char* name) {
    FInst* i = get(h);
    float v = 0, f = 0;
    if (i) p_FMOD_Studio_EventInstance_GetParameterByName(i, name, &v, &f);
    return v;
}
void aud_inst_set_paused(int h, int paused) { FInst* i = get(h); if (i) p_FMOD_Studio_EventInstance_SetPaused(i, paused); }
int aud_inst_get_paused(int h) { FInst* i = get(h); int p = 0; if (i) p_FMOD_Studio_EventInstance_GetPaused(i, &p); return p; }
void aud_inst_set_paused_all(int paused) {
    int k;
    for (k = 1; k <= g_ninst; k++) { FInst* i = get(k); if (i) p_FMOD_Studio_EventInstance_SetPaused(i, paused); }
}
void aud_inst_set_3d(int h, double x, double y) {
    FInst* i = get(h);
    F3D a;
    if (!i) return;
    attrs(&a, x, y);
    p_FMOD_Studio_EventInstance_Set3DAttributes(i, &a);
}
void aud_inst_set_timeline(int h, int ms) { FInst* i = get(h); if (i) p_FMOD_Studio_EventInstance_SetTimelinePosition(i, ms); }
int aud_inst_get_timeline(int h) { FInst* i = get(h); int ms = 0; if (i) p_FMOD_Studio_EventInstance_GetTimelinePosition(i, &ms); return ms; }
void aud_set_global_param(const char* name, double v, int ignore_seek) {
    if (g_ok) p_FMOD_Studio_System_SetParameterByName(g_sys, name, (float)v, ignore_seek);
}
double aud_get_global_param(const char* name) {
    float v = 0, f = 0;
    if (g_ok) p_FMOD_Studio_System_GetParameterByName(g_sys, name, &v, &f);
    return v;
}
void aud_set_listener(int idx, double x, double y) {
    F3D a;
    if (!g_ok) return;
    attrs(&a, x, y);
    p_FMOD_Studio_System_SetListenerAttributes(g_sys, idx, &a, NULL);
}
void aud_set_num_listeners(int n) { if (g_ok && n > 0) p_FMOD_Studio_System_SetNumListeners(g_sys, n); }
void aud_hold_music(int ms) { (void)ms; }   /* PC: FMOD em tempo real, sem travadas que precisem disso */
