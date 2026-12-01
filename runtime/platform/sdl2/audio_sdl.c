/* SPDX-License-Identifier: GPL-3.0-or-later
 * Saída de áudio do PC para a mini-engine (build "engine": testa no PC o mesmo áudio do PS3).
 * No modo --headless não abre o dispositivo; PT_AUDIO_WAV=arquivo grava a mistura (pull manual
 * a cada quadro, para testes automáticos). */
#include <SDL.h>
#include <stdio.h>
#include "../platform.h"
#include "../../core/common.h"

static SDL_AudioDeviceID g_dev;
static PlatAudioMix g_mix;
static void* g_ud;
static FILE* g_wav;
static long g_wav_frames;

static void SDLCALL cb(void* ud, Uint8* stream, int len) { (void)ud; g_mix((int16_t*)stream, len / 4, g_ud); }

int plat_audio_open(PlatAudioMix mix, void* ud) {
    SDL_AudioSpec want, have;
    g_mix = mix; g_ud = ud;
    if (getenv("PT_AUDIO_WAV")) {
        g_wav = fopen(getenv("PT_AUDIO_WAV"), "wb");
        if (g_wav) { static char hdr[44]; fwrite(hdr, 1, 44, g_wav); }
        return 1;
    }
    if (getenv("PT_HEADLESS")) return 1;
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) { pt_log("SDL audio: %s", SDL_GetError()); return 0; }
    SDL_zero(want);
    want.freq = 48000; want.format = AUDIO_S16SYS; want.channels = 2; want.samples = 1024; want.callback = cb;
    g_dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    if (!g_dev) { pt_log("SDL audio: %s", SDL_GetError()); return 0; }
    SDL_PauseAudioDevice(g_dev, 0);
    pt_log("áudio: mini-engine na saída do SDL (48 kHz)");
    return 1;
}
void plat_audio_lock(void) { if (g_dev) SDL_LockAudioDevice(g_dev); }
void plat_audio_unlock(void) { if (g_dev) SDL_UnlockAudioDevice(g_dev); }

/* chamado pelo loop a cada quadro no modo de gravação: 800 quadros de áudio = 1/60 s */
void plat_audio_pump(void) {
    int16_t buf[800 * 2];
    if (!g_wav) return;
    g_mix(buf, 800, g_ud);
    fwrite(buf, 4, 800, g_wav);
    g_wav_frames += 800;
}
void plat_audio_close(void) {
    unsigned char h[44] = "RIFF____WAVEfmt ";
    unsigned v;
    if (!g_wav) return;
#define LE32(o, x) do { v = (unsigned)(x); h[o] = (unsigned char)v; h[o + 1] = (unsigned char)(v >> 8); h[o + 2] = (unsigned char)(v >> 16); h[o + 3] = (unsigned char)(v >> 24); } while (0)
    LE32(4, 36 + g_wav_frames * 4);
    LE32(16, 16); h[20] = 1; h[21] = 0; h[22] = 2; h[23] = 0;
    LE32(24, 48000); LE32(28, 48000 * 4); h[32] = 4; h[33] = 0; h[34] = 16; h[35] = 0;
    memcpy(h + 36, "data", 4); LE32(40, g_wav_frames * 4);
    fseek(g_wav, 0, SEEK_SET);
    fwrite(h, 1, 44, g_wav);
    fclose(g_wav);
    g_wav = NULL;
}
