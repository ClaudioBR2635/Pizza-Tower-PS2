/* SPDX-License-Identifier: GPL-3.0-or-later
 * Backend gráfico do PC: OpenGL 2.1 (janela pelo SDL2).
 *
 * - Todo desenho vai para FBOs (a "tela do jogo" de 960x540 também é um), com a linha 0
 *   da textura sendo o topo da imagem; só o gfx_present inverte para a janela.
 * - Os vértices chegam em coordenadas de mundo; a view vira gm_Matrices como no GM,
 *   então os shaders do jogo (GLSL 1.20 extraído do data.win do usuário) rodam sem mudança.
 * - Blend igual ao GM: os mesmos fatores para cor e alpha (sem blend separado).
 */
#include <SDL.h>
#include <SDL_opengl.h>
#include "../platform.h"
#include "../../core/common.h"
#include "gfx_sdl.h"

/* ---- funções GL 1.2+ carregadas em runtime ---- */
#define GLFUNCS(X) \
    X(PFNGLCREATESHADERPROC, glCreateShader) X(PFNGLSHADERSOURCEPROC, glShaderSource) \
    X(PFNGLCOMPILESHADERPROC, glCompileShader) X(PFNGLGETSHADERIVPROC, glGetShaderiv) \
    X(PFNGLGETSHADERINFOLOGPROC, glGetShaderInfoLog) X(PFNGLDELETESHADERPROC, glDeleteShader) \
    X(PFNGLCREATEPROGRAMPROC, glCreateProgram) X(PFNGLATTACHSHADERPROC, glAttachShader) \
    X(PFNGLBINDATTRIBLOCATIONPROC, glBindAttribLocation) X(PFNGLLINKPROGRAMPROC, glLinkProgram) \
    X(PFNGLGETPROGRAMIVPROC, glGetProgramiv) X(PFNGLGETPROGRAMINFOLOGPROC, glGetProgramInfoLog) \
    X(PFNGLUSEPROGRAMPROC, glUseProgram) X(PFNGLGETUNIFORMLOCATIONPROC, glGetUniformLocation) \
    X(PFNGLGETACTIVEUNIFORMPROC, glGetActiveUniform) \
    X(PFNGLUNIFORM1FVPROC, glUniform1fv) X(PFNGLUNIFORM2FVPROC, glUniform2fv) \
    X(PFNGLUNIFORM3FVPROC, glUniform3fv) X(PFNGLUNIFORM4FVPROC, glUniform4fv) \
    X(PFNGLUNIFORM1IVPROC, glUniform1iv) X(PFNGLUNIFORM2IVPROC, glUniform2iv) \
    X(PFNGLUNIFORM3IVPROC, glUniform3iv) X(PFNGLUNIFORM4IVPROC, glUniform4iv) \
    X(PFNGLUNIFORM1IPROC, glUniform1i) X(PFNGLUNIFORM1FPROC, glUniform1f) \
    X(PFNGLUNIFORMMATRIX4FVPROC, glUniformMatrix4fv) \
    X(PFNGLVERTEXATTRIBPOINTERPROC, glVertexAttribPointer) \
    X(PFNGLENABLEVERTEXATTRIBARRAYPROC, glEnableVertexAttribArray) \
    X(PFNGLACTIVETEXTUREPROC, p_glActiveTexture) \
    X(PFNGLGENFRAMEBUFFERSPROC, glGenFramebuffers) X(PFNGLBINDFRAMEBUFFERPROC, glBindFramebuffer) \
    X(PFNGLFRAMEBUFFERTEXTURE2DPROC, glFramebufferTexture2D) \
    X(PFNGLCHECKFRAMEBUFFERSTATUSPROC, glCheckFramebufferStatus) \
    X(PFNGLDELETEFRAMEBUFFERSPROC, glDeleteFramebuffers) \
    X(PFNGLCOMPRESSEDTEXIMAGE2DPROC, p_glCompressedTexImage2D)
#define DECL(t, n) static t n;
GLFUNCS(DECL)
#define glActiveTexture p_glActiveTexture   /* o SDL_opengl.h já declara esses nomes */
#define glCompressedTexImage2D p_glCompressedTexImage2D

struct GfxTex { GLuint id, fbo; int w, h, filter; };

#define MAX_UNI 64
#define MAX_SAMP 8
struct GfxShader {
    GLuint prog;
    int nuni;
    struct { GLint loc; GLenum type; GLint size; } uni[MAX_UNI];
    int nsamp;
    struct { char name[48]; int unit; } samp[MAX_SAMP];
    GLint l_mat, l_atest, l_aref;
    unsigned mat_ver;         /* versão das matrizes já enviada */
};

static SDL_Window* g_win;
static SDL_GLContext g_ctx;
static int g_gw, g_gh;
static GfxTex g_screen;
static GfxTex* g_target;
static GfxTex g_white;
static GfxShader* g_default;
static GfxShader* g_shader;     /* programa em uso */
static float g_m[6] = { 1, 0, 0, 1, 0, 0 };
static unsigned g_mat_ver = 1;
static int g_filter;
static int g_atest; static float g_aref;
static int g_blend_on = 1, g_bsrc = GL_SRC_ALPHA, g_bdst = GL_ONE_MINUS_SRC_ALPHA;
static GfxTex* g_stage[MAX_SAMP];
static int g_has_s3tc;

#define BATCH_MAX (6 * 4096)
static GfxVert g_bv[BATCH_MAX];
static int g_bn;
static GfxTex* g_btex;

SDL_Window* gfx_sdl_window(void) { return g_win; }

/* ---------------------------------------------------------------- matrizes */
static void ortho(float* P, int w, int h) {
    memset(P, 0, 16 * sizeof(float));
    P[0] = 2.0f / (float)w; P[5] = 2.0f / (float)h; P[10] = -1; P[15] = 1;
    P[12] = -1; P[13] = -1;
}
static void mul(float* R, const float* A, const float* B) {   /* R = A * B, coluna-maior */
    int i, j, k;
    float t[16];
    for (i = 0; i < 4; i++)
        for (j = 0; j < 4; j++) {
            float s = 0;
            for (k = 0; k < 4; k++) s += A[k * 4 + i] * B[j * 4 + k];
            t[j * 4 + i] = s;
        }
    memcpy(R, t, sizeof t);
}
static void upload_matrices(GfxShader* s) {
    float M[5][16], I[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    if (s->l_mat < 0 || s->mat_ver == g_mat_ver) return;
    memset(M[0], 0, sizeof M[0]);
    M[0][0] = g_m[0]; M[0][4] = g_m[1]; M[0][12] = g_m[4];
    M[0][1] = g_m[2]; M[0][5] = g_m[3]; M[0][13] = g_m[5];
    M[0][10] = 1; M[0][15] = 1;
    ortho(M[1], g_target->w, g_target->h);
    memcpy(M[2], I, sizeof I);
    memcpy(M[3], M[0], sizeof I);
    mul(M[4], M[1], M[0]);
    glUniformMatrix4fv(s->l_mat, 5, GL_FALSE, &M[0][0]);
    s->mat_ver = g_mat_ver;
}

/* ------------------------------------------------------------------ lote */
static void bind_tex_filter(GfxTex* t) {
    glBindTexture(GL_TEXTURE_2D, t->id);
    if (t->filter != g_filter) {
        GLint f = g_filter ? GL_LINEAR : GL_NEAREST;
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, f);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, f);
        t->filter = g_filter;
    }
}
static void flush(void) {
    GfxShader* s = g_shader ? g_shader : g_default;
    if (!g_bn) return;
    upload_matrices(s);
    if (s->l_atest >= 0) glUniform1i(s->l_atest, g_atest);
    if (s->l_aref >= 0) glUniform1f(s->l_aref, g_aref);
    bind_tex_filter(g_btex ? g_btex : &g_white);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(GfxVert), &g_bv[0].x);
    glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(GfxVert), &g_bv[0].r);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(GfxVert), &g_bv[0].u);
    glDrawArrays(GL_TRIANGLES, 0, g_bn);
    g_bn = 0;
}

/* --------------------------------------------------------------- shaders */
static GLuint compile(GLenum type, const char* src, char* err, int errlen) {
    GLuint sh = glCreateShader(type);
    GLint ok = 0;
    glShaderSource(sh, 1, &src, NULL);
    glCompileShader(sh);
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        glGetShaderInfoLog(sh, errlen, NULL, err);
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

GfxShader* gfx_shader_create(const char* vs, const char* fs, char* err, int errlen) {
    GLuint v, f, p;
    GLint ok = 0, n = 0, i;
    GfxShader* s;
    int unit = 1;
    v = compile(GL_VERTEX_SHADER, vs, err, errlen);
    if (!v) return NULL;
    f = compile(GL_FRAGMENT_SHADER, fs, err, errlen);
    if (!f) { glDeleteShader(v); return NULL; }
    flush();
    p = glCreateProgram();
    glAttachShader(p, v); glAttachShader(p, f);
    glBindAttribLocation(p, 0, "in_Position");
    glBindAttribLocation(p, 1, "in_Colour");
    glBindAttribLocation(p, 2, "in_TextureCoord");
    glLinkProgram(p);
    glDeleteShader(v); glDeleteShader(f);
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) { glGetProgramInfoLog(p, errlen, NULL, err); return NULL; }
    s = (GfxShader*)pt_calloc(1, sizeof(GfxShader));
    s->prog = p;
    s->l_mat = glGetUniformLocation(p, "gm_Matrices");
    if (s->l_mat < 0) s->l_mat = glGetUniformLocation(p, "gm_Matrices[0]");
    s->l_atest = glGetUniformLocation(p, "gm_AlphaTestEnabled");
    s->l_aref = glGetUniformLocation(p, "gm_AlphaRefValue");
    glUseProgram(p);
    glGetProgramiv(p, GL_ACTIVE_UNIFORMS, &n);
    for (i = 0; i < n; i++) {
        char name[64];
        GLint size = 0;
        GLenum type = 0;
        GLint loc;
        glGetActiveUniform(p, (GLuint)i, sizeof name, NULL, &size, &type, name);
        loc = glGetUniformLocation(p, name);
        if (type == GL_SAMPLER_2D) {
            int u = strcmp(name, "gm_BaseTexture") == 0 ? 0 : unit++;
            glUniform1i(loc, u);
            if (s->nsamp < MAX_SAMP) { strncpy(s->samp[s->nsamp].name, name, 47); s->samp[s->nsamp].unit = u; s->nsamp++; }
        } else if (s->nuni < MAX_UNI && loc >= 0) {
            s->uni[s->nuni].loc = loc; s->uni[s->nuni].type = type; s->uni[s->nuni].size = size; s->nuni++;
        }
    }
    glUseProgram((g_shader ? g_shader : g_default) ? (g_shader ? g_shader : g_default)->prog : p);
    return s;
}

void gfx_shader_use(GfxShader* s) {
    GfxShader* cur = g_shader ? g_shader : g_default;
    GfxShader* nxt = s ? s : g_default;
    if (cur == nxt) { g_shader = s; return; }
    flush();
    g_shader = s;
    glUseProgram(nxt->prog);
}
int gfx_shader_uniform(GfxShader* s, const char* name) { return s ? glGetUniformLocation(s->prog, name) : -1; }
int gfx_shader_sampler(GfxShader* s, const char* name) {
    int i;
    if (!s) return -1;
    for (i = 0; i < s->nsamp; i++) if (!strcmp(s->samp[i].name, name)) return s->samp[i].unit;
    return -1;
}
/* tipo da uniform no programa em uso (pelo início do array) */
static GLenum uni_type(GLint loc) {
    GfxShader* s = g_shader ? g_shader : g_default;
    int i;
    for (i = 0; i < s->nuni; i++)
        if (loc >= s->uni[i].loc && loc < s->uni[i].loc + s->uni[i].size) return s->uni[i].type;
    return 0;
}
static int type_comps(GLenum t, int* is_int) {
    *is_int = 0;
    switch (t) {
    case GL_FLOAT: return 1; case GL_FLOAT_VEC2: return 2; case GL_FLOAT_VEC3: return 3; case GL_FLOAT_VEC4: return 4;
    case GL_INT: case GL_BOOL: *is_int = 1; return 1;
    case GL_INT_VEC2: case GL_BOOL_VEC2: *is_int = 1; return 2;
    case GL_INT_VEC3: case GL_BOOL_VEC3: *is_int = 1; return 3;
    case GL_INT_VEC4: case GL_BOOL_VEC4: *is_int = 1; return 4;
    }
    return 0;
}
/* Envia valores convertendo para o tipo declarado (o GM aceita misturar f/i). */
static void set_any(int loc, int ncomp, const float* fv, const int* iv, int count) {
    int is_int, nc, i, k;
    GLenum t;
    float f[64 * 4];
    GLint n[64 * 4];
    if (loc < 0 || count <= 0) return;
    t = uni_type(loc);
    nc = type_comps(t, &is_int);
    if (!nc) return;
    if (count > 64) count = 64;
    flush();
    for (i = 0; i < count; i++)
        for (k = 0; k < nc; k++) {
            double x = k < ncomp ? (fv ? fv[i * ncomp + k] : iv[i * ncomp + k]) : 0;
            f[i * nc + k] = (float)x; n[i * nc + k] = (GLint)x;
        }
    if (is_int) {
        if (nc == 1) glUniform1iv(loc, count, n); else if (nc == 2) glUniform2iv(loc, count, n);
        else if (nc == 3) glUniform3iv(loc, count, n); else glUniform4iv(loc, count, n);
    } else {
        if (nc == 1) glUniform1fv(loc, count, f); else if (nc == 2) glUniform2fv(loc, count, f);
        else if (nc == 3) glUniform3fv(loc, count, f); else glUniform4fv(loc, count, f);
    }
}
void gfx_shader_set_f(int loc, int ncomp, const float* v, int count) { set_any(loc, ncomp, v, NULL, count); }
void gfx_shader_set_i(int loc, int ncomp, const int* v, int count) { set_any(loc, ncomp, NULL, v, count); }
void gfx_texture_stage(int stage, GfxTex* t) {
    if (stage < 1 || stage >= MAX_SAMP) return;
    if (g_stage[stage] == t) return;
    flush();
    g_stage[stage] = t;
    glActiveTexture(GL_TEXTURE0 + stage);
    glBindTexture(GL_TEXTURE_2D, t ? t->id : g_white.id);
    glActiveTexture(GL_TEXTURE0);
}

/* ------------------------------------------------------------- estado */
void gfx_set_transform(const float m[6]) {
    if (!memcmp(m, g_m, sizeof g_m)) return;
    flush();
    memcpy(g_m, m, sizeof g_m);
    g_mat_ver++;
}
static GLenum gl_factor(int f) {
    switch (f) {
    case 1: return GL_ZERO; case 2: return GL_ONE;
    case 3: return GL_SRC_COLOR; case 4: return GL_ONE_MINUS_SRC_COLOR;
    case 5: return GL_SRC_ALPHA; case 6: return GL_ONE_MINUS_SRC_ALPHA;
    case 7: return GL_DST_ALPHA; case 8: return GL_ONE_MINUS_DST_ALPHA;
    case 9: return GL_DST_COLOR; case 10: return GL_ONE_MINUS_DST_COLOR;
    case 11: return GL_SRC_ALPHA_SATURATE;
    }
    return GL_ONE;
}
static void apply_blend(int src, int dst) {
    if ((int)src == g_bsrc && (int)dst == g_bdst) return;
    flush();
    g_bsrc = src; g_bdst = dst;
    glBlendFunc((GLenum)src, (GLenum)dst);
}
void gfx_set_blend(int mode) {
    switch (mode) {
    case GFX_BLEND_ADD: apply_blend(GL_SRC_ALPHA, GL_ONE); break;
    case GFX_BLEND_MAX: apply_blend(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_COLOR); break;
    case GFX_BLEND_SUBTRACT: apply_blend(GL_ZERO, GL_ONE_MINUS_SRC_COLOR); break;
    default: apply_blend(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    }
}
void gfx_set_blend_ext(int src, int dst) { apply_blend((int)gl_factor(src), (int)gl_factor(dst)); }
void gfx_set_blend_enable(int on) {
    if (on == g_blend_on) return;
    flush();
    g_blend_on = on;
    if (on) glEnable(GL_BLEND); else glDisable(GL_BLEND);
}
void gfx_set_colormask(int r, int g, int b, int a) { flush(); glColorMask((GLboolean)!!r, (GLboolean)!!g, (GLboolean)!!b, (GLboolean)!!a); }
void gfx_set_alphatest(int on, float ref) { if (on != g_atest || ref != g_aref) { flush(); g_atest = on; g_aref = ref; } }
void gfx_set_texfilter(int linear) { if (linear != g_filter) { flush(); g_filter = linear; } }

void gfx_set_clip(int on, int x, int y, int w, int h) {
    flush();
    if (on) { glEnable(GL_SCISSOR_TEST); glScissor(x, y, w < 0 ? 0 : w, h < 0 ? 0 : h); }
    else glDisable(GL_SCISSOR_TEST);
}

/* -------------------------------------------------------------- texturas */
static void tex_init_obj(GfxTex* t, int w, int h, const void* rgba) {
    glGenTextures(1, &t->id);
    glBindTexture(GL_TEXTURE_2D, t->id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    t->w = w; t->h = h; t->filter = 0;
}
GfxTex* gfx_tex_create(int w, int h, const uint8_t* rgba) {
    GfxTex* t = (GfxTex*)pt_calloc(1, sizeof(GfxTex));
    flush();
    tex_init_obj(t, w, h, rgba);
    if (glGetError() != GL_NO_ERROR) { pt_log_once("gltex", "glTexImage2D falhou (%dx%d)", w, h); }
    return t;
}
static int make_fbo(GfxTex* t) {
    GLint prev = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prev);
    glGenFramebuffers(1, &t->fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, t->fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t->id, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        pt_log_once("glfbo", "FBO incompleto (%dx%d)", t->w, t->h);
        glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prev);
        return 0;
    }
    glClearColor(0, 0, 0, 0);
    glDisable(GL_SCISSOR_TEST);
    glClear(GL_COLOR_BUFFER_BIT);
    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prev);
    return 1;
}
GfxTex* gfx_tex_create_mapped(int w, int h, uint8_t** pixels, int* pitch, int* argb) {
    (void)w; (void)h; (void)pixels; (void)pitch; (void)argb; return NULL;
}
void gfx_tex_mapped_done(GfxTex* t) { (void)t; }
void gfx_reclaim(void) {}
int gfx_fx_supported(void) { return 0; }
void gfx_fx(const float* k, const float* a, float phase) { (void)k; (void)a; (void)phase; }
int gfx_palswap_supported(void) { return 0; }
void gfx_palswap(GfxTex* pal, const float* p, float nrows) { (void)pal; (void)p; (void)nrows; }
GfxTex* gfx_tex_create_dxt5(int w, int h, const uint8_t* blocks) {
    GfxTex* t;
    if (!g_has_s3tc) return NULL;
    t = (GfxTex*)pt_calloc(1, sizeof(GfxTex));
    flush();
    tex_init_obj(t, 1, 1, NULL);
    glCompressedTexImage2D(GL_TEXTURE_2D, 0, 0x83F3 /* GL_COMPRESSED_RGBA_S3TC_DXT5_EXT */, w, h, 0,
                           (w / 4) * (h / 4) * 16, blocks);
    if (glGetError() != GL_NO_ERROR) { glDeleteTextures(1, &t->id); free(t); return NULL; }
    t->w = w; t->h = h;
    return t;
}
GfxTex* gfx_target_create(int w, int h) {
    GfxTex* t = (GfxTex*)pt_calloc(1, sizeof(GfxTex));
    flush();
    tex_init_obj(t, w, h, NULL);
    if (!make_fbo(t)) { glDeleteTextures(1, &t->id); free(t); return NULL; }
    glBindTexture(GL_TEXTURE_2D, 0);
    return t;
}
void gfx_tex_destroy(GfxTex* t) {
    int i;
    if (!t) return;
    flush();
    if (g_target == t) gfx_set_target(NULL);
    for (i = 0; i < MAX_SAMP; i++) if (g_stage[i] == t) gfx_texture_stage(i, NULL);
    if (t->fbo) glDeleteFramebuffers(1, &t->fbo);
    glDeleteTextures(1, &t->id);
    if (g_btex == t) g_btex = NULL;
    free(t);
}
void gfx_tex_size(GfxTex* t, int* w, int* h) { *w = t ? t->w : 0; *h = t ? t->h : 0; }

void gfx_set_target(GfxTex* t) {
    GfxTex* n = t ? t : &g_screen;
    flush();
    g_target = n;
    glBindFramebuffer(GL_FRAMEBUFFER, n->fbo);
    glViewport(0, 0, n->w, n->h);
    g_mat_ver++;
}
void gfx_clear(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    GLboolean sc = glIsEnabled(GL_SCISSOR_TEST);
    flush();
    glDisable(GL_SCISSOR_TEST);
    glClearColor(r / 255.0f, g / 255.0f, b / 255.0f, a / 255.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    if (sc) glEnable(GL_SCISSOR_TEST);
}

void gfx_triangles(GfxTex* tex, const GfxVert* v, int n) {
    if (tex != g_btex || g_bn + n > BATCH_MAX) { flush(); g_btex = tex; }
    memcpy(&g_bv[g_bn], v, sizeof(GfxVert) * (size_t)n);
    g_bn += n;
}

int gfx_read_screen(uint8_t* bgra) {
    flush();
    glBindFramebuffer(GL_FRAMEBUFFER, g_screen.fbo);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glReadPixels(0, 0, g_gw, g_gh, GL_BGRA, GL_UNSIGNED_BYTE, bgra);
    glBindFramebuffer(GL_FRAMEBUFFER, g_target->fbo);
    return glGetError() == GL_NO_ERROR;
}

/* ----------------------------------------------------------- init/present */
static const char* VS_DEFAULT =
    "#version 120\n"
    "attribute vec3 in_Position; attribute vec4 in_Colour; attribute vec2 in_TextureCoord;\n"
    "uniform mat4 gm_Matrices[5];\n"
    "varying vec2 v_vTexcoord; varying vec4 v_vColour;\n"
    "void main() { gl_Position = gm_Matrices[4] * vec4(in_Position, 1.0);\n"
    "  v_vColour = in_Colour; v_vTexcoord = in_TextureCoord; }\n";
static const char* FS_DEFAULT =
    "#version 120\n"
    "varying vec2 v_vTexcoord; varying vec4 v_vColour;\n"
    "uniform sampler2D gm_BaseTexture; uniform bool gm_AlphaTestEnabled; uniform float gm_AlphaRefValue;\n"
    "void main() { vec4 c = v_vColour * texture2D(gm_BaseTexture, v_vTexcoord);\n"
    "  if (gm_AlphaTestEnabled && c.a <= gm_AlphaRefValue) discard;\n"
    "  gl_FragColor = c; }\n";

int gfx_init(int game_w, int game_h, int win_w, int win_h, const char* title) {
    Uint32 flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_OPENGL;
    char err[1024];
    static const uint8_t white[4] = { 255, 255, 255, 255 };
    if (getenv("PT_HEADLESS")) flags |= SDL_WINDOW_HIDDEN;
    g_gw = game_w; g_gh = game_h;
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    g_win = SDL_CreateWindow(title, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, win_w, win_h, flags);
    if (!g_win) { pt_log("SDL_CreateWindow: %s", SDL_GetError()); return 0; }
    g_ctx = SDL_GL_CreateContext(g_win);
    if (!g_ctx) { pt_log("OpenGL 2.1 indisponível: %s (use o build sdlren)", SDL_GetError()); return 0; }
    SDL_GL_SetSwapInterval(0);
#define LOAD(t, n) n = (t)SDL_GL_GetProcAddress(strncmp(#n, "p_", 2) ? #n : #n + 2); if (!n) { pt_log("OpenGL: falta %s", #n); return 0; }
    GLFUNCS(LOAD)
    pt_log("OpenGL: %s / %s / GLSL %s", (const char*)glGetString(GL_RENDERER), (const char*)glGetString(GL_VERSION),
           (const char*)glGetString(GL_SHADING_LANGUAGE_VERSION));
    {
        const char* ext = (const char*)glGetString(GL_EXTENSIONS);
        g_has_s3tc = ext && strstr(ext, "GL_EXT_texture_compression_s3tc") != NULL;
    }
    glEnableVertexAttribArray(0); glEnableVertexAttribArray(1); glEnableVertexAttribArray(2);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE);
    tex_init_obj(&g_white, 1, 1, white);
    tex_init_obj(&g_screen, game_w, game_h, NULL);
    if (!make_fbo(&g_screen)) return 0;
    g_target = &g_screen;
    g_default = gfx_shader_create(VS_DEFAULT, FS_DEFAULT, err, sizeof err);
    if (!g_default) { pt_log("shader padrão: %s", err); return 0; }
    glUseProgram(g_default->prog);
    gfx_set_target(NULL);
    return 1;
}

void gfx_shutdown(void) {
    if (g_ctx) SDL_GL_DeleteContext(g_ctx);
    if (g_win) SDL_DestroyWindow(g_win);
}

void gfx_skip_next_present(void) {}   /* sem vsync no PC: nada a pular */
void gfx_present(void) {
    int ww, wh, dw, dh;
    GfxVert q[6];
    float save_m[6];
    GfxShader* save_sh = g_shader;
    int i;
    flush();
    sdl_before_present();
    SDL_GL_GetDrawableSize(g_win, &ww, &wh);
    if (ww * g_gh > wh * g_gw) { dh = wh; dw = wh * g_gw / g_gh; }
    else { dw = ww; dh = ww * g_gh / g_gw; }
    /* janela: framebuffer 0, letterbox, filtro linear, sem blend, imagem invertida em y */
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDisable(GL_SCISSOR_TEST);
    glViewport(0, 0, ww, wh);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glViewport((ww - dw) / 2, (wh - dh) / 2, dw, dh);
    glDisable(GL_BLEND);
    if (g_shader) glUseProgram(g_default->prog);
    g_shader = NULL;
    memcpy(save_m, g_m, sizeof g_m);
    {   /* pixels (0..gw, 0..gh) -> NDC com y para cima: usa o alvo "tela" com y espelhado */
        static GfxTex fake;
        GfxTex* st = g_target;
        float m[6];
        fake.w = g_gw; fake.h = g_gh;
        g_target = &fake;
        m[0] = 1; m[1] = 0; m[2] = 0; m[3] = -1; m[4] = 0; m[5] = (float)g_gh;
        memcpy(g_m, m, sizeof g_m); g_mat_ver++;
        for (i = 0; i < 6; i++) { q[i].r = q[i].g = q[i].b = q[i].a = 255; }
        q[0].x = 0; q[0].y = 0; q[0].u = 0; q[0].v = 0;
        q[1].x = (float)g_gw; q[1].y = 0; q[1].u = 1; q[1].v = 0;
        q[2].x = (float)g_gw; q[2].y = (float)g_gh; q[2].u = 1; q[2].v = 1;
        q[3] = q[0]; q[4] = q[2];
        q[5].x = 0; q[5].y = (float)g_gh; q[5].u = 0; q[5].v = 1;
        {
            int sf = g_filter;
            g_filter = 1;
            g_btex = &g_screen;
            memcpy(g_bv, q, sizeof q); g_bn = 6;
            flush();
            g_filter = sf;
        }
        g_target = st;
    }
    SDL_GL_SwapWindow(g_win);
    if (g_blend_on) glEnable(GL_BLEND);
    memcpy(g_m, save_m, sizeof g_m);
    g_shader = save_sh;
    if (g_shader) glUseProgram(g_shader->prog);
    gfx_set_target(g_target == &g_screen ? NULL : g_target);
}
