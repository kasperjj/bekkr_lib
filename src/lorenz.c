/*
 * bk_lorenz — see include/bekkr/lorenz.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * From the original lorenz: σ = 10, β = 8/3, chaos → ρ, an exponential
 * rate knob, three outputs. The original stepped with Euler once per
 * video frame (sub-stepped for stability), mapped chaos to ρ = 24 .. 36
 * — whose low end lies below the 24.74 threshold, where orbits can
 * spiral into a fixed point and stop — started next to the unstable
 * origin (a long near-silent spin-up), and scaled x / 40 + 0.5 etc.
 * with fixed constants and clamping. Here: RK4 per sample, ρ = 25 ..
 * 40, a seeded start on the attractor, rate in approximate swings per
 * second, and output scaling that follows ρ (the attractor grows with
 * it) so every output spans close to the full -1 .. 1.
 */
#include <string.h>

#include "internal.h"
#include "dsp_rng.h"
#include "bekkr/lorenz.h"

#define SIGMA 10.0
#define BETA  (8.0 / 3.0)
/* Model time per swing around a lobe (z oscillates about 1.3× per
 * unit of model time across the ρ range). */
#define TIME_PER_SWING 0.75

static const bk_param_info k_params[BK_LORENZ_NUM_PARAMS] = {
    { "rate", "Rate", "Hz",
      "Speed, roughly in swings around a lobe per second: 0.05 is a "
      "glacial drift, 0.3 a slow sway, 5 a nervous flutter.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.01f, 20.0f, 0.3f, 0, NULL },
    { "chaos", "Chaos", "",
      "How restless the motion is: low values circle each lobe many times "
      "before hopping, high values hop often and swing wider.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.5f, 0, NULL },
};

static void update_derived(bk_lorenz *l) {
    l->h = (double)l->params[BK_LORENZ_RATE] * TIME_PER_SWING / l->sample_rate;
    l->rho = 25.0 + 15.0 * (double)l->params[BK_LORENZ_CHAOS];
    /* The attractor's extent scales with c = sqrt(β (ρ − 1)) (the
     * off-origin fixed points sit at x = y = ±c, z = ρ − 1); measured
     * peaks are |x| ≈ 2.2 .. 2.4 c, |y| ≈ 2.9 .. 3.6 c, z ≈ 0.07 ..
     * 1.8 (ρ − 1). */
    double c = sqrt(BETA * (l->rho - 1.0));
    l->sx = 1.0 / (2.6 * c);
    l->sy = 1.0 / (3.9 * c);
    l->zc = 0.94 * (l->rho - 1.0);
    l->sz = 1.0 / (0.9 * (l->rho - 1.0));
}

static void deriv(double rho, double x, double y, double z,
                  double *dx, double *dy, double *dz) {
    *dx = SIGMA * (y - x);
    *dy = x * (rho - z) - y;
    *dz = x * y - BETA * z;
}

static void rk4(bk_lorenz *l, double h) {
    double x = l->x, y = l->y, z = l->z, r = l->rho;
    double k1x, k1y, k1z, k2x, k2y, k2z, k3x, k3y, k3z, k4x, k4y, k4z;
    deriv(r, x, y, z, &k1x, &k1y, &k1z);
    deriv(r, x + 0.5 * h * k1x, y + 0.5 * h * k1y, z + 0.5 * h * k1z, &k2x, &k2y, &k2z);
    deriv(r, x + 0.5 * h * k2x, y + 0.5 * h * k2y, z + 0.5 * h * k2z, &k3x, &k3y, &k3z);
    deriv(r, x + h * k3x, y + h * k3y, z + h * k3z, &k4x, &k4y, &k4z);
    l->x = x + h / 6.0 * (k1x + 2.0 * k2x + 2.0 * k3x + k4x);
    l->y = y + h / 6.0 * (k1y + 2.0 * k2y + 2.0 * k3y + k4y);
    l->z = z + h / 6.0 * (k1z + 2.0 * k2z + 2.0 * k3z + k4z);
}

bk_status bk_lorenz_init(bk_lorenz *l, float sample_rate) {
    if (!l || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(l, 0, sizeof(*l));
    l->sample_rate = sample_rate;
    for (int i = 0; i < BK_LORENZ_NUM_PARAMS; i++) l->params[i] = k_params[i].def;
    l->seed = dsp_rng_seed(0);
    update_derived(l);
    bk_lorenz_reset(l);
    return BK_OK;
}

void bk_lorenz_reset(bk_lorenz *l) {
    /* Seeded start near a lobe centre, then a silent run-in of 20 to
     * 40 model time units (2000 .. 4000 coarse steps) so the output
     * starts on the attractor at a seed-dependent place. */
    uint32_t rng = l->seed;
    double c = sqrt(BETA * (l->rho - 1.0));
    double side = (dsp_rng_u32(&rng) & 1u) ? 1.0 : -1.0;
    l->x = side * c + dsp_rng_bipolar(&rng);
    l->y = side * c + dsp_rng_bipolar(&rng);
    l->z = l->rho - 1.0 + dsp_rng_bipolar(&rng);
    int steps = 2000 + (int)(dsp_rng_unit(&rng) * 2000.0);
    for (int i = 0; i < steps; i++) rk4(l, 0.01);
}

void bk_lorenz_seed(bk_lorenz *l, uint32_t seed) {
    l->seed = dsp_rng_seed(seed);
}

void bk_lorenz_set_param(bk_lorenz *l, int param, float value) {
    if (param < 0 || param >= BK_LORENZ_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == l->params[param]) return;
    l->params[param] = v;
    update_derived(l);
}

float bk_lorenz_get_param(const bk_lorenz *l, int param) {
    if (param < 0 || param >= BK_LORENZ_NUM_PARAMS) return 0.0f;
    return l->params[param];
}

static float clamp1(double v) {
    return (float)(v > 1.0 ? 1.0 : (v < -1.0 ? -1.0 : v));
}

void bk_lorenz_tick(bk_lorenz *l, float out[BK_LORENZ_NUM_OUTPUTS]) {
    out[0] = clamp1(l->x * l->sx);
    out[1] = clamp1(l->y * l->sy);
    out[2] = clamp1((l->z - l->zc) * l->sz);
    rk4(l, l->h);
}

void bk_lorenz_process(bk_lorenz *l, float *x, float *y, float *z, int frames) {
    for (int i = 0; i < frames; i++) {
        float o[BK_LORENZ_NUM_OUTPUTS];
        bk_lorenz_tick(l, o);
        if (x) x[i] = o[0];
        if (y) y[i] = o[1];
        if (z) z[i] = o[2];
    }
}

/* ── Generic interface ────────────────────────────────────────────── */

static const bk_port_info k_outputs[BK_LORENZ_NUM_OUTPUTS] = {
    { "x", "X", "", "Swings between the two lobes (sign = which lobe), -1 .. 1.",
      BK_PORT_CONTROL, -1.0f, 1.0f },
    { "y", "Y", "", "A faster, more nervous relative of x, -1 .. 1.",
      BK_PORT_CONTROL, -1.0f, 1.0f },
    { "z", "Z", "", "Pulses once per swing, growing before each lobe hop, -1 .. 1.",
      BK_PORT_CONTROL, -1.0f, 1.0f },
};

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_lorenz_init((bk_lorenz *)u, sr);
}
static void  g_reset(void *u) { bk_lorenz_reset((bk_lorenz *)u); }
static void  g_set(void *u, int p, float v) { bk_lorenz_set_param((bk_lorenz *)u, p, v); }
static float g_get(const void *u, int p) { return bk_lorenz_get_param((const bk_lorenz *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    (void)in;
    bk_lorenz_process((bk_lorenz *)u, out[0], out[1], out[2], n);
}
static void  g_seed(void *u, uint32_t s) { bk_lorenz_seed((bk_lorenz *)u, s); }

const bk_unit_class bk_lorenz_class = {
    .id = "lorenz",
    .name = "Lorenz Attractor",
    .category = "control",
    .description = "Deterministic chaos as modulation: the Lorenz system's x, y and z "
        "orbit two lobes and hop between them unpredictably, smooth and never "
        "repeating. Three related outputs for one gesture across several params; "
        "rate from glacial to fluttering, chaos from calm to restless.",
    .references = "E. N. Lorenz, \"Deterministic nonperiodic flow\", Journal of the "
        "Atmospheric Sciences 20(2), 1963.",
    .num_inputs = 0,
    .num_outputs = BK_LORENZ_NUM_OUTPUTS,
    .outputs = k_outputs,
    .num_params = BK_LORENZ_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_lorenz),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .seed = g_seed,
};
