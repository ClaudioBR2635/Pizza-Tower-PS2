/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "pkg.h"
#include "be.h"
#include "names.h"
#include "vfs.h"
#include "inst.h"

Package g_pkg;

typedef struct { const uint8_t* p; uint32_t size; } Section;

static Section find_sec(const char* tag) {
    Section s = { NULL, 0 };
    uint32_t n = be_u32(g_pkg.data + 8), i;
    for (i = 0; i < n; i++) {
        const uint8_t* e = g_pkg.data + 12 + i * 12;
        if (memcmp(e, tag, 4) == 0) {
            s.p = g_pkg.data + be_u32(e + 4);
            s.size = be_u32(e + 8);
            return s;
        }
    }
    pt_fatal("pacote: seção '%s' ausente", tag);
    return s;
}

const char* pkg_str(uint32_t idx) {
    if (idx == 0xFFFFFFFFu || (int)idx >= g_pkg.nstr) return "";
    return g_pkg.str[idx];
}

#define W(p, k) be_u32((p) + 4 * (k))
#define WI(p, k) be_i32((p) + 4 * (k))
#define WF(p, k) be_f32((p) + 4 * (k))

int pkg_load(const char* path) {
    Section s;
    int i, k;
    const uint8_t* p;
    g_pkg.data = vfs_read(path, &g_pkg.size);
    if (!g_pkg.data) { pt_log("não consegui abrir %s", path); return 0; }
    if (memcmp(g_pkg.data, "PTP1", 4) != 0) pt_fatal("%s não é um pacote PTP1", path);

    /* strings primeiro: todo o resto referencia */
    s = find_sec("STR ");
    g_pkg.nstr = (int)be_u32(s.p);
    g_pkg.str = (const char**)pt_malloc(sizeof(char*) * (size_t)g_pkg.nstr);
    g_pkg.gstr = (GMString**)pt_calloc((size_t)g_pkg.nstr, sizeof(GMString*));
    p = s.p + 4 + 4 * (size_t)g_pkg.nstr;
    for (i = 0; i < g_pkg.nstr; i++) g_pkg.str[i] = (const char*)(p + be_u32(s.p + 4 + 4 * i));

    s = find_sec("GEN ");
    g_pkg.game_name = pkg_str(W(s.p, 0));
    g_pkg.window_w = (int)W(s.p, 1);
    g_pkg.window_h = (int)W(s.p, 2);
    g_pkg.fps = WF(s.p, 3);
    g_pkg.nroom_order = (int)W(s.p, 4);
    g_pkg.room_order = (int32_t*)pt_malloc(sizeof(int32_t) * (size_t)g_pkg.nroom_order);
    for (i = 0; i < g_pkg.nroom_order; i++) g_pkg.room_order[i] = WI(s.p, 5 + i);

    s = find_sec("VAR ");
    g_pkg.nvar = (int)W(s.p, 0);
    g_pkg.inst_var_count = (int)W(s.p, 1);
    g_pkg.var = (VarDef*)pt_malloc(sizeof(VarDef) * (size_t)g_pkg.nvar);
    names_init(g_pkg.inst_var_count);
    for (i = 0; i < g_pkg.nvar; i++) {
        p = s.p + 12 + 12 * i;
        g_pkg.var[i].name = pkg_str(W(p, 0));
        g_pkg.var[i].inst_type = WI(p, 1);
        g_pkg.var[i].var_id = WI(p, 2);
    }
    /* Primeiro registra os ids "oficiais" (var_id >= 0), depois os built-ins. */
    for (i = 0; i < g_pkg.nvar; i++)
        if (g_pkg.var[i].var_id >= 0) names_register(g_pkg.var[i].name, g_pkg.var[i].var_id);
    for (i = 0; i < g_pkg.nvar; i++) {
        VarDef* v = &g_pkg.var[i];
        /* built-in pelo nome em qualquer entrada: há argumentN com var_id >= 0 (instância -6) */
        v->builtin = bv_lookup(v->name);
        v->slot = v->var_id >= 0 ? v->var_id : names_intern(v->name);
    }

    s = find_sec("FUN ");
    g_pkg.nfun = (int)W(s.p, 0);
    g_pkg.fun = (FunDef*)pt_malloc(sizeof(FunDef) * (size_t)g_pkg.nfun);
    for (i = 0; i < g_pkg.nfun; i++) {
        g_pkg.fun[i].name = pkg_str(W(s.p, 1 + 2 * i));
        g_pkg.fun[i].code = WI(s.p, 2 + 2 * i);
        g_pkg.fun[i].builtin = -1;  /* resolvido por builtins_resolve() */
    }

    s = find_sec("CODE");
    g_pkg.ncode = (int)W(s.p, 0);
    g_pkg.code = (CodeDef*)pt_malloc(sizeof(CodeDef) * (size_t)g_pkg.ncode);
    for (i = 0; i < g_pkg.ncode; i++) {
        p = s.p + 4 + 16 * i;
        g_pkg.code[i].name = pkg_str(W(p, 0));
        g_pkg.code[i].blob = W(p, 1);
        g_pkg.code[i].offset = W(p, 2);
        g_pkg.code[i].locals = (uint16_t)(W(p, 3) >> 16);
        g_pkg.code[i].args = (uint16_t)(W(p, 3) & 0xFFFF);
    }
    {
        Section bc = find_sec("BCOD");
        s = find_sec("BLOB");
        g_pkg.nblob = (int)W(s.p, 0);
        g_pkg.blob = (BlobDef*)pt_malloc(sizeof(BlobDef) * (size_t)g_pkg.nblob);
        for (i = 0; i < g_pkg.nblob; i++) {
            g_pkg.blob[i].bc = bc.p + W(s.p, 1 + 2 * i);
            g_pkg.blob[i].len = W(s.p, 2 + 2 * i);
        }
    }

    s = find_sec("SCPT");
    g_pkg.nscript = (int)W(s.p, 0);
    g_pkg.script = pt_malloc(sizeof(*g_pkg.script) * (size_t)g_pkg.nscript);
    for (i = 0; i < g_pkg.nscript; i++) {
        g_pkg.script[i].name = pkg_str(W(s.p, 1 + 2 * i));
        g_pkg.script[i].code = WI(s.p, 2 + 2 * i);
    }
    s = find_sec("GLOB");
    g_pkg.nglob = (int)W(s.p, 0);
    g_pkg.glob = (int32_t*)pt_malloc(sizeof(int32_t) * (size_t)(g_pkg.nglob + 1));
    for (i = 0; i < g_pkg.nglob; i++) g_pkg.glob[i] = WI(s.p, 1 + i);

    s = find_sec("OBJT");
    g_pkg.nobj = (int)W(s.p, 0);
    g_pkg.obj = (ObjDef*)pt_malloc(sizeof(ObjDef) * (size_t)g_pkg.nobj);
    for (i = 0; i < g_pkg.nobj; i++) {
        ObjDef* o = &g_pkg.obj[i];
        p = s.p + 4 + 39 * 4 * i;
        o->name = pkg_str(W(p, 0)); o->sprite = WI(p, 1); o->visible = WI(p, 2); o->managed = WI(p, 3);
        o->solid = WI(p, 4); o->depth = WI(p, 5); o->persistent = WI(p, 6); o->parent = WI(p, 7); o->mask = WI(p, 8);
        for (k = 0; k < N_EVENT_TYPES; k++) { o->ev_start[k] = W(p, 9 + k); o->ev_count[k] = W(p, 24 + k); }
    }
    s = find_sec("EVNT");
    g_pkg.nevent = (int)(s.size / 8);
    g_pkg.event = (EventDef*)pt_malloc(sizeof(EventDef) * (size_t)(g_pkg.nevent + 1));
    for (i = 0; i < g_pkg.nevent; i++) { g_pkg.event[i].sub = W(s.p, 2 * i); g_pkg.event[i].code = WI(s.p, 2 * i + 1); }

    s = find_sec("TPAG");
    g_pkg.ntpag = (int)W(s.p, 0);
    g_pkg.tpag = (TpagDef*)pt_malloc(sizeof(TpagDef) * (size_t)g_pkg.ntpag);
    for (i = 0; i < g_pkg.ntpag; i++) {
        uint16_t* t = &g_pkg.tpag[i].sx;
        p = s.p + 4 + 24 * i;
        for (k = 0; k < 11; k++) t[k] = be_u16(p + 2 * k);
    }

    s = find_sec("SPRT");
    g_pkg.nsprite = (int)W(s.p, 0);
    g_pkg.sprite = (SpriteDef*)pt_malloc(sizeof(SpriteDef) * (size_t)g_pkg.nsprite);
    for (i = 0; i < g_pkg.nsprite; i++) {
        SpriteDef* d = &g_pkg.sprite[i];
        p = s.p + 4 + 17 * 4 * i;
        d->name = pkg_str(W(p, 0)); d->w = WI(p, 1); d->h = WI(p, 2);
        d->ml = WI(p, 3); d->mr = WI(p, 4); d->mb = WI(p, 5); d->mt = WI(p, 6);
        d->bboxmode = WI(p, 7); d->sepmasks = WI(p, 8); d->ox = WI(p, 9); d->oy = WI(p, 10);
        d->speed = WF(p, 11); d->speed_type = W(p, 12); d->frame_start = W(p, 13); d->frame_count = W(p, 14);
        d->mask_off = W(p, 15); d->mask_count = W(p, 16);
    }
    s = find_sec("FRAM");
    g_pkg.frames = (uint32_t*)pt_malloc(s.size + 4);
    for (i = 0; i < (int)(s.size / 4); i++) g_pkg.frames[i] = W(s.p, i);
    g_pkg.masks = find_sec("MASK").p;

    s = find_sec("BGND");
    g_pkg.nbg = (int)W(s.p, 0);
    g_pkg.bg = (BgDef*)pt_malloc(sizeof(BgDef) * (size_t)(g_pkg.nbg + 1));
    for (i = 0; i < g_pkg.nbg; i++) {
        BgDef* b = &g_pkg.bg[i];
        p = s.p + 4 + 11 * 4 * i;
        b->name = pkg_str(W(p, 0)); b->tpag = W(p, 1); b->tw = W(p, 2); b->th = W(p, 3); b->bx = W(p, 4);
        b->by = W(p, 5); b->cols = W(p, 6); b->items = W(p, 7); b->count = W(p, 8); b->frame_len = W(p, 9);
        b->ids_start = W(p, 10);
    }
    g_pkg.tile_ids = find_sec("TILE").p;

    s = find_sec("FONT");
    g_pkg.nfont = (int)W(s.p, 0);
    g_pkg.font = (FontDef*)pt_calloc((size_t)g_pkg.nfont + 1, sizeof(FontDef));
    for (i = 0; i < g_pkg.nfont; i++) {
        FontDef* fd = &g_pkg.font[i];
        p = s.p + 4 + 24 * i;
        fd->name = pkg_str(W(p, 0)); fd->tpag = W(p, 1); fd->gstart = W(p, 2); fd->gcount = W(p, 3);
        fd->lineh = W(p, 4); fd->ascender = W(p, 5);
    }
    s = find_sec("FGLY");
    g_pkg.glyph = (GlyphDef*)pt_calloc(s.size / 28 + 1, sizeof(GlyphDef));
    for (i = 0; i < (int)(s.size / 28); i++) {
        GlyphDef* gd = &g_pkg.glyph[i];
        p = s.p + 28 * i;
        gd->ch = W(p, 0); gd->x = W(p, 1); gd->y = W(p, 2); gd->w = W(p, 3); gd->h = W(p, 4);
        gd->shift = WI(p, 5); gd->offset = WI(p, 6);
    }

    s = find_sec("TXTR");
    g_pkg.ntex = (int)W(s.p, 0);
    g_pkg.tex = (TexDef*)pt_malloc(sizeof(TexDef) * (size_t)g_pkg.ntex);
    for (i = 0; i < g_pkg.ntex; i++) {
        g_pkg.tex[i].w = W(s.p, 1 + 4 * i); g_pkg.tex[i].h = W(s.p, 2 + 4 * i);
        g_pkg.tex[i].group = W(s.p, 3 + 4 * i); g_pkg.tex[i].size = W(s.p, 4 + 4 * i);
    }
    s = find_sec("TGRP");
    g_pkg.ngroup = (int)W(s.p, 0);
    g_pkg.group = pt_malloc(sizeof(*g_pkg.group) * (size_t)g_pkg.ngroup);
    p = s.p + 4;
    for (i = 0; i < g_pkg.ngroup; i++) {
        g_pkg.group[i].name = pkg_str(W(p, 0));
        g_pkg.group[i].npages = (int)W(p, 1);
        g_pkg.group[i].pages = (int32_t*)pt_malloc(sizeof(int32_t) * (size_t)(g_pkg.group[i].npages + 1));
        for (k = 0; k < g_pkg.group[i].npages; k++) g_pkg.group[i].pages[k] = WI(p, 2 + k);
        p += 4 * (2 + (size_t)g_pkg.group[i].npages);
    }

    s = find_sec("ROOM");
    g_pkg.nroom = (int)W(s.p, 0);
    g_pkg.room = (RoomDef*)pt_malloc(sizeof(RoomDef) * (size_t)g_pkg.nroom);
    for (i = 0; i < g_pkg.nroom; i++) {
        RoomDef* r = &g_pkg.room[i];
        p = s.p + 4 + 15 * 4 * i;
        r->name = pkg_str(W(p, 0)); r->w = WI(p, 1); r->h = WI(p, 2); r->speed = WI(p, 3);
        r->persistent = WI(p, 4); r->bgcolor = W(p, 5); r->drawbg = W(p, 6); r->cc = WI(p, 7);
        r->flags = W(p, 8); r->view_start = W(p, 9); r->nview = W(p, 10); r->inst_start = W(p, 11);
        r->ninst = W(p, 12); r->layer_start = W(p, 13); r->nlayer = W(p, 14);
    }
    s = find_sec("RVIW");
    g_pkg.rview = (RoomViewDef*)pt_calloc(s.size / 56 + 1, sizeof(RoomViewDef));
    for (i = 0; i < (int)(s.size / 56); i++) {
        int32_t* d = &g_pkg.rview[i].enabled;
        for (k = 0; k < 14; k++) d[k] = WI(s.p + 56 * i, k);
    }
    s = find_sec("RINS");
    g_pkg.rinst = (RoomInstDef*)pt_calloc(s.size / 48 + 1, sizeof(RoomInstDef));
    for (i = 0; i < (int)(s.size / 48); i++) {
        RoomInstDef* d = &g_pkg.rinst[i];
        p = s.p + 48 * i;
        d->x = WI(p, 0); d->y = WI(p, 1); d->obj = WI(p, 2); d->id = W(p, 3); d->cc = WI(p, 4);
        d->sx = WF(p, 5); d->sy = WF(p, 6); d->ispd = WF(p, 7); d->iidx = WI(p, 8); d->color = W(p, 9);
        d->rot = WF(p, 10); d->precc = WI(p, 11);
    }
    s = find_sec("RLAY");
    g_pkg.rlayer = (RoomLayerDef*)pt_calloc(s.size / 96 + 1, sizeof(RoomLayerDef));
    for (i = 0; i < (int)(s.size / 96); i++) {
        RoomLayerDef* d = &g_pkg.rlayer[i];
        p = s.p + 96 * i;
        d->name = pkg_str(W(p, 0)); d->id = W(p, 1); d->type = W(p, 2); d->depth = WI(p, 3);
        d->xoff = WF(p, 4); d->yoff = WF(p, 5); d->hsp = WF(p, 6); d->vsp = WF(p, 7); d->visible = W(p, 8);
        for (k = 0; k < 15; k++) d->w[k] = W(p, 9 + k);
    }
    s = find_sec("RLID");
    g_pkg.rlid = (uint32_t*)pt_malloc(s.size + 4);
    for (i = 0; i < (int)(s.size / 4); i++) g_pkg.rlid[i] = W(s.p, i);
    s = find_sec("RASP");
    g_pkg.rasp = (RoomSpriteDef*)pt_calloc(s.size / 44 + 1, sizeof(RoomSpriteDef));
    for (i = 0; i < (int)(s.size / 44); i++) {
        RoomSpriteDef* d = &g_pkg.rasp[i];
        p = s.p + 44 * i;
        d->name = pkg_str(W(p, 0)); d->sprite = WI(p, 1); d->x = WI(p, 2); d->y = WI(p, 3);
        d->sx = WF(p, 4); d->sy = WF(p, 5); d->color = W(p, 6); d->aspd = WF(p, 7); d->aspd_type = W(p, 8);
        d->frame = WF(p, 9); d->rot = WF(p, 10);
    }
    g_pkg.rtil = find_sec("RTIL").p;

    pt_log("pacote: %d strings, %d códigos, %d objetos, %d rooms, %d sprites, %d páginas",
           g_pkg.nstr, g_pkg.ncode, g_pkg.nobj, g_pkg.nroom, g_pkg.nsprite, g_pkg.ntex);
    return 1;
}

static int find_name(const char* name, int n, size_t stride, const void* base) {
    int i;
    for (i = 0; i < n; i++) {
        const char* nm = *(const char* const*)((const uint8_t*)base + stride * (size_t)i);
        if (strcmp(nm, name) == 0) return i;
    }
    return -1;
}
int pkg_find_object(const char* n) { return find_name(n, g_pkg.nobj, sizeof(ObjDef), g_pkg.obj); }
int pkg_find_sprite(const char* n) { return find_name(n, g_pkg.nsprite, sizeof(SpriteDef), g_pkg.sprite); }
int pkg_find_room(const char* n) { return find_name(n, g_pkg.nroom, sizeof(RoomDef), g_pkg.room); }
int pkg_find_code(const char* n) { return find_name(n, g_pkg.ncode, sizeof(CodeDef), g_pkg.code); }
