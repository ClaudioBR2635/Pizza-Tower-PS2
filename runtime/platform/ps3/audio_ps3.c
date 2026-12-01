/* SPDX-License-Identifier: GPL-3.0-or-later
 * Saída de áudio do PS3 para a mini-engine (runtime/audio/aengine.c): porta de 2 canais da
 * libaudio (48 kHz, blocos de 256 amostras float), alimentada por uma thread que acorda a cada
 * bloco consumido (fila de notificação) e mantém ~4 blocos (~21 ms) à frente da leitura. */
#include <string.h>
#include <audio/audio.h>
#include <sys/thread.h>
#include <sys/mutex.h>
#include <sys/event_queue.h>
#include "../platform.h"
#include "../../core/common.h"

#define NBLOCKS 16
#define AHEAD 4

static PlatAudioMix g_mix;
static void* g_ud;
static sys_mutex_t g_mtx;
static int g_ok;
static u32 g_port;
static audioPortConfig g_cfg;
static sys_event_queue_t g_q;
static sys_ipc_key_t g_key;
static sys_ppu_thread_t g_thr;
static volatile int g_quit;

void plat_audio_lock(void) { if (g_ok) sysMutexLock(g_mtx, 0); }
void plat_audio_unlock(void) { if (g_ok) sysMutexUnlock(g_mtx); }

static void fill(u32 block) {
    int16_t tmp[AUDIO_BLOCK_SAMPLES * 2];
    float* dst = (float*)(u64)g_cfg.audioDataStart + (size_t)block * 2 * AUDIO_BLOCK_SAMPLES;
    int i;
    extern int g_ps3_xmb;
    if (g_ps3_xmb) memset(tmp, 0, sizeof tmp);   /* XMB aberto: jogo pausado, som também (o mixer não avança) */
    else {
        sysMutexLock(g_mtx, 0);
        g_mix(tmp, AUDIO_BLOCK_SAMPLES, g_ud);
        sysMutexUnlock(g_mtx);
    }
    for (i = 0; i < AUDIO_BLOCK_SAMPLES * 2; i++) dst[i] = tmp[i] * (1.0f / 32768.0f);
}

static void thread_main(void* arg) {
    u32 wi = 0;
    (void)arg;
    while (!g_quit) {
        sys_event_t ev;
        u32 ri, target;
        sysEventQueueReceive(g_q, &ev, 20 * 1000);
        ri = (u32)(*(volatile u64*)(u64)g_cfg.readIndex);
        target = (ri + AHEAD) % NBLOCKS;
        while (wi != target) { fill(wi); wi = (wi + 1) % NBLOCKS; }
    }
    sysThreadExit(0);
}

int plat_audio_open(PlatAudioMix mix, void* ud) {
    audioPortParam p;
    sys_mutex_attr_t ma;
    g_mix = mix; g_ud = ud;
    sysMutexAttrInitialize(ma);
    if (sysMutexCreate(&g_mtx, &ma) != 0) return 0;
    if (audioInit() != 0) { pt_log("áudio: audioInit falhou"); return 0; }
    memset(&p, 0, sizeof p);
    p.numChannels = AUDIO_PORT_2CH;
    p.numBlocks = AUDIO_BLOCK_16;
    if (audioPortOpen(&p, &g_port) != 0) { pt_log("áudio: audioPortOpen falhou"); return 0; }
    audioGetPortConfig(g_port, &g_cfg);
    if (audioCreateNotifyEventQueue(&g_q, &g_key) != 0 || audioSetNotifyEventQueue(g_key) != 0) {
        pt_log("áudio: fila de notificação falhou"); return 0;
    }
    g_ok = 1;
    audioPortStart(g_port);
    if (sysThreadCreate(&g_thr, thread_main, NULL, 100, 0x8000, THREAD_JOINABLE, (char*)"pt_audio") != 0) {
        pt_log("áudio: thread falhou"); return 0;
    }
    pt_log("áudio: libaudio, porta %u, %u blocos", (unsigned)g_port, (unsigned)g_cfg.numBlocks);
    return 1;
}
