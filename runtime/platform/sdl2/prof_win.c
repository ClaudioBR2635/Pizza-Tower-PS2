/* SPDX-License-Identifier: GPL-3.0-or-later
 * Profiler por amostragem (só PC/Windows, depuração).
 * PT_PROF=N: a partir do frame N, uma thread pausa a thread principal a cada ~1 ms
 * e anota o RIP (função C, via dbghelp) e o código GML em execução.
 * O relatório vai para <save>/profile.txt ao sair. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dbghelp.h>
#include <mmsystem.h>
#include <stdio.h>
#include <stdlib.h>
#include "../../core/common.h"
#include "../../core/pkg.h"
#include "../../core/vm.h"

#define NB 65536
static struct { DWORD64 pc; int n; } g_pc[NB];
static int* g_code_hits;
static volatile int g_on, g_quit;
static HANDLE g_main, g_thr;
static long g_total;

static DWORD WINAPI sampler(LPVOID p) {
    CONTEXT c;
    (void)p;
    timeBeginPeriod(1);
    while (!g_quit) {
        Sleep(1);
        if (!g_on) continue;
        if (SuspendThread(g_main) == (DWORD)-1) continue;
        c.ContextFlags = CONTEXT_CONTROL;
        if (GetThreadContext(g_main, &c)) {
            unsigned h = (unsigned)((c.Rip >> 2) * 2654435761u) & (NB - 1);
            while (g_pc[h].pc && g_pc[h].pc != c.Rip) h = (h + 1) & (NB - 1);
            g_pc[h].pc = c.Rip; g_pc[h].n++;
            if (g_frame && g_frame->code >= 0 && g_frame->code < (int)g_pkg.ncode) g_code_hits[g_frame->code]++;
            g_total++;
        }
        ResumeThread(g_main);
    }
    return 0;
}

/* crash nativo: loga exceção, pilha C (dbghelp + ptrun.pdb) e a pilha de código GML */
static LONG WINAPI crash_filter(EXCEPTION_POINTERS* ep) {
    static int once;
    HANDLE proc = GetCurrentProcess(), thr = GetCurrentThread();
    CONTEXT c = *ep->ContextRecord;
    STACKFRAME64 sf;
    char symbuf[sizeof(SYMBOL_INFO) + 256];
    SYMBOL_INFO* sym = (SYMBOL_INFO*)symbuf;
    IMAGEHLP_LINE64 line;
    Frame* fr;
    int i;
    if (once++) return EXCEPTION_CONTINUE_SEARCH;
    pt_log("CRASH: exceção 0x%08lx em %p (endereço lido/escrito: %p)", ep->ExceptionRecord->ExceptionCode,
           ep->ExceptionRecord->ExceptionAddress,
           ep->ExceptionRecord->NumberParameters > 1 ? (void*)ep->ExceptionRecord->ExceptionInformation[1] : NULL);
    for (fr = g_frame, i = 0; fr && i < 24; fr = fr->parent, i++)
        pt_log("  GML #%d: %s", i, fr->code >= 0 && fr->code < g_pkg.ncode ? g_pkg.code[fr->code].name : "?");
    SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME);
    SymInitialize(proc, NULL, TRUE);
    memset(&sf, 0, sizeof sf);
    sf.AddrPC.Offset = c.Rip; sf.AddrPC.Mode = AddrModeFlat;
    sf.AddrFrame.Offset = c.Rbp; sf.AddrFrame.Mode = AddrModeFlat;
    sf.AddrStack.Offset = c.Rsp; sf.AddrStack.Mode = AddrModeFlat;
    for (i = 0; i < 32 && StackWalk64(IMAGE_FILE_MACHINE_AMD64, proc, thr, &sf, &c, NULL, SymFunctionTableAccess64, SymGetModuleBase64, NULL); i++) {
        DWORD64 d64 = 0; DWORD d = 0;
        memset(symbuf, 0, sizeof symbuf);
        sym->SizeOfStruct = sizeof(SYMBOL_INFO); sym->MaxNameLen = 255;
        line.SizeOfStruct = sizeof line;
        if (!SymFromAddr(proc, sf.AddrPC.Offset, &d64, sym)) strcpy(sym->Name, "?");
        if (SymGetLineFromAddr64(proc, sf.AddrPC.Offset, &d, &line))
            pt_log("  C #%d: %s (%s:%lu)", i, sym->Name, line.FileName, line.LineNumber);
        else
            pt_log("  C #%d: %s", i, sym->Name);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

void prof_init(void) {
    { ULONG g = 256 * 1024; SetThreadStackGuarantee(&g); }   /* pilha para logar estouro de pilha */
    SetUnhandledExceptionFilter(crash_filter);
    if (!getenv("PT_PROF")) return;
    g_code_hits = (int*)calloc(g_pkg.ncode + 1, sizeof(int));
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &g_main, 0, FALSE, DUPLICATE_SAME_ACCESS);
    g_thr = CreateThread(NULL, 0, sampler, NULL, 0, NULL);
}
void prof_frame(uint64_t frame) {
    if (g_code_hits && !g_on && frame >= (uint64_t)atoll(getenv("PT_PROF"))) g_on = 1;
}

typedef struct { char name[96]; int n; } Hit;
static int cmp_hit(const void* a, const void* b) { return ((const Hit*)b)->n - ((const Hit*)a)->n; }

void prof_report(const char* path) {
    Hit* fn;
    int nfn = 0, i, j;
    FILE* f;
    HANDLE proc = GetCurrentProcess();
    char symbuf[sizeof(SYMBOL_INFO) + 256];
    SYMBOL_INFO* sym = (SYMBOL_INFO*)symbuf;
    if (!g_code_hits) return;
    g_quit = 1;
    WaitForSingleObject(g_thr, 1000);
    f = fopen(path, "w");
    if (!f) return;
    fprintf(f, "amostras: %ld\n\n== funções C ==\n", g_total);
    SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
    SymInitialize(proc, NULL, TRUE);
    fn = (Hit*)calloc(NB, sizeof(Hit));
    for (i = 0; i < NB; i++) {
        DWORD64 d = 0;
        const char* name = "?";
        if (!g_pc[i].pc) continue;
        sym->SizeOfStruct = sizeof(SYMBOL_INFO); sym->MaxNameLen = 255;
        if (SymFromAddr(proc, g_pc[i].pc, &d, sym)) name = sym->Name;
        for (j = 0; j < nfn && strcmp(fn[j].name, name); j++) {}
        if (j == nfn) { strncpy(fn[nfn].name, name, 95); nfn++; }
        fn[j].n += g_pc[i].n;
    }
    qsort(fn, (size_t)nfn, sizeof(Hit), cmp_hit);
    for (i = 0; i < nfn && i < 40; i++) fprintf(f, "%6.2f%%  %s\n", 100.0 * fn[i].n / g_total, fn[i].name);
    fprintf(f, "\n== código GML (self, frame mais interno) ==\n");
    nfn = 0;
    for (i = 0; i < (int)g_pkg.ncode; i++) if (g_code_hits[i]) { strncpy(fn[nfn].name, g_pkg.code[i].name, 95); fn[nfn].n = g_code_hits[i]; nfn++; }
    qsort(fn, (size_t)nfn, sizeof(Hit), cmp_hit);
    for (i = 0; i < nfn && i < 40; i++) fprintf(f, "%6.2f%%  %s\n", 100.0 * fn[i].n / g_total, fn[i].name);
    fclose(f);
    free(fn);
}
