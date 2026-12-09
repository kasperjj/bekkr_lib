/*
 * bk_bus_drive — see include/bekkr/bus_drive.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original 0..100 amount knob: gain 1 + k/100·5
 * (1× .. 6×), here in dB; the default 30 → 2.5× → 7.96 dB. Mix 0..100 →
 * 0..1.
 */
#include <string.h>

#include "internal.h"
#include "dsp_saturate.h"
#include "bekkr/bus_drive.h"

static const bk_param_info k_params[BK_BUS_DRIVE_NUM_PARAMS] = {
    { "drive", "Drive", "dB",
      "Saturation amount, from gentle thickening to aggressive grit. Adds "
      "harmonics and squashes peaks without raising the level of quiet "
      "material.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 15.563f, 7.9588f, 0, NULL },
    { "mix", "Mix", "",
      "Dry/wet balance: lower values tuck the grit under the clean mix.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 1.0f, 0, NULL },
};

static void update_derived(bk_bus_drive *d) {
    d->drive = pow(10.0, (double)d->params[BK_BUS_DRIVE_DRIVE] / 20.0);
}

bk_status bk_bus_drive_init(bk_bus_drive *d, float sample_rate) {
    if (!d || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(d, 0, sizeof(*d));
    d->sample_rate = sample_rate;
    dsp_os_tanh_coef(d->lp, sample_rate);
    for (int i = 0; i < BK_BUS_DRIVE_NUM_PARAMS; i++) d->params[i] = k_params[i].def;
    update_derived(d);
    return BK_OK;
}

void bk_bus_drive_reset(bk_bus_drive *d) {
    memset(d->os_hist, 0, sizeof(d->os_hist));
    memset(d->os_lp, 0, sizeof(d->os_lp));
    memset(d->dry_z, 0, sizeof(d->dry_z));
}

void bk_bus_drive_set_param(bk_bus_drive *d, int param, float value) {
    if (param < 0 || param >= BK_BUS_DRIVE_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == d->params[param]) return;
    d->params[param] = v;
    update_derived(d);
}

float bk_bus_drive_get_param(const bk_bus_drive *d, int param) {
    if (param < 0 || param >= BK_BUS_DRIVE_NUM_PARAMS) return 0.0f;
    return d->params[param];
}

void bk_bus_drive_tick(bk_bus_drive *d, float *l, float *r) {
    double g = d->drive;
    double inorm = 1.0 / g;   /* small-signal unity */
    double mix = (double)d->params[BK_BUS_DRIVE_MIX];
    double in[2] = { (double)*l, (double)*r };
    for (int ch = 0; ch < 2; ch++) {
        double wet = dsp_os_tanh(d->lp, d->os_hist[ch], d->os_lp[ch],
                                in[ch], g, 0.0, 0.0, inorm);
        /* Dry delayed by the oversampler's one sample. */
        double dry = d->dry_z[ch];
        d->dry_z[ch] = in[ch];
        double outv = dry * (1.0 - mix) + wet * mix;
        if (ch) *r = (float)outv; else *l = (float)outv;
    }
}

void bk_bus_drive_process(bk_bus_drive *d, const float *in_l, const float *in_r,
                          float *out_l, float *out_r, int frames) {
    for (int i = 0; i < frames; i++) {
        float l = in_l[i], r = in_r[i];
        bk_bus_drive_tick(d, &l, &r);
        out_l[i] = l;
        out_r[i] = r;
    }
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_bus_drive_init((bk_bus_drive *)u, sr);
}
static void  g_reset(void *u) { bk_bus_drive_reset((bk_bus_drive *)u); }
static void  g_set(void *u, int p, float v) { bk_bus_drive_set_param((bk_bus_drive *)u, p, v); }
static float g_get(const void *u, int p) { return bk_bus_drive_get_param((const bk_bus_drive *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_bus_drive_process((bk_bus_drive *)u, in[0], in[1], out[0], out[1], n);
}

const bk_unit_class bk_bus_drive_class = {
    .id = "bus_drive",
    .name = "Bus Drive",
    .category = "distortion",
    .description = "Stereo saturation for a full mix: harmonic weight and warmth from "
        "gentle thickening to grit. Adds character, not volume; mix blends in "
        "parallel.",
    .references = NULL,
    .num_inputs = 2,
    .num_outputs = 2,
    .num_params = BK_BUS_DRIVE_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_bus_drive),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
