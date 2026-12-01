/* SPDX-License-Identifier: GPL-3.0-or-later
 * audioconv (PC): ferramentas de áudio do conversor (ver docs/audio.md). Usa o FMOD Studio da
 * instalação do próprio usuário (fmod.dll/fmodstudio.dll), carregado em runtime; nada do FMOD
 * nem do áudio do jogo vai para o git.
 *
 *   audioconv list   <pasta do jogo> <saida.tsv>
 *       lista os eventos: caminho, timeline (ms), one-shot, 3D, distância mín/máx, parâmetros
 *   audioconv render <pasta do jogo> <saida.wav> <evento> <seg máx> [param=valor ...]
 *       renderiza offline (WAVWRITER_NRT, 32 kHz estéreo) um evento com os parâmetros dados,
 *       até ele parar ou até o limite de tempo
 *   audioconv encode <entrada.wav> <saida.pta> <inicio> <fim> <loop_ini> <loop_fim>
 *       recorta [inicio, fim) e grava IMA-ADPCM em blocos (formato PTA1, abaixo)
 *
 * PTA1 (big-endian, lido pelo runtime): "PTA1", u32 taxa, u16 canais, u16 quadros por bloco,
 * u32 quadros, u32 loop_ini, u32 loop_fim (0 = sem loop), u32 bytes por bloco; depois os blocos:
 * por canal i16 preditor + u8 índice + u8 0, e então as amostras (2 por byte, nibble baixo
 * primeiro), canais intercalados de 8 em 8 amostras (como no IMA ADPCM do WAV).
 *
 * PTV1: mesmo cabeçalho de 32 bytes (quadros por bloco e bytes por bloco = 0) seguido de um stream
 * Ogg Vorbis com os quadros recortados. Usado nos sons longos (música): ~3x menor que o ADPCM.
 * Codificado com libogg/libvorbis (BSD, em _deps/vorbis). */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vorbis/vorbisenc.h>

#define RATE 32000
#define BLOCK_FRAMES 1024
#define VORBIS_MIN_FRAMES (RATE * 6)   /* sons com 6 s ou mais viram Vorbis */
#define VORBIS_QUALITY 0.2f            /* VBR, ~80 kbps em 32 kHz estéreo */

typedef int FRes;
typedef void FSys; typedef void FCore; typedef void FBank; typedef void FDesc; typedef void FInst;
typedef struct {
    const char* name; unsigned id1, id2;
    float minimum, maximum, defaultvalue;
    int type, flags;
    unsigned char guid[16];
} FParamDesc;   /* FMOD_STUDIO_PARAMETER_DESCRIPTION (2.02) */

#define FN(ret, name, args) static ret (__stdcall* name) args;
FN(FRes, FMOD_Studio_System_Create, (FSys**, unsigned))
FN(FRes, FMOD_Studio_System_GetCoreSystem, (FSys*, FCore**))
FN(FRes, FMOD_Studio_System_Initialize, (FSys*, int, unsigned, unsigned, void*))
FN(FRes, FMOD_Studio_System_Update, (FSys*))
FN(FRes, FMOD_Studio_System_Release, (FSys*))
FN(FRes, FMOD_Studio_System_LoadBankFile, (FSys*, const char*, unsigned, FBank**))
FN(FRes, FMOD_Studio_System_GetEvent, (FSys*, const char*, FDesc**))
FN(FRes, FMOD_Studio_Bank_LoadSampleData, (FBank*))
FN(FRes, FMOD_Studio_System_FlushSampleLoading, (FSys*))
FN(FRes, FMOD_Studio_EventDescription_LoadSampleData, (FDesc*))
FN(FRes, FMOD_Studio_Bank_GetEventCount, (FBank*, int*))
FN(FRes, FMOD_Studio_Bank_GetEventList, (FBank*, FDesc**, int, int*))
FN(FRes, FMOD_Studio_EventDescription_GetPath, (FDesc*, char*, int, int*))
FN(FRes, FMOD_Studio_EventDescription_GetLength, (FDesc*, int*))
FN(FRes, FMOD_Studio_EventDescription_IsOneshot, (FDesc*, int*))
FN(FRes, FMOD_Studio_EventDescription_Is3D, (FDesc*, int*))
FN(FRes, FMOD_Studio_EventDescription_GetMinMaxDistance, (FDesc*, float*, float*))
FN(FRes, FMOD_Studio_EventDescription_GetParameterDescriptionCount, (FDesc*, int*))
FN(FRes, FMOD_Studio_EventDescription_GetParameterDescriptionByIndex, (FDesc*, int, FParamDesc*))
FN(FRes, FMOD_Studio_EventDescription_CreateInstance, (FDesc*, FInst**))
FN(FRes, FMOD_Studio_EventInstance_Start, (FInst*))
FN(FRes, FMOD_Studio_EventInstance_Stop, (FInst*, int))
FN(FRes, FMOD_Studio_EventInstance_Release, (FInst*))
FN(FRes, FMOD_Studio_EventInstance_GetPlaybackState, (FInst*, int*))
FN(FRes, FMOD_Studio_EventInstance_GetTimelinePosition, (FInst*, int*))
FN(FRes, FMOD_Studio_EventInstance_SetParameterByName, (FInst*, const char*, float, int))
FN(FRes, FMOD_Studio_EventInstance_Set3DAttributes, (FInst*, const float*))
static FRes (__stdcall* FMOD_System_SetOutput)(FCore*, int);
static FRes (__stdcall* FMOD_System_GetDSPBufferSize)(FCore*, unsigned*, int*);
static FRes (__stdcall* FMOD_System_SetSoftwareFormat)(FCore*, int, int, int);

#define LOAD(lib, name) *(void**)&name = (void*)GetProcAddress(lib, #name); if (!name) { fprintf(stderr, "falta %s\n", #name); return 0; }

static FSys* g_sys;
static FCore* g_core;
static unsigned g_block;
static FBank* g_banks[4];   /* Master, Master.strings, sfx, music */

static int fmod_open(const char* game, const char* wav_out) {
    char path[1024];
    HMODULE core, studio;
    const char* names[4] = { "Master.bank", "Master.strings.bank", "sfx.bank", "music.bank" };
    int b, nbuf;
    snprintf(path, sizeof path, "%s\\fmod.dll", game);
    core = LoadLibraryExA(path, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    snprintf(path, sizeof path, "%s\\fmodstudio.dll", game);
    studio = LoadLibraryExA(path, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!core || !studio) { fprintf(stderr, "FMOD não encontrado em %s\n", game); return 0; }
    LOAD(studio, FMOD_Studio_System_Create) LOAD(studio, FMOD_Studio_System_GetCoreSystem)
    LOAD(studio, FMOD_Studio_System_Initialize) LOAD(studio, FMOD_Studio_System_Update)
    LOAD(studio, FMOD_Studio_System_Release) LOAD(studio, FMOD_Studio_System_LoadBankFile)
    LOAD(studio, FMOD_Studio_System_GetEvent)
    LOAD(studio, FMOD_Studio_Bank_LoadSampleData) LOAD(studio, FMOD_Studio_Bank_GetEventCount)
    LOAD(studio, FMOD_Studio_System_FlushSampleLoading) LOAD(studio, FMOD_Studio_EventDescription_LoadSampleData)
    LOAD(studio, FMOD_Studio_Bank_GetEventList) LOAD(studio, FMOD_Studio_EventDescription_GetPath)
    LOAD(studio, FMOD_Studio_EventDescription_GetLength) LOAD(studio, FMOD_Studio_EventDescription_IsOneshot)
    LOAD(studio, FMOD_Studio_EventDescription_Is3D) LOAD(studio, FMOD_Studio_EventDescription_GetMinMaxDistance)
    LOAD(studio, FMOD_Studio_EventDescription_GetParameterDescriptionCount)
    LOAD(studio, FMOD_Studio_EventDescription_GetParameterDescriptionByIndex)
    LOAD(studio, FMOD_Studio_EventDescription_CreateInstance) LOAD(studio, FMOD_Studio_EventInstance_Start)
    LOAD(studio, FMOD_Studio_EventInstance_Stop) LOAD(studio, FMOD_Studio_EventInstance_Release)
    LOAD(studio, FMOD_Studio_EventInstance_GetPlaybackState) LOAD(studio, FMOD_Studio_EventInstance_SetParameterByName)
    LOAD(studio, FMOD_Studio_EventInstance_Set3DAttributes) LOAD(studio, FMOD_Studio_EventInstance_GetTimelinePosition)
    LOAD(core, FMOD_System_SetOutput) LOAD(core, FMOD_System_GetDSPBufferSize) LOAD(core, FMOD_System_SetSoftwareFormat)
    if (FMOD_Studio_System_Create(&g_sys, 0x00020209)) { fprintf(stderr, "Create falhou\n"); return 0; }
    FMOD_Studio_System_GetCoreSystem(g_sys, &g_core);
    FMOD_System_SetOutput(g_core, wav_out ? 5 /* WAVWRITER_NRT */ : 4 /* NOSOUND_NRT */);
    FMOD_System_SetSoftwareFormat(g_core, RATE, 3 /* STEREO */, 0);
    /* studio SYNCHRONOUS_UPDATE; core STREAM_FROM_UPDATE | MIX_FROM_UPDATE: tudo determinístico por update */
    if (FMOD_Studio_System_Initialize(g_sys, 256, 2, 1 | 2, (void*)wav_out)) { fprintf(stderr, "Initialize falhou\n"); return 0; }
    FMOD_System_GetDSPBufferSize(g_core, &g_block, &nbuf);
    for (b = 0; b < 4; b++) {
        snprintf(path, sizeof path, "%s\\sound\\Desktop\\%s", game, names[b]);
        if (FMOD_Studio_System_LoadBankFile(g_sys, path, 0, &g_banks[b])) { fprintf(stderr, "bank %s falhou\n", path); return 0; }
    }
    return 1;
}

static int cmd_list(const char* game, const char* out) {
    FILE* t;
    int b, i;
    if (!fmod_open(game, NULL)) return 1;
    t = fopen(out, "w");
    if (!t) return 1;
    fprintf(t, "caminho\ttimeline_ms\toneshot\t3d\tdist_min\tdist_max\tparametros\n");
    for (b = 0; b < 2; b++) {
        FBank* bank = g_banks[2 + b];   /* sfx.bank, music.bank */
        FDesc** list;
        int n = 0, got = 0;
        FMOD_Studio_Bank_GetEventCount(bank, &n);
        list = (FDesc**)calloc((size_t)n + 1, sizeof(FDesc*));
        FMOD_Studio_Bank_GetEventList(bank, list, n, &got);
        for (i = 0; i < got; i++) {
            char ep[512], params[1024] = "";
            int len = 0, one = 0, is3d = 0, np = 0, k;
            float dmin = 0, dmax = 0;
            FMOD_Studio_EventDescription_GetPath(list[i], ep, sizeof ep, NULL);
            FMOD_Studio_EventDescription_GetLength(list[i], &len);
            FMOD_Studio_EventDescription_IsOneshot(list[i], &one);
            FMOD_Studio_EventDescription_Is3D(list[i], &is3d);
            FMOD_Studio_EventDescription_GetMinMaxDistance(list[i], &dmin, &dmax);
            FMOD_Studio_EventDescription_GetParameterDescriptionCount(list[i], &np);
            for (k = 0; k < np; k++) {
                FParamDesc pd;
                char p1[128];
                memset(&pd, 0, sizeof pd);
                FMOD_Studio_EventDescription_GetParameterDescriptionByIndex(list[i], k, &pd);
                snprintf(p1, sizeof p1, "%s%s:%g:%g:%g", k ? "," : "", pd.name ? pd.name : "?", pd.minimum, pd.maximum, pd.defaultvalue);
                strncat(params, p1, sizeof params - strlen(params) - 1);
            }
            fprintf(t, "%s\t%d\t%d\t%d\t%g\t%g\t%s\n", ep, len, one, is3d, dmin, dmax, params);
        }
        free(list);
    }
    fclose(t);
    FMOD_Studio_System_Release(g_sys);
    return 0;
}

static int cmd_render(const char* game, const char* wav, const char* ev, double maxsec, int np, char** params) {
    FDesc* d = NULL;
    FInst* in = NULL;
    long long k, maxblocks, blocks = 0;
    int i, st = 0;
    if (!fmod_open(game, wav)) return 1;
    if (FMOD_Studio_System_GetEvent(g_sys, ev, &d) || !d) { fprintf(stderr, "evento não existe: %s\n", ev); return 1; }
    /* Carrega os samples de TODOS os bancos e espera terminar ANTES de gravar: o WAVWRITER grava
     * desde o primeiro update, e se o evento começar enquanto os samples carregam, o tempo de
     * carga vira silêncio no começo (variável). Só os samples do próprio evento não bastam: as
     * músicas usam eventos aninhados, e sem eles os loops sumiam (w1/entrance, tutorial...).
     * A latência fixa que sobra (~11 blocos) é cortada pelo build_audio.py. */
    {
        int b;
        for (b = 0; b < 4; b++) if (g_banks[b]) FMOD_Studio_Bank_LoadSampleData(g_banks[b]);
    }
    FMOD_Studio_System_FlushSampleLoading(g_sys);
    FMOD_Studio_EventDescription_CreateInstance(d, &in);
    for (i = 0; i < np; i++) {
        char name[128], *eq;
        strncpy(name, params[i], sizeof name - 1); name[sizeof name - 1] = 0;
        eq = strchr(name, '=');
        if (!eq) continue;
        *eq = 0;
        if (!strcmp(name, "@x") || !strcmp(name, "@y")) {   /* posição 3D (ouvinte na origem), como a extensão faz */
            static float a[12] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 0 };
            a[name[1] == 'x' ? 0 : 1] = (float)atof(eq + 1);
            FMOD_Studio_EventInstance_Set3DAttributes(in, a);
            continue;
        }
        FMOD_Studio_EventInstance_SetParameterByName(in, name, (float)atof(eq + 1), 1);
    }
    FMOD_Studio_EventInstance_Start(in);
    maxblocks = (long long)(maxsec * RATE / g_block);
    for (k = 0; k < maxblocks; k++) {
        FMOD_Studio_System_Update(g_sys); blocks++;
        FMOD_Studio_EventInstance_GetPlaybackState(in, &st);
        if (getenv("AC_DEBUG") && k < 30) { int tl = 0; FMOD_Studio_EventInstance_GetTimelinePosition(in, &tl); fprintf(stderr, "bloco %lld (amostra %lld): estado %d, timeline %d ms\n", k, blocks * g_block, st, tl); }
        if (st == 2 && k > 2) break;   /* STOPPED */
    }
    FMOD_Studio_EventInstance_Release(in);
    FMOD_Studio_System_Release(g_sys);
    printf("%lld %d\n", blocks * g_block, st == 2 ? 1 : 0);   /* amostras, parou sozinho */
    return 0;
}

/* ---------------------------------------------------------------- IMA ADPCM */
static const int ima_step[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97,
    107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
    876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428,
    4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350,
    22385, 24623, 27086, 29794, 32767 };
static const int ima_index[16] = { -1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8 };

static int ima_encode_sample(int s, int* pred, int* idx) {
    int step = ima_step[*idx], diff = s - *pred, code = 0, vpdiff = step >> 3;
    if (diff < 0) { code = 8; diff = -diff; }
    if (diff >= step) { code |= 4; diff -= step; vpdiff += step; }
    step >>= 1;
    if (diff >= step) { code |= 2; diff -= step; vpdiff += step; }
    step >>= 1;
    if (diff >= step) { code |= 1; vpdiff += step; }
    if (code & 8) *pred -= vpdiff; else *pred += vpdiff;
    if (*pred > 32767) *pred = 32767;
    if (*pred < -32768) *pred = -32768;
    *idx += ima_index[code];
    if (*idx < 0) *idx = 0;
    if (*idx > 88) *idx = 88;
    return code;
}

static void put32(unsigned char* p, unsigned v) { p[0] = (unsigned char)(v >> 24); p[1] = (unsigned char)(v >> 16); p[2] = (unsigned char)(v >> 8); p[3] = (unsigned char)v; }
static void put16(unsigned char* p, unsigned v) { p[0] = (unsigned char)(v >> 8); p[1] = (unsigned char)v; }

static void put32(unsigned char* p, unsigned v);
static void put16(unsigned char* p, unsigned v);

static int write_vorbis(FILE* o, const short* pcm, long long frames, int ch) {
    vorbis_info vi;
    vorbis_comment vc;
    vorbis_dsp_state vd;
    vorbis_block vb;
    ogg_stream_state os;
    ogg_page og;
    ogg_packet op, hc, hcc;
    long long i;
    int eos = 0;
    vorbis_info_init(&vi);
    if (vorbis_encode_init_vbr(&vi, ch, RATE, VORBIS_QUALITY)) return 1;
    vorbis_comment_init(&vc);
    vorbis_analysis_init(&vd, &vi);
    vorbis_block_init(&vd, &vb);
    ogg_stream_init(&os, 1);
    vorbis_analysis_headerout(&vd, &vc, &op, &hc, &hcc);
    ogg_stream_packetin(&os, &op); ogg_stream_packetin(&os, &hc); ogg_stream_packetin(&os, &hcc);
    while (ogg_stream_flush(&os, &og)) { fwrite(og.header, 1, (size_t)og.header_len, o); fwrite(og.body, 1, (size_t)og.body_len, o); }
    for (i = 0; ; i += 4096) {
        long n = (long)(frames - i < 4096 ? frames - i : 4096), k;
        int c;
        if (n <= 0) vorbis_analysis_wrote(&vd, 0);
        else {
            float** buf = vorbis_analysis_buffer(&vd, (int)n);
            for (k = 0; k < n; k++) for (c = 0; c < ch; c++) buf[c][k] = pcm[(i + k) * ch + c] / 32768.0f;
            vorbis_analysis_wrote(&vd, (int)n);
        }
        while (vorbis_analysis_blockout(&vd, &vb) == 1) {
            vorbis_analysis(&vb, NULL);
            vorbis_bitrate_addblock(&vb);
            while (vorbis_bitrate_flushpacket(&vd, &op)) {
                ogg_stream_packetin(&os, &op);
                while (!eos && ogg_stream_pageout(&os, &og)) {
                    fwrite(og.header, 1, (size_t)og.header_len, o); fwrite(og.body, 1, (size_t)og.body_len, o);
                    if (ogg_page_eos(&og)) eos = 1;
                }
            }
        }
        if (n <= 0) break;
    }
    while (!eos && ogg_stream_flush(&os, &og)) {
        fwrite(og.header, 1, (size_t)og.header_len, o); fwrite(og.body, 1, (size_t)og.body_len, o);
        if (ogg_page_eos(&og)) eos = 1;
    }
    ogg_stream_clear(&os); vorbis_block_clear(&vb); vorbis_dsp_clear(&vd); vorbis_comment_clear(&vc); vorbis_info_clear(&vi);
    return 0;
}

static int cmd_encode(const char* in, const char* out, long long a, long long b, long long ls, long long le) {
    FILE* f = fopen(in, "rb");
    unsigned char h2[32], ck[8], fmt[40];
    long long data_off = -1, data_len = 0;
    short* pcm;
    long long frames, total, i;
    int ch = 2, bytes_per_block, c;
    FILE* o;
    int pred[2] = { 0, 0 }, idx[2] = { 0, 0 };
    if (!f) return 1;
    /* WAV do FMOD: PCM16 com fmt estendido; percorre os chunks até "data" */
    _fseeki64(f, 12, SEEK_SET);
    while (fread(ck, 1, 8, f) == 8) {
        long long n = (long long)(ck[4] | (ck[5] << 8) | (ck[6] << 16) | ((unsigned)ck[7] << 24));
        if (!memcmp(ck, "fmt ", 4)) {
            size_t r = n < 40 ? (size_t)n : 40;
            if (fread(fmt, 1, r, f) < 16) break;
            ch = fmt[2];
            _fseeki64(f, n - (long long)r, SEEK_CUR);
        } else if (!memcmp(ck, "data", 4)) { data_off = _ftelli64(f); data_len = n; break; }
        else _fseeki64(f, n + (n & 1), SEEK_CUR);
    }
    if (data_off < 0) { fprintf(stderr, "WAV sem dados\n"); return 1; }
    total = data_len / (2 * ch);
    if (b > total) b = total;
    frames = b - a;
    if (frames <= 0) return 1;
    pcm = (short*)malloc((size_t)frames * ch * 2 + 16);
    _fseeki64(f, data_off + a * 2 * ch, SEEK_SET);
    if (fread(pcm, 2 * ch, (size_t)frames, f) != (size_t)frames) { fprintf(stderr, "leitura curta\n"); return 1; }
    fclose(f);
    o = fopen(out, "wb");
    if (!o) return 1;
    if (frames >= VORBIS_MIN_FRAMES) {
        memset(h2, 0, sizeof h2);
        memcpy(h2, "PTV1", 4);
        put32(h2 + 4, RATE); put16(h2 + 8, (unsigned)ch);
        put32(h2 + 12, (unsigned)frames);
        put32(h2 + 16, le > ls ? (unsigned)(ls - a) : 0);
        put32(h2 + 20, le > ls ? (unsigned)(le - a) : 0);
        fwrite(h2, 1, 32, o);
        c = write_vorbis(o, pcm, frames, ch);
        fclose(o);
        free(pcm);
        return c;
    }
    bytes_per_block = ch * 4 + ch * BLOCK_FRAMES / 2;
    memcpy(h2, "PTA1", 4);
    put32(h2 + 4, RATE); put16(h2 + 8, (unsigned)ch); put16(h2 + 10, BLOCK_FRAMES);
    put32(h2 + 12, (unsigned)frames);
    put32(h2 + 16, le > ls ? (unsigned)(ls - a) : 0);
    put32(h2 + 20, le > ls ? (unsigned)(le - a) : 0);
    put32(h2 + 24, (unsigned)bytes_per_block);
    put32(h2 + 28, 0);
    fwrite(h2, 1, 32, o);
    for (i = 0; i < frames; i += BLOCK_FRAMES) {
        unsigned char blk[4 * 2 + BLOCK_FRAMES];
        unsigned char* p = blk + 4 * ch;
        int k, g;
        memset(blk, 0, sizeof blk);
        for (c = 0; c < ch; c++) {
            /* o preditor do bloco é a primeira amostra (sem codificar); o índice continua */
            int s0 = i < frames ? pcm[i * ch + c] : 0;
            pred[c] = s0;
            put16(blk + 4 * c, (unsigned)(unsigned short)(short)s0);
            blk[4 * c + 2] = (unsigned char)idx[c];
        }
        /* grupos de 8 amostras por canal, intercalados */
        for (g = 0; g < BLOCK_FRAMES; g += 8)
            for (c = 0; c < ch; c++)
                for (k = 0; k < 8; k += 2) {
                    long long n0 = i + g + k, n1 = n0 + 1;
                    int s0 = n0 < frames ? pcm[n0 * ch + c] : 0, s1 = n1 < frames ? pcm[n1 * ch + c] : 0;
                    int c0 = ima_encode_sample(s0, &pred[c], &idx[c]);
                    int c1 = ima_encode_sample(s1, &pred[c], &idx[c]);
                    *p++ = (unsigned char)(c0 | (c1 << 4));
                }
        fwrite(blk, 1, (size_t)bytes_per_block, o);
    }
    fclose(o);
    free(pcm);
    return 0;
}

int main(int argc, char** argv) {
    if (argc >= 4 && !strcmp(argv[1], "list")) return cmd_list(argv[2], argv[3]);
    if (argc >= 6 && !strcmp(argv[1], "render")) return cmd_render(argv[2], argv[3], argv[4], atof(argv[5]), argc - 6, argv + 6);
    if (argc >= 8 && !strcmp(argv[1], "encode"))
        return cmd_encode(argv[2], argv[3], _atoi64(argv[4]), _atoi64(argv[5]), _atoi64(argv[6]), _atoi64(argv[7]));
    fprintf(stderr, "uso: audioconv list|render|encode ... (ver o cabeçalho do fonte)\n");
    return 1;
}
