/* SPDX-License-Identifier: GPL-3.0-or-later
 * Backend gráfico do PS3: RSX via libgcm/librsx do PSL1GHT. Modo "safe": sem shaders do jogo
 * (gfx_shader_* são no-op); só textura × cor, blend, alpha test, scissor e render targets.
 *
 * Decisões (as mesmas que já funcionaram em hardware real em outro port do usuário):
 * - buffer de comandos próprio na memória principal mapeada, em DUAS metades (e os vértices
 *   também): a CPU monta o quadro N numa metade enquanto a RSX desenha o N-1 na outra. No fim de
 *   cada quadro um label (65) recebe o número do quadro; antes de reaproveitar uma metade a CPU
 *   espera esse número (antes ela esperava a RSX terminar o quadro inteiro: ~5 ms parada por
 *   quadro no console). Troca de metade com JUMP (o buffer padrão congelava o console ao dar a
 *   volta);
 * - a CPU transforma os vértices para clip space; o vertex program só repassa atributos;
 * - texturas e surfaces em A8R8G8B8 linear na memória local da RSX (bytes A,R,G,B);
 * - a tela do jogo (960x540) é um alvo próprio, escalado para a saída de vídeo no gfx_present;
 * - liberações de textura/surface ficam pendentes até a RSX terminar o quadro.
 * Coordenadas: linha 0 da surface = topo (igual ao backend OpenGL do PC). */
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ppu-asm.h>
#include <rsx/rsx.h>
#include <sysutil/video.h>
#include <sys/systime.h>
#include "../platform.h"
#include "../../core/common.h"

extern const u8 g_ps3_vpo[];   /* shaders/rsx_vp.vasm (cgcomp -a), embutidos pelo Makefile */
extern const u8 g_ps3_fpo[];
extern const u8 g_ps3_fpo_fx[];
extern const u8 g_ps3_fpo_pal[];

#define HOST_SIZE (32 * 1024 * 1024)
#define CB_OFFSET (1 * 1024 * 1024)
#define CB_SIZE (3 * 1024 * 1024)
#define VBO_OFFSET (4 * 1024 * 1024)
#define VBO_SIZE (16 * 1024 * 1024)
#define NUM_BUFFERS 2
#define CB_HALF (CB_SIZE / 2)
#define VBO_HALF ((VBO_SIZE / 2) / (u32)sizeof(RVert))   /* vértices por metade */
#define FRAME_LABEL 65
int g_ps3_xmb;   /* o XMB do sistema está desenhando por cima (sysutil 0x121..0x122) */
#define CMD_JUMP 0x20000000u
#define DEPTH_PITCH 4096

/* TEX0 = (u, v, linhas da paleta); TEX1 = parâmetros da paleta (rsx_fp_pal.fasm) */
/* TEX2 = soma de cor e amplitude da ondulação (rsx_fp_fx.fasm); com efeito ligado, TEX0.z = fase e
 * TEX1 = (K, f) */
typedef struct { float x, y, z, w; u8 r, g, b, a; float u, v, n; float pk, pt, pv, pdv; float ar, ag, ab, aa; } RVert;   /* 64 bytes */

struct GfxTex { void* mem; u32 offset; int w, h, pitch, dxt; };

static gcmContextData* g_ctx;
static void* g_host;
static u32 g_cb_offset;
static u32 g_dw, g_dh, g_dpitch;              /* saída de vídeo */
static u32* g_disp[NUM_BUFFERS];
static u32 g_disp_off[NUM_BUFFERS];
static int g_cur_buf, g_first_flip = 1;
static void* g_depth; static u32 g_depth_off;
static rsxVertexProgram* g_vp; static void* g_vp_ucode;
static rsxFragmentProgram* g_fp; static u32 g_fp_off;
static rsxFragmentProgram* g_fp_pal; static u32 g_fp_pal_off;
static int g_fp_cur = -1;              /* 0 padrão, 1 paleta (o que está carregado na RSX) */
static GfxTex* g_pal_tex;              /* != NULL: troca de paleta ligada */
static rsxFragmentProgram* g_fp_fx; static u32 g_fp_fx_off;
static int g_fx_on;                    /* efeito de shader do jogo emulado (gfx_fx) */
static float g_fx_k[4], g_fx_a[4], g_fx_ph;
static float g_pal_p[4], g_pal_n;
static GfxTex g_white, g_screen, g_disp_tgt;
static GfxTex* g_target;
static int g_gw, g_gh;
static u32 g_label_ref;
static u32* g_cb_base;         /* começo do buffer de comandos (memória da CPU) */
static int g_half;             /* metade em uso pelo quadro que está sendo montado */
static u32 g_frame_id;         /* quadros enviados */

/* estado */
static float g_m[6] = { 1, 0, 0, 1, 0, 0 };
static int g_blend_on = 1;
static u16 g_bsrc = GCM_SRC_ALPHA, g_bdst = GCM_ONE_MINUS_SRC_ALPHA;
static int g_atest; static float g_aref;
static u32 g_cmask = GCM_COLOR_MASK_R | GCM_COLOR_MASK_G | GCM_COLOR_MASK_B | GCM_COLOR_MASK_A;
static int g_clip_on, g_cx, g_cy, g_cw, g_ch;
static int g_filter;
static int g_tex_dirty = 1;      /* invalida o cache de textura antes do próximo desenho */

/* lote */
static RVert* g_vbo;
static u32 g_vbo_pos, g_batch_start, g_batch_n;
static GfxTex* g_btex;
static int g_applied;            /* estado já enviado para a RSX neste alvo */

/* liberações pendentes: do quadro em montagem e do anterior (ainda pode estar na RSX) */
#define MAX_PENDING 256
static void* g_pending[MAX_PENDING];
static int g_npending;
static void* g_pending_prev[MAX_PENDING];
static int g_npending_prev;

static void sync_rsx(void);

/* -------------------------------------------------------------- comandos */
static void rsx_sleep(void) { sysUsleep(100); }

static u32 half_offset(int h) { return g_cb_offset + (u32)h * CB_HALF; }
/* manda a RSX executar até onde a CPU escreveu (substitui o rsxFlushBuffer: as metades são nossas) */
static void kick(void) {
    gcmControlRegister* ctrl = gcmGetControlRegister();
    __sync_synchronize();
    ctrl->put = g_cb_offset + (u32)((u8*)g_ctx->current - (u8*)g_cb_base);
}
static void use_half(int h) {
    g_half = h;
    g_ctx->begin = g_cb_base + (size_t)h * (CB_HALF / 4);
    g_ctx->end = g_ctx->begin + CB_HALF / 4 - 256;   /* folga para JUMP/label/flip no fim */
    g_ctx->current = g_ctx->begin;
}
/* espera a RSX esvaziar tudo e volta ao começo da metade atual */
static void jump_to_start(void) {
    gcmControlRegister* ctrl = gcmGetControlRegister();
    s64 t0 = sysGetSystemTime();
    int reported = 0;
    u32 start = half_offset(g_half);
    *g_ctx->current = CMD_JUMP | start;
    g_ctx->current = g_ctx->begin;
    __sync_synchronize();
    ctrl->put = start;
    while (ctrl->get != start) {
        if (!reported && sysGetSystemTime() - t0 > 3000000) { pt_log("rsx: TRAVOU ao rebobinar (get=%08x)", (unsigned)ctrl->get); reported = 1; }
        rsx_sleep();
    }
}
static s32 cb_full(gcmContextData* c, u32 count) {
    (void)c; (void)count;
    /* um quadro sozinho encheu o buffer: espera a RSX e volta ao começo */
    jump_to_start();
    return 0;
}
static int own_command_buffer(void) {
    gcmContextData* old = g_ctx;
    u32* buf = (u32*)((u8*)g_host + CB_OFFSET);
    if (rsxAddressToOffset(buf, &g_cb_offset) != 0) { pt_log("rsx: sem offset para o buffer de comandos"); return 0; }
    rsxFlushBuffer(old);
    rsxSetCurrentBuffer(&g_ctx, buf, CB_SIZE);
    rsxSetUserCallback((gcmContextCallback)__get_opd32(cb_full));
    g_cb_base = buf;
    use_half(0);
    jump_to_start();
    *(volatile u32*)gcmGetLabelAddress(FRAME_LABEL) = 0;
    return 1;
}

/* Espera a RSX terminar tudo (label). Loga se passar de 3 s (travamento). */
static void sync_rsx(void) {
    volatile u32* label = (volatile u32*)gcmGetLabelAddress(64);
    const u32 ref = ++g_label_ref;
    s64 t0 = sysGetSystemTime();
    int reported = 0;
    rsxSetWriteBackendLabel(g_ctx, 64, ref);
    kick();
    while (*label != ref) {
        if (!reported && sysGetSystemTime() - t0 > 3000000) { pt_log("rsx: TRAVOU esperando o quadro"); reported = 1; }
        rsx_sleep();
    }
}

/* ---------------------------------------------------------------- alvo */
static void apply_target(GfxTex* t) {
    gcmSurface sf;
    float scale[4], offset[4];
    int i;
    memset(&sf, 0, sizeof sf);
    sf.colorFormat = GCM_SURFACE_A8R8G8B8;
    sf.colorTarget = GCM_SURFACE_TARGET_0;
    sf.colorLocation[0] = GCM_LOCATION_RSX;
    sf.colorOffset[0] = t->offset;
    sf.colorPitch[0] = (u32)t->pitch;
    for (i = 1; i < GCM_MAX_MRT_COUNT; i++) { sf.colorLocation[i] = GCM_LOCATION_RSX; sf.colorOffset[i] = 0; sf.colorPitch[i] = 64; }
    sf.depthFormat = GCM_SURFACE_ZETA_Z16;
    sf.depthLocation = GCM_LOCATION_RSX;
    sf.depthOffset = g_depth_off;
    sf.depthPitch = DEPTH_PITCH;
    sf.type = GCM_SURFACE_TYPE_LINEAR;
    sf.antiAlias = GCM_SURFACE_CENTER_1;
    sf.width = (u16)t->w; sf.height = (u16)t->h;
    sf.x = 0; sf.y = 0;
    rsxSetSurface(g_ctx, &sf);
    scale[0] = t->w * 0.5f; scale[1] = t->h * -0.5f; scale[2] = 0.5f; scale[3] = 0;
    offset[0] = t->w * 0.5f; offset[1] = t->h * 0.5f; offset[2] = 0.5f; offset[3] = 0;
    rsxSetViewport(g_ctx, 0, 0, (u16)t->w, (u16)t->h, 0.0f, 1.0f, scale, offset);
    for (i = 0; i < 8; i++) rsxSetViewportClip(g_ctx, (u8)i, (u16)t->w, (u16)t->h);
    g_applied = 0;
}

static void apply_static(void) {
    rsxSetZMinMaxControl(g_ctx, GCM_FALSE, GCM_TRUE, GCM_FALSE);
    rsxSetUserClipPlaneControl(g_ctx, GCM_USER_CLIP_PLANE_DISABLE, GCM_USER_CLIP_PLANE_DISABLE, GCM_USER_CLIP_PLANE_DISABLE,
                               GCM_USER_CLIP_PLANE_DISABLE, GCM_USER_CLIP_PLANE_DISABLE, GCM_USER_CLIP_PLANE_DISABLE);
    rsxSetCullFaceEnable(g_ctx, GCM_FALSE);
    rsxSetShadeModel(g_ctx, GCM_SHADE_MODEL_SMOOTH);
    rsxSetDitherEnable(g_ctx, GCM_FALSE);
    rsxSetDepthTestEnable(g_ctx, GCM_FALSE);
    rsxSetDepthWriteEnable(g_ctx, GCM_FALSE);
    rsxSetColorMaskMrt(g_ctx, 0);
    rsxSetFrontFace(g_ctx, GCM_FRONTFACE_CCW);
    rsxLoadVertexProgram(g_ctx, g_vp, g_vp_ucode);
    rsxLoadFragmentProgramLocation(g_ctx, g_fp, g_fp_off, GCM_LOCATION_RSX);
    g_fp_cur = 0;
}

static void load_tex_unit(int unit, GfxTex* tex, int linear) {
    gcmTexture t;
    memset(&t, 0, sizeof t);
    t.format = tex->dxt ? GCM_TEXTURE_FORMAT_DXT45 : (GCM_TEXTURE_FORMAT_A8R8G8B8 | GCM_TEXTURE_FORMAT_LIN);
    t.mipmap = 1;
    t.dimension = GCM_TEXTURE_DIMS_2D;
    t.cubemap = GCM_FALSE;
    t.remap = ((GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_B_SHIFT) |
               (GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_G_SHIFT) |
               (GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_R_SHIFT) |
               (GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_A_SHIFT) |
               (GCM_TEXTURE_REMAP_COLOR_B << GCM_TEXTURE_REMAP_COLOR_B_SHIFT) |
               (GCM_TEXTURE_REMAP_COLOR_G << GCM_TEXTURE_REMAP_COLOR_G_SHIFT) |
               (GCM_TEXTURE_REMAP_COLOR_R << GCM_TEXTURE_REMAP_COLOR_R_SHIFT) |
               (GCM_TEXTURE_REMAP_COLOR_A << GCM_TEXTURE_REMAP_COLOR_A_SHIFT));
    t.width = (u16)tex->w; t.height = (u16)tex->h; t.depth = 1;
    t.location = GCM_LOCATION_RSX;
    t.pitch = (u32)tex->pitch;
    t.offset = tex->offset;
    rsxLoadTexture(g_ctx, (u8)unit, &t);
    rsxTextureControl(g_ctx, (u8)unit, GCM_TRUE, 0 << 8, 12 << 8, GCM_TEXTURE_MAX_ANISO_1);
    if (linear) rsxTextureFilter(g_ctx, (u8)unit, 0, GCM_TEXTURE_LINEAR, GCM_TEXTURE_LINEAR, GCM_TEXTURE_CONVOLUTION_QUINCUNX);
    else rsxTextureFilter(g_ctx, (u8)unit, 0, GCM_TEXTURE_NEAREST, GCM_TEXTURE_NEAREST, GCM_TEXTURE_CONVOLUTION_QUINCUNX);
    rsxTextureWrapMode(g_ctx, (u8)unit, GCM_TEXTURE_CLAMP_TO_EDGE, GCM_TEXTURE_CLAMP_TO_EDGE, GCM_TEXTURE_CLAMP_TO_EDGE, 0, GCM_TEXTURE_ZFUNC_LESS, 0);
}

static void apply_state(GfxTex* tex) {
    gcmTexture t;
    if (g_tex_dirty) { rsxInvalidateTextureCache(g_ctx, GCM_INVALIDATE_TEXTURE); g_tex_dirty = 0; }
    memset(&t, 0, sizeof t);
    t.format = tex->dxt ? GCM_TEXTURE_FORMAT_DXT45 : (GCM_TEXTURE_FORMAT_A8R8G8B8 | GCM_TEXTURE_FORMAT_LIN);
    t.mipmap = 1;
    t.dimension = GCM_TEXTURE_DIMS_2D;
    t.cubemap = GCM_FALSE;
    t.remap = ((GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_B_SHIFT) |
               (GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_G_SHIFT) |
               (GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_R_SHIFT) |
               (GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_A_SHIFT) |
               (GCM_TEXTURE_REMAP_COLOR_B << GCM_TEXTURE_REMAP_COLOR_B_SHIFT) |
               (GCM_TEXTURE_REMAP_COLOR_G << GCM_TEXTURE_REMAP_COLOR_G_SHIFT) |
               (GCM_TEXTURE_REMAP_COLOR_R << GCM_TEXTURE_REMAP_COLOR_R_SHIFT) |
               (GCM_TEXTURE_REMAP_COLOR_A << GCM_TEXTURE_REMAP_COLOR_A_SHIFT));
    t.width = (u16)tex->w; t.height = (u16)tex->h; t.depth = 1;
    t.location = GCM_LOCATION_RSX;
    t.pitch = (u32)tex->pitch;
    t.offset = tex->offset;
    rsxLoadTexture(g_ctx, 0, &t);
    rsxTextureControl(g_ctx, 0, GCM_TRUE, 0 << 8, 12 << 8, GCM_TEXTURE_MAX_ANISO_1);
    if (g_filter) rsxTextureFilter(g_ctx, 0, 0, GCM_TEXTURE_LINEAR, GCM_TEXTURE_LINEAR, GCM_TEXTURE_CONVOLUTION_QUINCUNX);
    else rsxTextureFilter(g_ctx, 0, 0, GCM_TEXTURE_NEAREST, GCM_TEXTURE_NEAREST, GCM_TEXTURE_CONVOLUTION_QUINCUNX);
    rsxTextureWrapMode(g_ctx, 0, GCM_TEXTURE_CLAMP_TO_EDGE, GCM_TEXTURE_CLAMP_TO_EDGE, GCM_TEXTURE_CLAMP_TO_EDGE, 0, GCM_TEXTURE_ZFUNC_LESS, 0);
    /* troca de paleta: fragment program próprio + a página da paleta na unidade 1 */
    if (g_pal_tex) {
        load_tex_unit(1, g_pal_tex, 0);
        if (g_fp_cur != 1) { rsxLoadFragmentProgramLocation(g_ctx, g_fp_pal, g_fp_pal_off, GCM_LOCATION_RSX); g_fp_cur = 1; }
    } else if (g_fx_on) {
        if (g_fp_cur != 2) { rsxLoadFragmentProgramLocation(g_ctx, g_fp_fx, g_fp_fx_off, GCM_LOCATION_RSX); g_fp_cur = 2; }
    } else if (g_fp_cur != 0) {
        rsxLoadFragmentProgramLocation(g_ctx, g_fp, g_fp_off, GCM_LOCATION_RSX);
        g_fp_cur = 0;
    }
    if (!g_applied) {
        rsxSetBlendEnable(g_ctx, g_blend_on ? GCM_TRUE : GCM_FALSE);
        /* GM: mesmos fatores para cor e alpha */
        rsxSetBlendFunc(g_ctx, g_bsrc, g_bdst, g_bsrc, g_bdst);
        rsxSetBlendEquation(g_ctx, GCM_FUNC_ADD, GCM_FUNC_ADD);
        rsxSetAlphaTestEnable(g_ctx, g_atest ? GCM_TRUE : GCM_FALSE);
        rsxSetAlphaFunc(g_ctx, GCM_GREATER, (u32)(g_aref * 255.0f));
        rsxSetColorMask(g_ctx, g_cmask);
        if (g_clip_on) rsxSetScissor(g_ctx, (u16)g_cx, (u16)g_cy, (u16)g_cw, (u16)g_ch);
        else rsxSetScissor(g_ctx, 0, 0, 4095, 4095);
        g_applied = 1;
    }
}

static void flush(void) {
    u32 off;
    const u32 stride = sizeof(RVert);
    RVert* base;
    if (!g_batch_n) return;
    apply_state(g_btex ? g_btex : &g_white);
    base = g_vbo + g_batch_start;
    rsxInvalidateVertexCache(g_ctx);
    rsxAddressToOffset(&base->x, &off);
    rsxBindVertexArrayAttrib(g_ctx, GCM_VERTEX_ATTRIB_POS, 0, off, stride, 4, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_CELL);
    rsxAddressToOffset(&base->r, &off);
    rsxBindVertexArrayAttrib(g_ctx, GCM_VERTEX_ATTRIB_COLOR0, 0, off, stride, 4, GCM_VERTEX_DATA_TYPE_U8, GCM_LOCATION_CELL);
    rsxAddressToOffset(&base->u, &off);
    rsxBindVertexArrayAttrib(g_ctx, GCM_VERTEX_ATTRIB_TEX0, 0, off, stride, 3, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_CELL);
    rsxAddressToOffset(&base->pk, &off);
    rsxBindVertexArrayAttrib(g_ctx, GCM_VERTEX_ATTRIB_TEX1, 0, off, stride, 4, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_CELL);
    rsxAddressToOffset(&base->ar, &off);
    rsxBindVertexArrayAttrib(g_ctx, GCM_VERTEX_ATTRIB_TEX2, 0, off, stride, 4, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_CELL);
    rsxDrawVertexArray(g_ctx, GCM_TYPE_TRIANGLES, 0, g_batch_n);
    g_batch_start = g_vbo_pos;
    g_batch_n = 0;
}

/* Muda estado que vai para a RSX: esvazia o lote e reenviará tudo no próximo desenho. */
static void state_changed(void) { flush(); g_applied = 0; }

/* ---------------------------------------------------------------- init */
static int alloc_target(GfxTex* t, int w, int h) {
    t->w = w; t->h = h;
    t->pitch = (w * 4 + 63) & ~63;
    t->mem = rsxMemalign(64, (u32)(t->pitch * h));
    if (!t->mem || rsxAddressToOffset(t->mem, &t->offset) != 0) { t->mem = NULL; return 0; }
    memset(t->mem, 0, (size_t)(t->pitch * h));
    return 1;
}

int gfx_init(int game_w, int game_h, int win_w, int win_h, const char* title) {
    videoState state;
    videoResolution res;
    videoConfiguration vc;
    void* ucode;
    u32 size;
    int i;
    (void)win_w; (void)win_h; (void)title;
    g_gw = game_w; g_gh = game_h;
    g_host = memalign(1024 * 1024, HOST_SIZE);
    if (!g_host || rsxInit(&g_ctx, 0x100000, HOST_SIZE, g_host) != 0 || !g_ctx) { pt_log("rsx: rsxInit falhou"); return 0; }
    if (!own_command_buffer()) return 0;
    if (videoGetState(0, 0, &state) != 0 || state.state != 0 || videoGetResolution(state.displayMode.resolution, &res) != 0) {
        pt_log("rsx: videoGetState falhou"); return 0;
    }
    memset(&vc, 0, sizeof vc);
    vc.resolution = state.displayMode.resolution;
    vc.format = VIDEO_BUFFER_FORMAT_XRGB;
    vc.pitch = res.width * 4;
    vc.aspect = state.displayMode.aspect;
    if (videoConfigure(0, &vc, NULL, 0) != 0) { pt_log("rsx: videoConfigure falhou"); return 0; }
    videoGetState(0, 0, &state);
    g_dw = res.width; g_dh = res.height; g_dpitch = g_dw * 4;
    gcmSetFlipMode(GCM_FLIP_VSYNC);
    for (i = 0; i < NUM_BUFFERS; i++) {
        g_disp[i] = (u32*)rsxMemalign(64, g_dpitch * g_dh);
        if (!g_disp[i] || rsxAddressToOffset(g_disp[i], &g_disp_off[i]) != 0) { pt_log("rsx: sem memória para a tela"); return 0; }
        memset(g_disp[i], 0, g_dpitch * g_dh);
        gcmSetDisplayBuffer((u8)i, g_disp_off[i], g_dpitch, g_dw, g_dh);
    }
    /* depth não é usado, mas fica um buffer válido do tamanho de qualquer surface (até 2048x2048) */
    g_depth = rsxMemalign(64, DEPTH_PITCH * 2048);
    if (!g_depth || rsxAddressToOffset(g_depth, &g_depth_off) != 0) { pt_log("rsx: sem memória para o depth"); return 0; }
    gcmResetFlipStatus();

    /* programas */
    g_vp = (rsxVertexProgram*)g_ps3_vpo;
    g_fp = (rsxFragmentProgram*)g_ps3_fpo;
    g_fp_pal = (rsxFragmentProgram*)g_ps3_fpo_pal;
    g_fp_fx = (rsxFragmentProgram*)g_ps3_fpo_fx;
    {
        void* pu;
        u32 ps;
        void* pm;
        rsxFragmentProgramGetUCode(g_fp_fx, &pu, &ps);
        pm = rsxMemalign(64, ps);
        if (!pm || rsxAddressToOffset(pm, &g_fp_fx_off) != 0) { pt_log("rsx: sem memória para o fragment program dos efeitos"); g_fp_fx = NULL; }
        else memcpy(pm, pu, ps);
    }
    rsxVertexProgramGetUCode(g_vp, &g_vp_ucode, &size);
    {
        void* pu;
        u32 ps;
        void* pm;
        rsxFragmentProgramGetUCode(g_fp_pal, &pu, &ps);
        pm = rsxMemalign(64, ps);
        if (!pm || rsxAddressToOffset(pm, &g_fp_pal_off) != 0) { pt_log("rsx: sem memória para o fragment program da paleta"); return 0; }
        memcpy(pm, pu, ps);
    }
    rsxFragmentProgramGetUCode(g_fp, &ucode, &size);
    {
        void* fpmem = rsxMemalign(64, size);
        if (!fpmem || rsxAddressToOffset(fpmem, &g_fp_off) != 0) { pt_log("rsx: sem memória para o fragment program"); return 0; }
        memcpy(fpmem, ucode, size);
    }
    /* textura branca (desenho sem textura) */
    g_white.w = 4; g_white.h = 4; g_white.pitch = 64;
    g_white.mem = rsxMemalign(128, 64 * 4);
    rsxAddressToOffset(g_white.mem, &g_white.offset);
    memset(g_white.mem, 0xFF, 64 * 4);
    /* tela do jogo */
    if (!alloc_target(&g_screen, game_w, game_h)) { pt_log("rsx: sem memória para a tela do jogo"); return 0; }
    g_vbo = (RVert*)((u8*)g_host + VBO_OFFSET);
    apply_static();
    g_target = &g_screen;
    apply_target(g_target);
    pt_log("rsx: saída %ux%u, tela do jogo %dx%d (modo safe, sem shaders)", (unsigned)g_dw, (unsigned)g_dh, game_w, game_h);
    return 1;
}

void gfx_shutdown(void) { if (g_ctx) sync_rsx(); }

/* ------------------------------------------------------------- texturas */
GfxTex* gfx_tex_create(int w, int h, const uint8_t* rgba) {
    GfxTex* t = (GfxTex*)pt_calloc(1, sizeof(GfxTex));
    t->w = w; t->h = h; t->pitch = w * 4;
    t->pitch = (t->pitch + 63) & ~63;
    t->mem = rsxMemalign(128, (u32)(t->pitch * h));
    if (!t->mem || rsxAddressToOffset(t->mem, &t->offset) != 0) {
        pt_log_once("rsxtex", "rsx: sem memória de vídeo para textura %dx%d", w, h);
        free(t);
        return NULL;
    }
    if (rgba) {   /* RGBA -> A,R,G,B */
        int x, y;
        for (y = 0; y < h; y++) {
            const uint8_t* s = rgba + (size_t)y * w * 4;
            u8* d = (u8*)t->mem + (size_t)y * t->pitch;
            for (x = 0; x < w; x++, s += 4, d += 4) { d[0] = s[3]; d[1] = s[0]; d[2] = s[1]; d[3] = s[2]; }
        }
    } else memset(t->mem, 0, (size_t)(t->pitch * h));
    g_tex_dirty = 1;
    return t;
}
GfxTex* gfx_tex_create_mapped(int w, int h, uint8_t** pixels, int* pitch, int* argb) {
    GfxTex* t = (GfxTex*)pt_calloc(1, sizeof(GfxTex));
    t->w = w; t->h = h; t->pitch = (w * 4 + 63) & ~63;
    t->mem = rsxMemalign(128, (u32)(t->pitch * h));
    if (!t->mem || rsxAddressToOffset(t->mem, &t->offset) != 0) {
        pt_log_once("rsxmap", "rsx: sem memória de vídeo para textura %dx%d", w, h);
        free(t);
        return NULL;
    }
    *pixels = (uint8_t*)t->mem; *pitch = t->pitch; *argb = 1;
    return t;
}
void gfx_tex_mapped_done(GfxTex* t) { (void)t; g_tex_dirty = 1; }

int gfx_palswap_supported(void) { return 0; }   /* desligada: as páginas RGBA exatas (16 MB cada) estouravam a VRAM */
void gfx_palswap(GfxTex* pal, const float* p, float nrows) {
    if (pal != g_pal_tex) { flush(); g_pal_tex = pal; g_applied = 0; }
    if (pal) { memcpy(g_pal_p, p, sizeof g_pal_p); g_pal_n = nrows; }
    else { memset(g_pal_p, 0, sizeof g_pal_p); g_pal_n = 0; }
}

/* Efeitos dos shaders do jogo (bi_draw.c): k = (K.rgb, f), a = (soma.rgb, amplitude); NULL desliga */
int gfx_fx_supported(void) { return g_fp_fx != NULL; }
void gfx_fx(const float* k, const float* a, float phase) {
    int on = k != NULL && g_fp_fx != NULL;
    if (on != g_fx_on) { flush(); g_fx_on = on; g_applied = 0; }
    if (on) { memcpy(g_fx_k, k, sizeof g_fx_k); memcpy(g_fx_a, a, sizeof g_fx_a); g_fx_ph = phase; }
}

/* DXT5: blocos copiados como estão (a RSX lê o layout padrão do PC) */
GfxTex* gfx_tex_create_dxt5(int w, int h, const uint8_t* blocks) {
    GfxTex* t = (GfxTex*)pt_calloc(1, sizeof(GfxTex));
    u32 size = (u32)((w / 4) * (h / 4) * 16);
    t->w = w; t->h = h; t->pitch = (w / 4) * 16; t->dxt = 1;
    t->mem = rsxMemalign(128, size);
    if (!t->mem || rsxAddressToOffset(t->mem, &t->offset) != 0) {
        pt_log_once("rsxdxt", "rsx: sem memória de vídeo para textura DXT %dx%d", w, h);
        free(t);
        return NULL;
    }
    memcpy(t->mem, blocks, size);
    g_tex_dirty = 1;
    return t;
}
GfxTex* gfx_target_create(int w, int h) {
    GfxTex* t = (GfxTex*)pt_calloc(1, sizeof(GfxTex));
    if (!alloc_target(t, w, h)) { pt_log_once("rsxtgt", "rsx: sem memória para surface %dx%d", w, h); free(t); return NULL; }
    return t;
}
void gfx_tex_destroy(GfxTex* t) {
    if (!t) return;
    flush();
    if (g_btex == t) g_btex = NULL;
    if (g_target == t) gfx_set_target(NULL);
    if (g_npending < MAX_PENDING) g_pending[g_npending++] = t->mem;
    else { sync_rsx(); rsxFree(t->mem); }
    free(t);
}
void gfx_reclaim(void) {
    int i;
    flush();
    sync_rsx();
    for (i = 0; i < g_npending_prev; i++) rsxFree(g_pending_prev[i]);
    for (i = 0; i < g_npending; i++) rsxFree(g_pending[i]);
    g_npending_prev = g_npending = 0;
}
void gfx_tex_size(GfxTex* t, int* w, int* h) { *w = t ? t->w : 0; *h = t ? t->h : 0; }

void gfx_set_target(GfxTex* t) {
    GfxTex* n = t ? t : &g_screen;
    flush();
    g_target = n;
    apply_target(n);
    g_tex_dirty = 1;   /* o alvo anterior pode ser lido como textura agora */
}
void gfx_clear(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    flush();
    rsxSetScissor(g_ctx, 0, 0, 4095, 4095);
    rsxSetColorMask(g_ctx, GCM_COLOR_MASK_R | GCM_COLOR_MASK_G | GCM_COLOR_MASK_B | GCM_COLOR_MASK_A);
    rsxSetClearColor(g_ctx, ((u32)a << 24) | ((u32)r << 16) | ((u32)g << 8) | b);
    rsxClearSurface(g_ctx, GCM_CLEAR_R | GCM_CLEAR_G | GCM_CLEAR_B | GCM_CLEAR_A);
    g_applied = 0;
}

/* ---------------------------------------------------------------- estado */
void gfx_set_transform(const float m[6]) { memcpy(g_m, m, sizeof g_m); }
void gfx_set_blend(int mode) {
    u16 s = GCM_SRC_ALPHA, d = GCM_ONE_MINUS_SRC_ALPHA;
    if (mode == GFX_BLEND_ADD) d = GCM_ONE;
    else if (mode == GFX_BLEND_MAX) d = GCM_ONE_MINUS_SRC_COLOR;
    else if (mode == GFX_BLEND_SUBTRACT) { s = GCM_ZERO; d = GCM_ONE_MINUS_SRC_COLOR; }
    if (s != g_bsrc || d != g_bdst) { state_changed(); g_bsrc = s; g_bdst = d; }
}
static u16 gcm_factor(int f) {
    switch (f) {
    case 1: return GCM_ZERO; case 2: return GCM_ONE;
    case 3: return GCM_SRC_COLOR; case 4: return GCM_ONE_MINUS_SRC_COLOR;
    case 5: return GCM_SRC_ALPHA; case 6: return GCM_ONE_MINUS_SRC_ALPHA;
    case 7: return GCM_DST_ALPHA; case 8: return GCM_ONE_MINUS_DST_ALPHA;
    case 9: return GCM_DST_COLOR; case 10: return GCM_ONE_MINUS_DST_COLOR;
    case 11: return GCM_SRC_ALPHA_SATURATE;
    }
    return GCM_ONE;
}
void gfx_set_blend_ext(int src, int dst) {
    u16 s = gcm_factor(src), d = gcm_factor(dst);
    if (s != g_bsrc || d != g_bdst) { state_changed(); g_bsrc = s; g_bdst = d; }
}
void gfx_set_blend_enable(int on) { if (on != g_blend_on) { state_changed(); g_blend_on = on; } }
void gfx_set_colormask(int r, int g, int b, int a) {
    u32 m = (r ? GCM_COLOR_MASK_R : 0) | (g ? GCM_COLOR_MASK_G : 0) | (b ? GCM_COLOR_MASK_B : 0) | (a ? GCM_COLOR_MASK_A : 0);
    if (m != g_cmask) { state_changed(); g_cmask = m; }
}
void gfx_set_alphatest(int on, float ref) { if (on != g_atest || ref != g_aref) { state_changed(); g_atest = on; g_aref = ref; } }
void gfx_set_texfilter(int linear) { if (linear != g_filter) { flush(); g_filter = linear; } }
void gfx_set_clip(int on, int x, int y, int w, int h) {
    state_changed();
    g_clip_on = on;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    g_cx = x; g_cy = y; g_cw = w < 0 ? 0 : w; g_ch = h < 0 ? 0 : h;
}

/* shaders: modo safe */
GfxShader* gfx_shader_create(const char* vs, const char* fs, char* err, int errlen) {
    (void)vs; (void)fs;
    snprintf(err, (size_t)errlen, "PS3 em modo safe (sem shaders)");
    return NULL;
}
void gfx_shader_use(GfxShader* s) { (void)s; }
int gfx_shader_uniform(GfxShader* s, const char* name) { (void)s; (void)name; return -1; }
int gfx_shader_sampler(GfxShader* s, const char* name) { (void)s; (void)name; return -1; }
void gfx_shader_set_f(int loc, int ncomp, const float* v, int count) { (void)loc; (void)ncomp; (void)v; (void)count; }
void gfx_shader_set_i(int loc, int ncomp, const int* v, int count) { (void)loc; (void)ncomp; (void)v; (void)count; }
void gfx_texture_stage(int stage, GfxTex* t) { (void)stage; (void)t; }
int gfx_read_screen(uint8_t* bgra) { (void)bgra; return 0; }

/* -------------------------------------------------------------- desenho */
static void vbo_reserve(int n) {
    if (g_vbo_pos + (u32)n <= (u32)(g_half + 1) * VBO_HALF) return;
    /* metade do VBO cheia no meio do quadro: espera a RSX consumir e recomeça a metade */
    flush();
    sync_rsx();
    jump_to_start();
    g_vbo_pos = g_batch_start = (u32)g_half * VBO_HALF;
}

void gfx_triangles(GfxTex* tex, const GfxVert* v, int n) {
    int i;
    float sx = 2.0f / (float)g_target->w, sy = 2.0f / (float)g_target->h;
    if (tex != g_btex) { flush(); g_btex = tex; }
    vbo_reserve(n);
    for (i = 0; i < n; i++) {
        RVert* o = &g_vbo[g_vbo_pos++];
        float px = g_m[0] * v[i].x + g_m[1] * v[i].y + g_m[4];
        float py = g_m[2] * v[i].x + g_m[3] * v[i].y + g_m[5];
        o->x = px * sx - 1.0f; o->y = 1.0f - py * sy; o->z = 0; o->w = 1;
        o->r = v[i].r; o->g = v[i].g; o->b = v[i].b; o->a = v[i].a;
        o->u = v[i].u; o->v = v[i].v;
        if (g_fx_on) {
            o->n = g_fx_ph;
            o->pk = g_fx_k[0]; o->pt = g_fx_k[1]; o->pv = g_fx_k[2]; o->pdv = g_fx_k[3];
            o->ar = g_fx_a[0]; o->ag = g_fx_a[1]; o->ab = g_fx_a[2]; o->aa = g_fx_a[3];
        } else {
            o->n = g_pal_n;
            o->pk = g_pal_p[0]; o->pt = g_pal_p[1]; o->pv = g_pal_p[2]; o->pdv = g_pal_p[3];
            o->ar = o->ag = o->ab = o->aa = 0;
        }
    }
    g_batch_n += (u32)n;
}

static int g_skip_present;
void gfx_skip_next_present(void) { g_skip_present = 1; }

/* XMB do sistema aberto (botão PS): o jogo para de desenhar e só reapresenta o último quadro,
 * um flip por vsync pelo caminho padrão, para o sistema desenhar o menu por cima. */
/* XMB do sistema aberto (botão PS): o jogo para de desenhar e só reapresenta o último quadro.
 * (Trocar a RSX para o buffer de comandos padrão aqui travou o console ao sair com o menu aberto:
 * não fazer.) */
void gfx_ps3_xmb_frame(void) {
    s64 t0 = sysGetSystemTime();
    flush();
    while (gcmGetFlipStatus() != 0 && sysGetSystemTime() - t0 < 50000) rsx_sleep();
    gcmResetFlipStatus();
    gcmSetFlip(g_ctx, (u8)((g_cur_buf + NUM_BUFFERS - 1) % NUM_BUFFERS));
    gcmSetWaitFlip(g_ctx);
    kick();
}
static void gfx_present_inner(void);
void gfx_present(void) {
    if (g_pal_tex) gfx_palswap(NULL, NULL, 0);   /* a escala final não passa pela paleta */
    {   /* nem pelo efeito: guarda e religa depois */
        static float sk[4], sa[4], sp;
        int fx = g_fx_on;
        if (fx) { memcpy(sk, g_fx_k, sizeof sk); memcpy(sa, g_fx_a, sizeof sa); sp = g_fx_ph; gfx_fx(NULL, NULL, 0); }
        gfx_present_inner();
        if (fx) gfx_fx(sk, sa, sp);
        return;
    }
}
static void gfx_present_inner(void) {
    GfxVert q[6];
    float save_m[6], id[6] = { 1, 0, 0, 1, 0, 0 };
    int i, dw, dh, ox, oy, sf = g_filter, sb = g_blend_on;
    GfxTex* st = g_target;
    flush();
    g_skip_present = 0;   /* não usado mais (a recuperação pulando quadros saiu do main_ps3) */
    /* tela do jogo -> buffer de vídeo, mantendo 16:9 */
    g_disp_tgt.w = (int)g_dw; g_disp_tgt.h = (int)g_dh; g_disp_tgt.pitch = (int)g_dpitch;
    g_disp_tgt.offset = g_disp_off[g_cur_buf];
    g_target = &g_disp_tgt;
    apply_target(&g_disp_tgt);
    gfx_clear(0, 0, 0, 255);
    if ((int)g_dw * g_gh > (int)g_dh * g_gw) { dh = (int)g_dh; dw = (int)g_dh * g_gw / g_gh; }
    else { dw = (int)g_dw; dh = (int)g_dw * g_gh / g_gw; }
    ox = ((int)g_dw - dw) / 2; oy = ((int)g_dh - dh) / 2;
    memcpy(save_m, g_m, sizeof g_m);
    memcpy(g_m, id, sizeof id);
    g_filter = 1; g_blend_on = 0; g_applied = 0; g_tex_dirty = 1;
    for (i = 0; i < 6; i++) { q[i].r = q[i].g = q[i].b = q[i].a = 255; }
    q[0].x = (float)ox; q[0].y = (float)oy; q[0].u = 0; q[0].v = 0;
    q[1].x = (float)(ox + dw); q[1].y = (float)oy; q[1].u = 1; q[1].v = 0;
    q[2].x = (float)(ox + dw); q[2].y = (float)(oy + dh); q[2].u = 1; q[2].v = 1;
    q[3] = q[0]; q[4] = q[2];
    q[5].x = (float)ox; q[5].y = (float)(oy + dh); q[5].u = 0; q[5].v = 1;
    gfx_triangles(&g_screen, q, 6);
    flush();
    g_filter = sf; g_blend_on = sb; g_applied = 0;
    memcpy(g_m, save_m, sizeof g_m);

    /* fim do quadro: label com o número do quadro, flip e troca de metade. A RSX desenha este
     * quadro enquanto a CPU monta o próximo na outra metade. */
    rsxSetWriteBackendLabel(g_ctx, FRAME_LABEL, ++g_frame_id);
    if (!g_first_flip) { while (gcmGetFlipStatus() != 0) rsx_sleep(); gcmResetFlipStatus(); }
    gcmSetFlip(g_ctx, (u8)g_cur_buf);
    gcmSetWaitFlip(g_ctx);
    {
        gcmControlRegister* ctrl = gcmGetControlRegister();
        volatile u32* lab = (volatile u32*)gcmGetLabelAddress(FRAME_LABEL);
        int other = g_half ^ 1;
        s64 t0 = sysGetSystemTime();
        int reported = 0;
        *g_ctx->current = CMD_JUMP | half_offset(other);
        __sync_synchronize();
        ctrl->put = half_offset(other);   /* a RSX executa este quadro e para no começo da outra metade */
        /* a outra metade (e o VBO dela) é do quadro anterior: espera a RSX terminá-lo */
        while ((s32)(*lab - (g_frame_id - 1)) < 0) {
            if (!reported && sysGetSystemTime() - t0 > 3000000) { pt_log("rsx: TRAVOU esperando o quadro %u", (unsigned)(g_frame_id - 1)); reported = 1; }
            rsx_sleep();
        }
        /* o que foi liberado durante o quadro anterior já não está em uso */
        for (i = 0; i < g_npending_prev; i++) rsxFree(g_pending_prev[i]);
        memcpy(g_pending_prev, g_pending, sizeof(void*) * (size_t)g_npending);
        g_npending_prev = g_npending;
        g_npending = 0;
        use_half(other);
    }
    /* XMB do sistema por cima (botão PS): ele desenha com a RSX entre os flips, e a tela ficava
     * preta. Hipótese: com CPU e RSX em paralelo a GPU nunca fica livre. Enquanto o XMB estiver
     * aberto, cada quadro espera a RSX terminar (o jogo fica mais lento só nesse tempo). */
    if (g_ps3_xmb) {
        volatile u32* lab = (volatile u32*)gcmGetLabelAddress(FRAME_LABEL);
        s64 t0 = sysGetSystemTime();
        while ((s32)(*lab - g_frame_id) < 0 && sysGetSystemTime() - t0 < 100000) rsx_sleep();
        while (gcmGetFlipStatus() != 0 && sysGetSystemTime() - t0 < 100000) rsx_sleep();
    }
    g_first_flip = 0;
    g_cur_buf = (g_cur_buf + 1) % NUM_BUFFERS;
    g_vbo_pos = g_batch_start = (u32)g_half * VBO_HALF;
    g_btex = NULL;
    g_target = (st == &g_disp_tgt) ? &g_screen : st;
    /* O menu do sistema (botão PS) usa a mesma RSX e não devolve o estado dela: ao voltar, o jogo
     * seguia rodando com a tela preta (o OoT, que reenvia tudo por quadro, volta normal). O estado
     * fixo e os programas vão de novo a cada quadro (poucos comandos). */
    apply_static();
    g_applied = 0;
    g_tex_dirty = 1;
    apply_target(g_target);
}
