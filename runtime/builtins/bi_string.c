/* SPDX-License-Identifier: GPL-3.0-or-later
 * Strings. Índices do GML começam em 1 e contam caracteres (UTF-8). */
#include "bi.h"
#include "../core/draw.h"
#include <ctype.h>

/* byte offset do caractere n (0-based) */
static int u8_off(const char* s, int len, int n) {
    int i = 0, c = 0;
    while (i < len && c < n) { i++; while (i < len && ((uint8_t)s[i] & 0xC0) == 0x80) i++; c++; }
    return i;
}
/* string_ord_at/char_at/copy num laço (o lexer de idioma do jogo, 70 mil chamadas na abertura)
 * contavam do começo a cada chamada; string só ASCII (quase todas) vai direto ao byte */
static int gs_ascii(GMString* g) {
    if (!g->ascii) {
        int i;
        g->ascii = 1;
        for (i = 0; i < g->len; i++) if ((uint8_t)g->s[i] & 0x80) { g->ascii = 2; break; }
    }
    return g->ascii == 1;
}
static int u8_offg(GMString* g, int n) { if (gs_ascii(g)) return n < 0 ? 0 : n > g->len ? g->len : n; return u8_off(g->s, g->len, n); }
static int u8_len(const char* s, int len) {
    int i, c = 0;
    for (i = 0; i < len; i++) if (((uint8_t)s[i] & 0xC0) != 0x80) c++;
    return c;
}

static GMString* arg_gms(int argc, Value* argv, int i) {
    if (i < argc && argv[i].t == VT_STRING) { v_incref(argv[i]); return argv[i].u.s; }
    return i < argc ? v_to_gms(argv[i]) : gms_new("", 0);
}
static void rel(GMString* s) { v_decref(v_str_take(s)); }

BI(string_length) { GMString* s = arg_gms(argc, argv, 0); int n = (gs_ascii(s) ? s->len : u8_len(s->s, s->len)); rel(s); R_REAL(n); }
BI(string_byte_length) { GMString* s = arg_gms(argc, argv, 0); int n = s->len; rel(s); R_REAL(n); }
BI(string_char_at) {
    GMString* s = arg_gms(argc, argv, 0);
    int i = AI(argc, argv, 1) - 1, a, b;
    Value r;
    if (i < 0) i = 0;
    a = u8_offg(s, i); b = u8_offg(s, i + 1);
    r = v_strn(s->s + a, b - a);
    rel(s);
    return r;
}
BI(string_ord_at) {
    GMString* s = arg_gms(argc, argv, 0);
    int i = AI(argc, argv, 1) - 1, a;
    const char* p;
    uint32_t c;
    if (i < 0) i = 0;
    a = u8_offg(s, i);
    p = s->s + a;
    c = (uint8_t)*p;
    if (c >= 0xC0) { int n = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : 1; c &= (0x3F >> n); p++; while (n-- && *p) c = (c << 6) | ((uint8_t)*p++ & 0x3F); }
    if (a >= s->len) c = 0;
    rel(s);
    R_REAL(c);
}
BI(string_byte_at) { GMString* s = arg_gms(argc, argv, 0); int i = AI(argc, argv, 1) - 1; int c = (i >= 0 && i < s->len) ? (uint8_t)s->s[i] : 0; rel(s); R_REAL(c); }
BI(string_copy) {
    GMString* s = arg_gms(argc, argv, 0);
    int i = AI(argc, argv, 1) - 1, n = AI(argc, argv, 2), a, b;
    Value r;
    if (i < 0) i = 0;
    if (n < 0) n = 0;
    a = u8_offg(s, i); b = u8_offg(s, i + n);
    r = v_strn(s->s + a, b - a);
    rel(s);
    return r;
}
BI(string_pos) {
    GMString* sub = arg_gms(argc, argv, 0);
    GMString* s = arg_gms(argc, argv, 1);
    const char* p = sub->len ? strstr(s->s, sub->s) : NULL;
    int r = p ? u8_len(s->s, (int)(p - s->s)) + 1 : 0;
    rel(sub); rel(s);
    R_REAL(r);
}
BI(string_count) {
    GMString* sub = arg_gms(argc, argv, 0);
    GMString* s = arg_gms(argc, argv, 1);
    int n = 0;
    const char* p = s->s;
    if (sub->len) while ((p = strstr(p, sub->s)) != NULL) { n++; p += sub->len; }
    rel(sub); rel(s);
    R_REAL(n);
}

static Value replace(int argc, Value* argv, int all) {
    GMString* s = arg_gms(argc, argv, 0);
    GMString* a = arg_gms(argc, argv, 1);
    GMString* b = arg_gms(argc, argv, 2);
    int cap = s->len + 16, len = 0;
    char* out = (char*)pt_malloc((size_t)cap);
    const char* p = s->s;
    const char* q;
    Value r;
    while (a->len && (q = strstr(p, a->s)) != NULL) {
        int pre = (int)(q - p);
        while (len + pre + b->len + 1 >= cap) { cap *= 2; out = (char*)pt_realloc(out, (size_t)cap); }
        memcpy(out + len, p, (size_t)pre); len += pre;
        memcpy(out + len, b->s, (size_t)b->len); len += b->len;
        p = q + a->len;
        if (!all) break;
    }
    {
        int rest = (int)strlen(p);
        while (len + rest + 1 >= cap) { cap *= 2; out = (char*)pt_realloc(out, (size_t)cap); }
        memcpy(out + len, p, (size_t)rest); len += rest;
    }
    r = v_strn(out, len);
    free(out); rel(s); rel(a); rel(b);
    return r;
}
BI(string_replace_all) { return replace(argc, argv, 1); }
BI(string_replace) { return replace(argc, argv, 0); }

static Value filter(int argc, Value* argv, int letters, int digits) {
    GMString* s = arg_gms(argc, argv, 0);
    char* out = (char*)pt_malloc((size_t)s->len + 1);
    int i, n = 0;
    Value r;
    for (i = 0; i < s->len; i++) {
        unsigned char c = (unsigned char)s->s[i];
        if ((letters && ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) || (digits && c >= '0' && c <= '9')) out[n++] = (char)c;
    }
    r = v_strn(out, n);
    free(out); rel(s);
    return r;
}
BI(string_letters) { return filter(argc, argv, 1, 0); }
BI(string_digits) { return filter(argc, argv, 0, 1); }
BI(string_lettersdigits) { return filter(argc, argv, 1, 1); }

static Value change_case(int argc, Value* argv, int up) {
    GMString* s = arg_gms(argc, argv, 0);
    Value r = v_strn(s->s, s->len);
    int i;
    for (i = 0; i < r.u.s->len; i++) r.u.s->s[i] = (char)(up ? toupper((unsigned char)r.u.s->s[i]) : tolower((unsigned char)r.u.s->s[i]));
    rel(s);
    return r;
}
BI(string_upper) { return change_case(argc, argv, 1); }
BI(string_lower) { return change_case(argc, argv, 0); }

BI(string_insert) {
    GMString* sub = arg_gms(argc, argv, 0);
    GMString* s = arg_gms(argc, argv, 1);
    int i = AI(argc, argv, 2) - 1, a;
    GMString* r;
    if (i < 0) i = 0;
    a = u8_offg(s, i);
    r = gms_new(s->s, s->len + sub->len);
    memcpy(r->s + a, sub->s, (size_t)sub->len);
    memcpy(r->s + a + sub->len, s->s + a, (size_t)(s->len - a));
    r->s[r->len] = 0;
    rel(sub); rel(s);
    return v_str_take(r);
}
BI(string_delete) {
    GMString* s = arg_gms(argc, argv, 0);
    int i = AI(argc, argv, 1) - 1, n = AI(argc, argv, 2), a, b;
    GMString* r;
    if (i < 0) i = 0;
    if (n < 0) n = 0;
    a = u8_offg(s, i); b = u8_offg(s, i + n);
    r = gms_new(s->s, s->len - (b - a));
    memcpy(r->s + a, s->s + b, (size_t)(s->len - b));
    r->s[r->len] = 0;
    rel(s);
    return v_str_take(r);
}
BI(string_format) {
    double x = AR(argc, argv, 0);
    int tot = AI(argc, argv, 1), dec = AI(argc, argv, 2);
    char buf[128];
    snprintf(buf, sizeof buf, "%*.*f", tot + (dec > 0 ? dec + 1 : 0), dec, x);
    return v_str(buf);
}
BI(string_hash_to_newline) {
    GMString* s = arg_gms(argc, argv, 0);
    Value r = v_strn(s->s, s->len);
    int i;
    for (i = 0; i < r.u.s->len; i++) if (r.u.s->s[i] == '#' && (i == 0 || r.u.s->s[i - 1] != '\\')) r.u.s->s[i] = '\n';
    rel(s);
    return r;
}
BI(string_split) {
    GMString* s = arg_gms(argc, argv, 0);
    GMString* d = arg_gms(argc, argv, 1);
    int remove_empty = AB(argc, argv, 2), n = 0;
    GMArray* a = arr_new(4);
    const char* p = s->s;
    const char* q;
    while (d->len && (q = strstr(p, d->s)) != NULL) {
        if (!(remove_empty && q == p)) arr_set(a, n++, v_strn(p, (int)(q - p)));
        p = q + d->len;
    }
    if (!(remove_empty && !*p)) arr_set(a, n++, v_str(p));
    rel(s); rel(d);
    return v_arr(a);
}
BI(string_width) { R_REAL(text_width(AS(argc, argv, 0))); }
BI(string_height) { R_REAL(text_height(AS(argc, argv, 0))); }
BI(string_height_ext) { R_REAL(text_height(AS(argc, argv, 0))); }

const BuiltinEntry bi_string_tab[] = {
    REG(string_length), REG(string_byte_length), REG(string_char_at), REG(string_ord_at), REG(string_byte_at),
    REG(string_copy), REG(string_pos), REG(string_count), REG(string_replace_all), REG(string_replace),
    REG(string_letters), REG(string_digits), REG(string_lettersdigits), REG(string_upper), REG(string_lower),
    REG(string_insert), REG(string_delete), REG(string_format), REG(string_hash_to_newline), REG(string_split),
    REG(string_width), REG(string_height), REG(string_height_ext),
    { NULL, NULL }
};
