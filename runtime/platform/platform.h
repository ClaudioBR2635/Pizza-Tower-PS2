/* SPDX-License-Identifier: GPL-3.0-or-later
 * Interface entre o núcleo (independente de plataforma) e os backends (sdl2/, ps3/).
 * Coordenadas de desenho já chegam em pixels do alvo atual (surface ou tela do jogo). */
#ifndef PT_PLATFORM_H
#define PT_PLATFORM_H

#include <stddef.h>
#include <stdint.h>

/* ---- gráficos ---- */
typedef struct GfxTex GfxTex;

typedef struct GfxVert {
    float x, y;
    float u, v;
    uint8_t r, g, b, a;
} GfxVert;

enum { GFX_BLEND_NORMAL = 0, GFX_BLEND_ADD = 1, GFX_BLEND_MAX = 2, GFX_BLEND_SUBTRACT = 3 };

int gfx_init(int game_w, int game_h, int win_w, int win_h, const char* title);
void gfx_shutdown(void);

GfxTex* gfx_tex_create(int w, int h, const uint8_t* rgba);   /* rgba pode ser NULL */
/* DXT5/BC3 (blocos padrão); NULL se o backend não suportar */
GfxTex* gfx_tex_create_dxt5(int w, int h, const uint8_t* blocks);
GfxTex* gfx_target_create(int w, int h);                      /* render target (surface) */
void gfx_tex_destroy(GfxTex* t);
/* textura RGBA cujos pixels são escritos depois, por outra thread (PS3: direto na memória de vídeo).
 * pixels/pitch: onde escrever; formato em argb (1 = bytes A,R,G,B; 0 = R,G,B,A). Ao terminar,
 * gfx_tex_mapped_done (na thread principal). NULL se o backend não suportar. */
GfxTex* gfx_tex_create_mapped(int w, int h, uint8_t** pixels, int* pitch, int* argb);
void gfx_tex_mapped_done(GfxTex* t);
/* memória de vídeo acabou: espera a GPU e libera já as texturas apagadas (que ela ainda podia
 * estar lendo); caro, só nesse caso */
void gfx_reclaim(void);
/* troca de paleta na GPU (shd_pal_swapper): pal = página RGBA exata com a paleta; p = (u da coluna
 * de chaves, u da coluna alvo, v do centro da 1a linha, altura de uma linha); pal NULL desliga.
 * gfx_palswap_supported() = 0 nos backends que não têm (aí vale a paleta por software). */
int gfx_palswap_supported(void);
/* Efeitos dos shaders simples do jogo sem GLSL (PS3): cor = lerp(textura*cor, k.rgb, k.w) + a.rgb,
 * u += sin(48*v + fase)*a.w. k NULL desliga. gfx_fx_supported() = 0 onde não existe. */
int gfx_fx_supported(void);
void gfx_fx(const float* k, const float* a, float phase);
void gfx_palswap(GfxTex* pal, const float* p, float nrows);
void gfx_tex_size(GfxTex* t, int* w, int* h);

/* NULL = tela do jogo (960x540) */
void gfx_set_target(GfxTex* t);
void gfx_clear(uint8_t r, uint8_t g, uint8_t b, uint8_t a);
void gfx_set_blend(int mode);
void gfx_set_clip(int on, int x, int y, int w, int h);

/* Desenha triângulos. tex NULL = cor sólida. n múltiplo de 3. */
void gfx_triangles(GfxTex* tex, const GfxVert* v, int n);

void gfx_present(void);   /* escala a tela do jogo para a janela e apresenta */
/* O próximo gfx_present não mostra nem espera o vsync (frame de recuperação depois de uma
 * travada, para a imagem alcançar a música). Backends sem vsync ignoram. */
void gfx_skip_next_present(void);

/* Transformação afim aplicada aos vértices (mundo -> pixels do alvo):
 * x' = m[0]*x + m[1]*y + m[4];  y' = m[2]*x + m[3]*y + m[5]. */
void gfx_set_transform(const float m[6]);

/* Blend no estilo do GM: fatores bm_* (1 zero, 2 one, 3 src_colour, 4 inv_src_colour,
 * 5 src_alpha, 6 inv_src_alpha, 7 dest_alpha, 8 inv_dest_alpha, 9 dest_colour,
 * 10 inv_dest_colour, 11 src_alpha_sat). gfx_set_blend usa os modos prontos. */
void gfx_set_blend_ext(int src, int dst);
void gfx_set_blend_enable(int on);
void gfx_set_colormask(int r, int g, int b, int a);
void gfx_set_alphatest(int on, float ref);
void gfx_set_texfilter(int linear);

/* Shaders (backends sem suporte retornam NULL e ignoram as chamadas). */
typedef struct GfxShader GfxShader;
GfxShader* gfx_shader_create(const char* vs, const char* fs, char* err, int errlen);
void gfx_shader_use(GfxShader* s);                       /* NULL = padrão */
int gfx_shader_uniform(GfxShader* s, const char* name);  /* -1 se não existe */
int gfx_shader_sampler(GfxShader* s, const char* name);  /* estágio de textura, -1 se não existe */
void gfx_shader_set_f(int loc, int ncomp, const float* v, int count);
void gfx_shader_set_i(int loc, int ncomp, const int* v, int count);
void gfx_texture_stage(int stage, GfxTex* t);             /* estágio >= 1 */

/* Lê a tela do jogo (game_w x game_h, BGRA, linha de cima primeiro). */
int gfx_read_screen(uint8_t* bgra);

/* ---- áudio (eventos no estilo FMOD Studio; ver runtime/builtins/bi_audio.c) ----
 * PC: FMOD Studio da cópia do usuário (audio_fmod.c). PS3: mini-engine própria.
 * Instâncias são números > 0; 0 = inválida. */
int aud_init(int max_channels);
void aud_shutdown(void);
void aud_update(void);
int aud_bank_load(const char* path);          /* caminho como o jogo passa (sound/Desktop/x.bank) */
int aud_bank_load_samples(const char* path);
int aud_event_create(const char* path);       /* devolve instância */
void aud_event_oneshot(const char* path, int is3d, double x, double y);
int aud_event_length(const char* path);       /* ms */
void aud_inst_start(int inst);
void aud_inst_stop(int inst, int immediate);
void aud_inst_release(int inst);
int aud_inst_playing(int inst);
void aud_inst_set_param(int inst, const char* name, double v, int ignore_seek);
double aud_inst_get_param(int inst, const char* name);
void aud_inst_set_paused(int inst, int paused);
int aud_inst_get_paused(int inst);
void aud_inst_set_paused_all(int paused);
void aud_inst_set_3d(int inst, double x, double y);
void aud_inst_set_timeline(int inst, int ms);
int aud_inst_get_timeline(int inst);
void aud_set_global_param(const char* name, double v, int ignore_seek);
double aud_get_global_param(const char* name);
void aud_set_listener(int idx, double x, double y);
void aud_set_num_listeners(int n);
void aud_hold_music(int ms);   /* para a música (não os efeitos) por ms; backends sem suporte ignoram */

/* Saída de áudio bruta (usada pela mini-engine runtime/audio/aengine.c): 48 kHz, estéreo, s16.
 * mix é chamado de outra thread; plat_audio_lock/unlock protegem o estado compartilhado. */
typedef void (*PlatAudioMix)(int16_t* out, int frames, void* ud);
int plat_audio_open(PlatAudioMix mix, void* ud);
void plat_audio_lock(void);
void plat_audio_unlock(void);

/* ---- entrada ---- */
int plat_poll(void);                   /* 0 = pediram para fechar */
int plat_key_down(int vk);             /* códigos vk_* do GameMaker */
int plat_pad_button(int pad, int btn); /* constantes gp_* */
double plat_pad_axis(int pad, int axis);
int plat_pad_connected(int pad);
void plat_mouse(double* x, double* y, int* buttons);

/* ---- tempo / arquivos ---- */
int64_t plat_time_us(void);
void plat_sleep_us(int64_t us);
const char* plat_data_dir(void);       /* onde está out/pkg */
const char* plat_save_dir(void);       /* saves/config graváveis */
const char* plat_cache_dir(void);      /* cache gravável que não vai para os saves (NULL = sem) */
/* Lista um diretório chamando cb para cada entrada (sem "." e ".."). Retorna 0 se não existir. */
/* Leitura de arquivo grande (o .zip dos dados, até 4 GB+) com offset de 64 bits.
 * PC/teste: stdio (file_stdio.c); PS3: chamadas lv2 diretas. */
typedef struct PlatFile PlatFile;
PlatFile* plat_file_open(const char* path);
uint64_t plat_file_size(PlatFile* f);
int plat_file_read_at(PlatFile* f, uint64_t off, void* buf, size_t n);   /* 1 = leu tudo */
void plat_file_close(PlatFile* f);   /* aceita NULL */
/* Threads e mutex (carregamento de texturas em segundo plano). */
typedef struct PlatMutex PlatMutex;
int plat_thread_start(void (*fn)(void*), void* arg);   /* 1 = ok */
PlatMutex* plat_mutex_create(void);
void plat_mutex_lock(PlatMutex* m);
void plat_mutex_unlock(PlatMutex* m);
/* O jogo gravou um save/config na pasta de saves: o PS3 copia a pasta para os Dados salvos do
 * sistema (logo depois, sem interface); no PC não faz nada. */
void plat_save_changed(void);
typedef void (*PlatDirCb)(const char* name, int is_dir, void* ud);
int plat_dir_list(const char* dir, PlatDirCb cb, void* ud);

#endif
