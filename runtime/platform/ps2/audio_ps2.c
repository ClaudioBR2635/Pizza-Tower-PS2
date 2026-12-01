#include <stdlib.h>
#include <pthread.h>
#include <audsrv.h>
#include "../platform.h"

static PlatAudioMix g_mix = NULL;
static void* g_ud = NULL;
static pthread_mutex_t g_aud_mtx = PTHREAD_MUTEX_INITIALIZER;
static volatile int g_aud_run = 0;

static void* audio_thread(void* arg) {
    (void)arg;
    int16_t buf[1024 * 2];
    while (g_aud_run) {
        if (g_mix) {
            pthread_mutex_lock(&g_aud_mtx);
            g_mix(buf, 1024, g_ud);
            pthread_mutex_unlock(&g_aud_mtx);
            audsrv_wait_audio(sizeof(buf));
            audsrv_play_audio((const char*)buf, sizeof(buf));
        }
    }
    return NULL;
}

int plat_audio_open(PlatAudioMix mix, void* ud) {
    struct audsrv_fmt_t fmt;
    if (audsrv_init() != 0) return 0;
    fmt.bits = 16;
    fmt.freq = 48000;
    fmt.channels = 2;
    audsrv_set_format(&fmt);
    audsrv_set_volume(MAX_VOLUME);

    g_mix = mix;
    g_ud = ud;
    g_aud_run = 1;
    pthread_t th;
    pthread_create(&th, NULL, audio_thread, NULL);
    pthread_detach(th);
    return 1;
}

void plat_audio_lock(void) { pthread_mutex_lock(&g_aud_mtx); }
void plat_audio_unlock(void) { pthread_mutex_unlock(&g_aud_mtx); }
