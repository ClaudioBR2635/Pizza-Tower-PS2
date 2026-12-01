/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "names.h"

static const char** g_by_slot;
static int g_nslots, g_capslots, g_next;
typedef struct { const char* key; int slot; } NameEnt;
static NameEnt* g_tab;
static uint32_t g_tcap, g_tcount;

static uint32_t h_str(const char* s) {
    uint32_t h = 2166136261u;
    while (*s) { h ^= (uint8_t)*s++; h *= 16777619u; }
    return h;
}

static void set_slot_name(int slot, const char* name) {
    if (slot >= g_capslots) {
        int nc = g_capslots ? g_capslots : 1024;
        while (nc <= slot) nc *= 2;
        g_by_slot = (const char**)pt_realloc((void*)g_by_slot, sizeof(char*) * (size_t)nc);
        memset((void*)(g_by_slot + g_capslots), 0, sizeof(char*) * (size_t)(nc - g_capslots));
        g_capslots = nc;
    }
    if (!g_by_slot[slot]) g_by_slot[slot] = name;
    if (slot >= g_nslots) g_nslots = slot + 1;
}

static void tab_grow(void) {
    uint32_t oc = g_tcap, i;
    NameEnt* old = g_tab;
    NameEnt* o = old;
    g_tcap = oc ? oc * 2 : 4096;
    g_tab = (NameEnt*)pt_calloc(g_tcap, sizeof(NameEnt));
    g_tcount = 0;
    for (i = 0; i < oc; i++) {
        if (o[i].key) {
            uint32_t j = h_str(o[i].key) & (g_tcap - 1);
            while (g_tab[j].key) j = (j + 1) & (g_tcap - 1);
            g_tab[j] = o[i];
            g_tcount++;
        }
    }
    free(old);
}

void names_init(int first_dynamic) { g_next = first_dynamic; tab_grow(); }

int names_find(const char* name) {
    uint32_t j = h_str(name) & (g_tcap - 1);
    while (g_tab[j].key) {
        if (strcmp(g_tab[j].key, name) == 0) return g_tab[j].slot;
        j = (j + 1) & (g_tcap - 1);
    }
    return -1;
}

void names_register(const char* name, int slot) {
    uint32_t j;
    if (names_find(name) >= 0) { set_slot_name(slot, name); return; }
    if ((g_tcount + 1) * 2 >= g_tcap) tab_grow();
    j = h_str(name) & (g_tcap - 1);
    while (g_tab[j].key) j = (j + 1) & (g_tcap - 1);
    g_tab[j].key = name; g_tab[j].slot = slot; g_tcount++;
    set_slot_name(slot, name);
    if (slot >= g_next) g_next = slot + 1;
}

int names_intern(const char* name) {
    int s = names_find(name);
    char* copy;
    size_t n;
    if (s >= 0) return s;
    n = strlen(name);
    copy = (char*)pt_malloc(n + 1);
    memcpy(copy, name, n + 1);
    s = g_next;
    names_register(copy, s);
    return s;
}

const char* names_get(int slot) {
    if (slot < 0 || slot >= g_nslots || !g_by_slot[slot]) return "?";
    return g_by_slot[slot];
}
