/* SPDX-License-Identifier: GPL-3.0-or-later
 * Matemática, aleatórios e conversões. */
#include "bi.h"
#include <math.h>

#define PI 3.14159265358979323846

/* xorshift64*: não é bit a bit igual ao do GM (não precisa ser) */
static uint64_t g_rng = 0x9E3779B97F4A7C15ull;
static double rnd01(void) {
    g_rng ^= g_rng >> 12; g_rng ^= g_rng << 25; g_rng ^= g_rng >> 27;
    return (double)((g_rng * 2685821657736338717ull) >> 11) / 9007199254740992.0;
}

BI(floor) { R_REAL(floor(AR(argc, argv, 0))); }
BI(ceil) { R_REAL(ceil(AR(argc, argv, 0))); }
/* round do GM: arredondamento bancário (para o par) */
BI(round) { R_REAL(nearbyint(AR(argc, argv, 0))); }
BI(abs) { R_REAL(fabs(AR(argc, argv, 0))); }
BI(sign) { double x = AR(argc, argv, 0); R_REAL(x > 0 ? 1 : x < 0 ? -1 : 0); }
BI(frac) { double x = AR(argc, argv, 0); R_REAL(x - trunc(x)); }
BI(sqrt) { R_REAL(sqrt(AR(argc, argv, 0))); }
BI(sqr) { double x = AR(argc, argv, 0); R_REAL(x * x); }
BI(power) { R_REAL(pow(AR(argc, argv, 0), AR(argc, argv, 1))); }
BI(sin) { R_REAL(sin(AR(argc, argv, 0))); }
BI(cos) { R_REAL(cos(AR(argc, argv, 0))); }
BI(arctan) { R_REAL(atan(AR(argc, argv, 0))); }
BI(arctan2) { R_REAL(atan2(AR(argc, argv, 0), AR(argc, argv, 1))); }
BI(radtodeg) { R_REAL(AR(argc, argv, 0) * 180 / PI); }
BI(degtorad) { R_REAL(AR(argc, argv, 0) * PI / 180); }
BI(min) { double m = AR(argc, argv, 0); int i; for (i = 1; i < argc; i++) if (AR(argc, argv, i) < m) m = AR(argc, argv, i); R_REAL(m); }
BI(max) { double m = AR(argc, argv, 0); int i; for (i = 1; i < argc; i++) if (AR(argc, argv, i) > m) m = AR(argc, argv, i); R_REAL(m); }
BI(clamp) { double x = AR(argc, argv, 0), a = AR(argc, argv, 1), b = AR(argc, argv, 2); R_REAL(x < a ? a : x > b ? b : x); }
BI(lerp) { double a = AR(argc, argv, 0), b = AR(argc, argv, 1); R_REAL(a + (b - a) * AR(argc, argv, 2)); }
BI(median) {
    double v[64]; int n = argc < 64 ? argc : 64, i, j;
    if (!n) R_REAL(0);
    for (i = 0; i < n; i++) v[i] = AR(argc, argv, i);
    for (i = 1; i < n; i++) for (j = i; j > 0 && v[j - 1] > v[j]; j--) { double t = v[j]; v[j] = v[j - 1]; v[j - 1] = t; }
    R_REAL(v[(n - 1) / 2]);
}
BI(point_direction) {
    double dx = AR(argc, argv, 2) - AR(argc, argv, 0), dy = AR(argc, argv, 3) - AR(argc, argv, 1), d;
    if (dx == 0 && dy == 0) R_REAL(0);
    d = atan2(-dy, dx) * 180 / PI;
    if (d < 0) d += 360;
    R_REAL(d);
}
BI(point_distance) { double dx = AR(argc, argv, 2) - AR(argc, argv, 0), dy = AR(argc, argv, 3) - AR(argc, argv, 1); R_REAL(sqrt(dx * dx + dy * dy)); }
BI(lengthdir_x) { R_REAL(AR(argc, argv, 0) * cos(AR(argc, argv, 1) * PI / 180)); }
BI(lengthdir_y) { R_REAL(-AR(argc, argv, 0) * sin(AR(argc, argv, 1) * PI / 180)); }
BI(angle_difference) {
    double d = fmod(AR(argc, argv, 0) - AR(argc, argv, 1) + 180, 360);
    if (d < 0) d += 360;
    R_REAL(d - 180);
}
BI(point_in_rectangle) {
    double px = AR(argc, argv, 0), py = AR(argc, argv, 1);
    R_BOOL(px >= AR(argc, argv, 2) && px <= AR(argc, argv, 4) && py >= AR(argc, argv, 3) && py <= AR(argc, argv, 5));
}
BI(rectangle_in_rectangle) {
    double ax1 = AR(argc, argv, 0), ay1 = AR(argc, argv, 1), ax2 = AR(argc, argv, 2), ay2 = AR(argc, argv, 3);
    double bx1 = AR(argc, argv, 4), by1 = AR(argc, argv, 5), bx2 = AR(argc, argv, 6), by2 = AR(argc, argv, 7);
    if (ax2 < bx1 || ax1 > bx2 || ay2 < by1 || ay1 > by2) R_REAL(0);
    if (ax1 >= bx1 && ax2 <= bx2 && ay1 >= by1 && ay2 <= by2) R_REAL(1);
    R_REAL(2);
}
BI(rectangle_in_triangle) { UNUSED_ARGS; pt_log_once("rit", "rectangle_in_triangle aproximada (0)"); R_REAL(0); }

BI(random) { R_REAL(rnd01() * AR(argc, argv, 0)); }
BI(random_range) { double a = AR(argc, argv, 0), b = AR(argc, argv, 1); R_REAL(a + rnd01() * (b - a)); }
BI(irandom) { double n = floor(AR(argc, argv, 0)); R_REAL(floor(rnd01() * (n + 1))); }
BI(irandom_range) {
    double a = floor(AR(argc, argv, 0)), b = floor(AR(argc, argv, 1)), t;
    if (a > b) { t = a; a = b; b = t; }
    R_REAL(a + floor(rnd01() * (b - a + 1)));
}
BI(choose) { if (!argc) return v_undef(); return v_copy(argv[(int)(rnd01() * argc) % argc]); }
BI(randomize) { UNUSED_ARGS; g_rng ^= (uint64_t)pt_time_ms() * 0x2545F4914F6CDD1Dull; R_REAL(0); }
BI(random_set_seed) { g_rng = (uint64_t)AI(argc, argv, 0) * 0x9E3779B97F4A7C15ull + 1; return v_undef(); }

BI(real) {
    Value v = AV(argc, argv, 0);
    if (v.t == VT_STRING) R_REAL(atof(v.u.s->s));
    R_REAL(v_to_real(v));
}
BI(string) { return v_str_take(v_to_gms(AV(argc, argv, 0))); }
BI(int64) { return v_int64(v_to_int64(AV(argc, argv, 0))); }
BI(bool) { R_BOOL(v_to_bool(AV(argc, argv, 0))); }
BI(ord) { const char* s = AS(argc, argv, 0); R_REAL((uint8_t)s[0]); }
BI(chr) {
    int c = AI(argc, argv, 0);
    char b[5];
    if (c < 0x80) { b[0] = (char)c; b[1] = 0; }
    else if (c < 0x800) { b[0] = (char)(0xC0 | (c >> 6)); b[1] = (char)(0x80 | (c & 63)); b[2] = 0; }
    else { b[0] = (char)(0xE0 | (c >> 12)); b[1] = (char)(0x80 | ((c >> 6) & 63)); b[2] = (char)(0x80 | (c & 63)); b[3] = 0; }
    return v_str(b);
}
BI(make_color_rgb) { R_REAL(AI(argc, argv, 0) | (AI(argc, argv, 1) << 8) | (AI(argc, argv, 2) << 16)); }
BI(make_colour_hsv) {
    double h = AR(argc, argv, 0) / 255.0 * 6, s = AR(argc, argv, 1) / 255.0, v = AR(argc, argv, 2) / 255.0;
    int i = (int)floor(h) % 6;
    double f = h - floor(h), p = v * (1 - s), q = v * (1 - f * s), t = v * (1 - (1 - f) * s), r, g, b;
    switch (i) {
    case 0: r = v; g = t; b = p; break; case 1: r = q; g = v; b = p; break;
    case 2: r = p; g = v; b = t; break; case 3: r = p; g = q; b = v; break;
    case 4: r = t; g = p; b = v; break; default: r = v; g = p; b = q;
    }
    R_REAL((int)(r * 255 + .5) | ((int)(g * 255 + .5) << 8) | ((int)(b * 255 + .5) << 16));
}
BI(color_get_red) { R_REAL(AI(argc, argv, 0) & 0xFF); }
BI(color_get_green) { R_REAL((AI(argc, argv, 0) >> 8) & 0xFF); }
BI(color_get_blue) { R_REAL((AI(argc, argv, 0) >> 16) & 0xFF); }

const BuiltinEntry bi_math_tab[] = {
    REG(floor), REG(ceil), REG(round), REG(abs), REG(sign), REG(frac), REG(sqrt), REG(sqr), REG(power),
    REG(sin), REG(cos), REG(arctan), REG(arctan2), REG(radtodeg), REG(degtorad), REG(min), REG(max),
    REG(clamp), REG(lerp), REG(median), REG(point_direction), REG(point_distance), REG(lengthdir_x),
    REG(lengthdir_y), REG(angle_difference), REG(point_in_rectangle), REG(rectangle_in_rectangle),
    REG(rectangle_in_triangle), REG(random), REG(random_range), REG(irandom), REG(irandom_range), REG(choose),
    REG(randomize), REG(random_set_seed), REG(real), REG(string), REG(int64), REG(bool), REG(ord), REG(chr),
    REG(make_color_rgb), REGN("make_colour_rgb", make_color_rgb), REG(make_colour_hsv),
    REGN("make_color_hsv", make_colour_hsv), REG(color_get_red), REG(color_get_green), REG(color_get_blue),
    { NULL, NULL }
};
