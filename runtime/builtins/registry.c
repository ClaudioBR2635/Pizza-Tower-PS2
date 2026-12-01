/* SPDX-License-Identifier: GPL-3.0-or-later
 * Registro das built-ins: nome -> função. Cada família exporta uma tabela terminada em {0}. */
#include "bi.h"
#include "../platform/platform.h"

extern const BuiltinEntry bi_core_tab[], bi_math_tab[], bi_string_tab[], bi_ds_tab[],
    bi_instance_tab[], bi_draw_tab[], bi_io_tab[], bi_audio_tab[], bi_stub_tab[];

static const BuiltinEntry* const TABLES[] = {
    bi_core_tab, bi_math_tab, bi_string_tab, bi_ds_tab, bi_instance_tab, bi_draw_tab, bi_io_tab, bi_audio_tab, bi_stub_tab, NULL
};

static const BuiltinEntry** g_all;
static int g_nall;

static void build(void) {
    int t, k, n = 0;
    if (g_all) return;
    for (t = 0; TABLES[t]; t++) for (k = 0; TABLES[t][k].name; k++) n++;
    g_all = (const BuiltinEntry**)pt_malloc(sizeof(BuiltinEntry*) * (size_t)n);
    for (t = 0; TABLES[t]; t++) for (k = 0; TABLES[t][k].name; k++) g_all[g_nall++] = &TABLES[t][k];
}

int builtin_find(const char* name) {
    int i;
    build();
    for (i = 0; i < g_nall; i++) if (strcmp(g_all[i]->name, name) == 0) return i;
    return -1;
}
BuiltinFn builtin_fn(int id) { build(); return (id >= 0 && id < g_nall) ? g_all[id]->fn : NULL; }
const char* builtin_name(int id) { build(); return (id >= 0 && id < g_nall) ? g_all[id]->name : "?"; }

Value builtin_call(int id, int argc, Value* argv) {
    BuiltinFn fn = builtin_fn(id);
    if (!fn) return v_real(0);
    return fn(argc, argv);
}

void builtins_resolve(void) {
    int i, missing = 0, total = 0;
    FILE* f;
    char path[512];
    build();
    snprintf(path, sizeof path, "%s/builtins_missing.txt", plat_save_dir());
    f = fopen(path, "w");
    for (i = 0; i < g_pkg.nfun; i++) {
        FunDef* fd = &g_pkg.fun[i];
        if (fd->code >= 0) continue;
        total++;
        fd->builtin = builtin_find(fd->name);
        if (fd->builtin < 0) { missing++; if (f) fprintf(f, "%s\n", fd->name); }
    }
    if (f) fclose(f);
    pt_log("built-ins: %d registradas, %d chamadas pelo jogo, %d faltando (lista em %s)", g_nall, total, missing, path);
}

/* ---- helpers comuns ---- */
const char* AS(int argc, Value* argv, int i) {
    static char ring[8][512];
    static int k;
    char* buf;
    GMString* s;
    if (i >= argc) return "";
    if (argv[i].t == VT_STRING) return argv[i].u.s->s;
    buf = ring[k++ & 7];
    s = v_to_gms(argv[i]);
    strncpy(buf, s->s, 511); buf[511] = 0;
    v_decref(v_str_take(s));
    return buf;
}

Instance* bi_target_inst(Value v) {
    GMObj* o[1];
    if (vm_resolve_targets(v, o, 1) == 1) return obj_as_inst(o[0]);
    return NULL;
}
