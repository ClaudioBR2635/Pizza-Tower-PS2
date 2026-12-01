/* SPDX-License-Identifier: GPL-3.0-or-later
 * json_parse / json_stringify do GML 2.3: objetos viram structs, null vira undefined. */
#include "json.h"
#include "names.h"
#include <math.h>

typedef struct { const char* p; const char* end; int err; } JP;

static void ws(JP* j) { while (j->p < j->end && (*j->p == ' ' || *j->p == '\t' || *j->p == '\n' || *j->p == '\r')) j->p++; }

static void put_utf8(char** o, uint32_t c) {
    char* s = *o;
    if (c < 0x80) *s++ = (char)c;
    else if (c < 0x800) { *s++ = (char)(0xC0 | (c >> 6)); *s++ = (char)(0x80 | (c & 63)); }
    else if (c < 0x10000) { *s++ = (char)(0xE0 | (c >> 12)); *s++ = (char)(0x80 | ((c >> 6) & 63)); *s++ = (char)(0x80 | (c & 63)); }
    else { *s++ = (char)(0xF0 | (c >> 18)); *s++ = (char)(0x80 | ((c >> 12) & 63)); *s++ = (char)(0x80 | ((c >> 6) & 63)); *s++ = (char)(0x80 | (c & 63)); }
    *o = s;
}

static GMString* parse_str(JP* j) {
    const char* s = ++j->p;
    char* buf;
    char* o;
    GMString* r;
    size_t n = 0;
    while (j->p < j->end && *j->p != '"') { if (*j->p == '\\') j->p++; j->p++; n++; }
    if (j->p >= j->end) { j->err = 1; return gms_new("", 0); }
    buf = (char*)pt_malloc((size_t)(j->p - s) * 2 + 8);
    o = buf;
    while (s < j->p) {
        if (*s != '\\') { *o++ = *s++; continue; }
        s++;
        switch (*s) {
        case 'n': *o++ = '\n'; s++; break;
        case 't': *o++ = '\t'; s++; break;
        case 'r': *o++ = '\r'; s++; break;
        case 'b': *o++ = '\b'; s++; break;
        case 'f': *o++ = '\f'; s++; break;
        case 'u': {
            uint32_t c = 0; int k;
            s++;
            for (k = 0; k < 4 && s < j->p; k++, s++) {
                char h = *s;
                c = c * 16 + (uint32_t)(h >= '0' && h <= '9' ? h - '0' : (h | 32) - 'a' + 10);
            }
            put_utf8(&o, c);
            break;
        }
        default: *o++ = *s++;
        }
    }
    j->p++;
    r = gms_new(buf, (int)(o - buf));
    free(buf);
    (void)n;
    return r;
}

static Value parse_val(JP* j, int depth);

static Value parse_obj(JP* j, int depth) {
    GMObj* o = obj_new_struct();
    j->p++;
    ws(j);
    if (j->p < j->end && *j->p == '}') { j->p++; return v_struct(o); }
    while (j->p < j->end && !j->err) {
        GMString* k;
        Value v;
        ws(j);
        if (*j->p != '"') { j->err = 1; break; }
        k = parse_str(j);
        ws(j);
        if (j->p >= j->end || *j->p != ':') { j->err = 1; v_decref(v_str_take(k)); break; }
        j->p++;
        v = parse_val(j, depth + 1);
        obj_set_var(o, names_intern(k->s), v);
        v_decref(v);
        v_decref(v_str_take(k));
        ws(j);
        if (j->p < j->end && *j->p == ',') { j->p++; continue; }
        if (j->p < j->end && *j->p == '}') { j->p++; break; }
        j->err = 1;
    }
    return v_struct(o);
}

static Value parse_arr(JP* j, int depth) {
    GMArray* a = arr_new(4);
    int n = 0;
    j->p++;
    ws(j);
    if (j->p < j->end && *j->p == ']') { j->p++; return v_arr(a); }
    while (j->p < j->end && !j->err) {
        arr_set(a, n++, parse_val(j, depth + 1));
        ws(j);
        if (j->p < j->end && *j->p == ',') { j->p++; continue; }
        if (j->p < j->end && *j->p == ']') { j->p++; break; }
        j->err = 1;
    }
    return v_arr(a);
}

static Value parse_val(JP* j, int depth) {
    ws(j);
    if (j->p >= j->end || depth > 200) { j->err = 1; return v_undef(); }
    switch (*j->p) {
    case '{': return parse_obj(j, depth);
    case '[': return parse_arr(j, depth);
    case '"': return v_str_take(parse_str(j));
    case 't': if (j->end - j->p >= 4 && !memcmp(j->p, "true", 4)) { j->p += 4; return v_bool(1); } break;
    case 'f': if (j->end - j->p >= 5 && !memcmp(j->p, "false", 5)) { j->p += 5; return v_bool(0); } break;
    case 'n': if (j->end - j->p >= 4 && !memcmp(j->p, "null", 4)) { j->p += 4; return v_undef(); } break;
    default: {
        char* e;
        double d = strtod(j->p, &e);
        if (e != j->p) { j->p = e; return v_real(d); }
    }
    }
    j->err = 1;
    return v_undef();
}

Value json_parse_text(const char* text) {
    JP j;
    Value v;
    j.p = text; j.end = text + strlen(text); j.err = 0;
    v = parse_val(&j, 0);
    if (j.err) pt_log_once("jsonerr", "json_parse: JSON inválido (parcialmente lido)");
    return v;
}

/* ---------------------------------------------------------------- stringify */
typedef struct { char* b; size_t n, cap; } SB;
static void sb_put(SB* s, const char* t, size_t n) {
    while (s->n + n + 1 >= s->cap) { s->cap = s->cap ? s->cap * 2 : 256; s->b = (char*)pt_realloc(s->b, s->cap); }
    memcpy(s->b + s->n, t, n); s->n += n; s->b[s->n] = 0;
}
static void sb_str(SB* s, const char* t) {
    sb_put(s, "\"", 1);
    for (; *t; t++) {
        char e[8];
        switch (*t) {
        case '"': sb_put(s, "\\\"", 2); break;
        case '\\': sb_put(s, "\\\\", 2); break;
        case '\n': sb_put(s, "\\n", 2); break;
        case '\r': sb_put(s, "\\r", 2); break;
        case '\t': sb_put(s, "\\t", 2); break;
        default:
            if ((uint8_t)*t < 0x20) { snprintf(e, sizeof e, "\\u%04x", *t); sb_put(s, e, 6); }
            else sb_put(s, t, 1);
        }
    }
    sb_put(s, "\"", 1);
}
static void stringify(SB* s, Value v, int depth) {
    char num[64];
    if (depth > 64) { sb_put(s, "null", 4); return; }
    switch (v.t) {
    case VT_STRING: sb_str(s, v.u.s->s); return;
    case VT_BOOL: sb_put(s, v.u.i ? "true" : "false", v.u.i ? 4 : 5); return;
    case VT_REAL: case VT_INT32: case VT_INT64: {
        double d = v_to_real(v);
        if (d == floor(d) && fabs(d) < 1e15) snprintf(num, sizeof num, "%.0f", d); else snprintf(num, sizeof num, "%.17g", d);
        sb_put(s, num, strlen(num));
        return;
    }
    case VT_ARRAY: {
        int i;
        sb_put(s, "[", 1);
        for (i = 0; i < v.u.a->len; i++) { if (i) sb_put(s, ",", 1); stringify(s, v.u.a->d[i], depth + 1); }
        sb_put(s, "]", 1);
        return;
    }
    case VT_STRUCT: {
        uint32_t i;
        int first = 1;
        VarMap* m = &v.u.o->vars;
        sb_put(s, "{", 1);
        for (i = 0; i < m->cap; i++) {
            if (m->keys[i] < 0 || m->vals[i].t == VT_METHOD) continue;
            if (!first) sb_put(s, ",", 1);
            first = 0;
            sb_str(s, names_get(m->keys[i]));
            sb_put(s, ":", 1);
            stringify(s, m->vals[i], depth + 1);
        }
        sb_put(s, "}", 1);
        return;
    }
    default: sb_put(s, "null", 4);
    }
}
Value json_stringify_value(Value v) {
    SB s = { NULL, 0, 0 };
    Value r;
    stringify(&s, v, 0);
    r = v_strn(s.b ? s.b : "", (int)s.n);
    free(s.b);
    return r;
}
