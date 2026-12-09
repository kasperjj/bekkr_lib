/*
 * bk_noise_walk — see include/bekkr/noise_walk.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * From the original field: 2D improved noise (Perlin's 2002 permutation
 * and quintic fade, eight gradients) sampled at x / y params spanning
 * 8 cells, output (n + 0.7) / 1.4 clamped to 0 .. 1. That source only
 * moved when something else modulated x / y; here the read point also
 * travels on its own (speed, angle), octaves can be layered (detail),
 * seeds pick the start place, a second decorrelated output is added,
 * and the output is bipolar. Instead of a hard clamp at ±0.7, a tanh
 * curve scaled to reach exactly ±1 at the noise's extremes keeps the
 * whole range in use without flat tops.
 */
#include <string.h>

#include "internal.h"
#include "dsp_rng.h"
#include "bekkr/noise_walk.h"

#define FIELD_PERIOD 256.0
#define SPAN_CELLS   8.0
#define SHAPE_K      1.6     /* tanh gain: rms ≈ 0.27 → ≈ 0.45 */

static const unsigned char k_perm[256] = {
    151,160,137,91,90,15,131,13,201,95,96,53,194,233,7,225,140,36,103,30,69,142,
    8,99,37,240,21,10,23,190,6,148,247,120,234,75,0,26,197,62,94,252,219,203,117,
    35,11,32,57,177,33,88,237,149,56,87,174,20,125,136,171,168,68,175,74,165,71,
    134,139,48,27,166,77,146,158,231,83,111,229,122,60,211,133,230,220,105,92,41,
    55,46,245,40,244,102,143,54,65,25,63,161,1,216,80,73,209,76,132,187,208,89,
    18,169,200,196,135,130,116,188,159,86,164,100,109,198,173,186,3,64,52,217,
    226,250,124,123,5,202,38,147,118,126,255,82,85,212,207,206,59,227,47,16,58,
    17,182,189,28,42,223,183,170,213,119,248,152,2,44,154,163,70,221,153,101,
    155,167,43,172,9,129,22,39,253,19,98,108,110,79,113,224,232,178,185,112,104,
    218,246,97,228,251,34,242,193,238,210,144,12,191,179,162,241,81,51,145,235,
    249,14,239,107,49,192,214,31,181,199,106,157,184,84,204,176,115,121,50,45,
    127,4,150,254,138,236,205,93,222,114,67,29,24,72,243,141,128,195,78,66,215,
    61,156,180
};

static inline int perm(int i) { return k_perm[i & 255]; }

static inline double fade(double t) { return t * t * t * (t * (t * 6.0 - 15.0) + 10.0); }

static inline double grad(int hash, double x, double y) {
    switch (hash & 7) {
    case 0: return  x + y;
    case 1: return -x + y;
    case 2: return  x - y;
    case 3: return -x - y;
    case 4: return  x;
    case 5: return -x;
    case 6: return  y;
    default: return -y;
    }
}

/* Improved noise, 2D slice; range -1 .. 1 (rms ≈ 0.27). */
static double noise2(double x, double y) {
    double fx = floor(x), fy = floor(y);
    int xi = (int)fx & 255, yi = (int)fy & 255;
    double xf = x - fx, yf = y - fy;
    double u = fade(xf), v = fade(yf);
    int a = perm(xi) + yi, b = perm(xi + 1) + yi;
    double x1 = grad(perm(a), xf, yf);
    double x2 = grad(perm(b), xf - 1.0, yf);
    double x3 = grad(perm(a + 1), xf, yf - 1.0);
    double x4 = grad(perm(b + 1), xf - 1.0, yf - 1.0);
    double y1 = x1 + u * (x2 - x1);
    double y2 = x3 + u * (x4 - x3);
    return y1 + v * (y2 - y1);
}

static const bk_param_info k_params[BK_NOISE_WALK_NUM_PARAMS] = {
    { "speed", "Speed", "cells/s",
      "How fast the point travels across the terrain. One cell is about "
      "one hill: 0.05 drifts over tens of seconds, 2 wobbles, 0 stands "
      "still (then only x / y move it).",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.0f, 20.0f, 0.3f, 0, NULL },
    { "angle", "Angle", "deg",
      "Direction of travel. Changing it turns the path onto new ground.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 360.0f, 30.0f, 0, NULL },
    { "x", "X", "",
      "Offset across an 8-cell stretch of the terrain. Modulate it to walk "
      "the field by hand.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.5f, 0, NULL },
    { "y", "Y", "",
      "Offset along the other axis, like x.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.5f, 0, NULL },
    { "detail", "Detail", "",
      "Octaves of terrain: 1 is smooth rolling hills, 4 adds ever finer "
      "bumps for a restless, rougher path.",
      BK_PARAM_INT, BK_CURVE_LINEAR, 1.0f, 4.0f, 1.0f, 0, NULL },
};

static void update_derived(bk_noise_walk *w) {
    double step = (double)w->params[BK_NOISE_WALK_SPEED] / w->sample_rate;
    double a = (double)w->params[BK_NOISE_WALK_ANGLE] * (BK_PI / 180.0);
    w->dx = step * cos(a);
    w->dy = step * sin(a);
}

bk_status bk_noise_walk_init(bk_noise_walk *w, float sample_rate) {
    if (!w || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(w, 0, sizeof(*w));
    w->sample_rate = sample_rate;
    for (int i = 0; i < BK_NOISE_WALK_NUM_PARAMS; i++) w->params[i] = k_params[i].def;
    w->seed = dsp_rng_seed(0);
    update_derived(w);
    bk_noise_walk_reset(w);
    return BK_OK;
}

void bk_noise_walk_reset(bk_noise_walk *w) {
    uint32_t rng = w->seed;
    w->ox = dsp_rng_unit(&rng) * FIELD_PERIOD;
    w->oy = dsp_rng_unit(&rng) * FIELD_PERIOD;
    w->px = 0.0;
    w->py = 0.0;
}

void bk_noise_walk_seed(bk_noise_walk *w, uint32_t seed) {
    w->seed = dsp_rng_seed(seed);
}

void bk_noise_walk_set_param(bk_noise_walk *w, int param, float value) {
    if (param < 0 || param >= BK_NOISE_WALK_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == w->params[param]) return;
    w->params[param] = v;
    update_derived(w);
}

float bk_noise_walk_get_param(const bk_noise_walk *w, int param) {
    if (param < 0 || param >= BK_NOISE_WALK_NUM_PARAMS) return 0.0f;
    return w->params[param];
}

/* Layered noise at (x, y), shaped to -1 .. 1. */
static double terrain(double x, double y, int octaves) {
    double sum = 0.0, amp = 1.0, norm = 0.0, f = 1.0;
    for (int o = 0; o < octaves; o++) {
        sum += amp * noise2(x * f, y * f);
        norm += amp;
        amp *= 0.5;
        f *= 2.0;
    }
    return tanh(SHAPE_K * sum / norm) / tanh(SHAPE_K);
}

float bk_noise_walk_tick(bk_noise_walk *w, float *second) {
    int octaves = (int)w->params[BK_NOISE_WALK_DETAIL];
    double x = w->ox + w->px + SPAN_CELLS * (double)w->params[BK_NOISE_WALK_X];
    double y = w->oy + w->py + SPAN_CELLS * (double)w->params[BK_NOISE_WALK_Y];
    double a = terrain(x, y, octaves);
    if (second) *second = (float)terrain(x + 101.37, y + 57.71, octaves);

    /* The field repeats every 256 cells at every octave, so wrapping
     * keeps the position precise forever without a seam. */
    w->px += w->dx;
    w->py += w->dy;
    if (w->px >= FIELD_PERIOD || w->px < 0.0) w->px -= FIELD_PERIOD * floor(w->px / FIELD_PERIOD);
    if (w->py >= FIELD_PERIOD || w->py < 0.0) w->py -= FIELD_PERIOD * floor(w->py / FIELD_PERIOD);
    return (float)a;
}

void bk_noise_walk_process(bk_noise_walk *w, float *out, float *second, int frames) {
    for (int i = 0; i < frames; i++) {
        float s;
        out[i] = bk_noise_walk_tick(w, &s);
        if (second) second[i] = s;
    }
}

/* ── Generic interface ────────────────────────────────────────────── */

static const bk_port_info k_outputs[2] = {
    { "out", "Out", "", "Terrain height under the walking point, -1 .. 1.",
      BK_PORT_CONTROL, -1.0f, 1.0f },
    { "second", "Second", "",
      "The terrain at a distant spot on a parallel path, -1 .. 1: same "
      "character, independent motion.", BK_PORT_CONTROL, -1.0f, 1.0f },
};

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_noise_walk_init((bk_noise_walk *)u, sr);
}
static void  g_reset(void *u) { bk_noise_walk_reset((bk_noise_walk *)u); }
static void  g_set(void *u, int p, float v) { bk_noise_walk_set_param((bk_noise_walk *)u, p, v); }
static float g_get(const void *u, int p) { return bk_noise_walk_get_param((const bk_noise_walk *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    (void)in;
    bk_noise_walk_process((bk_noise_walk *)u, out[0], out[1], n);
}
static void  g_seed(void *u, uint32_t s) { bk_noise_walk_seed((bk_noise_walk *)u, s); }

const bk_unit_class bk_noise_walk_class = {
    .id = "noise_walk",
    .name = "Noise Walk",
    .category = "control",
    .description = "Smooth, never-repeating modulation from a point travelling across a "
        "2D gradient-noise terrain: more coherent than random steps, less regular "
        "than an LFO. Speed, direction and octaves of detail; x / y offsets to "
        "steer the walk from other sources; a second decorrelated output.",
    .references = "K. Perlin, \"Improving noise\", ACM Transactions on Graphics 21(3) "
        "(Proc. SIGGRAPH 2002), 2002.",
    .num_inputs = 0,
    .num_outputs = 2,
    .outputs = k_outputs,
    .num_params = BK_NOISE_WALK_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_noise_walk),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .seed = g_seed,
};
