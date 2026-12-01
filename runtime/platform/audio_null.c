/* SPDX-License-Identifier: GPL-3.0-or-later
 * Áudio mudo: implementa a interface aud_* sem som (PS3 até a mini-engine ficar pronta).
 * Mantém só o estado que o jogo consulta (instâncias "tocando", parâmetros), para a
 * lógica que depende disso não travar. */
#include <string.h>
#include "platform.h"

#define MAXI 4096
static unsigned char g_play[MAXI], g_pause[MAXI];
static int g_n;

int aud_init(int max_channels) { (void)max_channels; return 1; }
void aud_shutdown(void) {}
void aud_update(void) {}
int aud_bank_load(const char* path) { (void)path; return 1; }
int aud_bank_load_samples(const char* path) { (void)path; return 1; }
int aud_event_create(const char* path) { (void)path; return g_n < MAXI - 1 ? ++g_n : MAXI - 1; }
void aud_event_oneshot(const char* path, int is3d, double x, double y) { (void)path; (void)is3d; (void)x; (void)y; }
int aud_event_length(const char* path) { (void)path; return 0; }
void aud_inst_start(int i) { if (i > 0 && i < MAXI) g_play[i] = 1; }
void aud_inst_stop(int i, int immediate) { (void)immediate; if (i > 0 && i < MAXI) g_play[i] = 0; }
void aud_inst_release(int i) { (void)i; }
int aud_inst_playing(int i) { return i > 0 && i < MAXI && g_play[i]; }
void aud_inst_set_param(int i, const char* n, double v, int s) { (void)i; (void)n; (void)v; (void)s; }
double aud_inst_get_param(int i, const char* n) { (void)i; (void)n; return 0; }
void aud_inst_set_paused(int i, int p) { if (i > 0 && i < MAXI) g_pause[i] = (unsigned char)p; }
int aud_inst_get_paused(int i) { return i > 0 && i < MAXI && g_pause[i]; }
void aud_inst_set_paused_all(int p) { memset(g_pause, p ? 1 : 0, sizeof g_pause); }
void aud_inst_set_3d(int i, double x, double y) { (void)i; (void)x; (void)y; }
void aud_inst_set_timeline(int i, int ms) { (void)i; (void)ms; }
int aud_inst_get_timeline(int i) { (void)i; return 0; }
void aud_set_global_param(const char* n, double v, int s) { (void)n; (void)v; (void)s; }
double aud_get_global_param(const char* n) { (void)n; return 0; }
void aud_set_listener(int idx, double x, double y) { (void)idx; (void)x; (void)y; }
void aud_set_num_listeners(int n) { (void)n; }
void aud_hold_music(int ms) { (void)ms; }
