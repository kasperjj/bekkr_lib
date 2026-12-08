/*
 * bk_stereo_width — see include/bekkr/stereo_width.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Original integer UI ranges: width 0..200 → 0..2; bass mono, air, mix
 * 0..100 → 0..1.
 *
 * Quirk kept: mono bass sets both the lowpass cutoff (amount × 250 Hz)
 * and how much of it is subtracted, and at 0 the lowpass is frozen
 * rather than cleared, so its old state returns when it is raised again.
 */
#include <string.h>

#include "internal.h"
#include "bekkr/stereo_width.h"

static const bk_param_info k_params[BK_STEREO_WIDTH_NUM_PARAMS] = {
    { "width", "Width", "",
      "Stereo width: 0 is mono, 1 leaves the image unchanged, 2 is twice "
      "as wide.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 2.0f, 1.0f, 0, NULL },
    { "bass_mono", "Mono Bass", "",
      "Folds low-frequency stereo into the middle. At 1, side content "
      "below about 250 Hz is mono: a tight low end that survives phones "
      "and club systems.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
    { "air", "Air", "",
      "Boosts the stereo content above about 5 kHz, for sparkle and "
      "openness without widening the body of the mix.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
    { "mix", "Mix", "",
      "Dry/processed balance.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 1.0f, 0, NULL },
};

static void update_derived(bk_stereo_width *w) {
    double cutoff = (double)w->params[BK_STEREO_WIDTH_BASS_MONO] * 250.0;
    w->bass_alpha = (cutoff > 0.5) ? exp(-BK_TWO_PI * cutoff / w->sample_rate) : 1.0;
}

bk_status bk_stereo_width_init(bk_stereo_width *w, float sample_rate) {
    if (!w || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(w, 0, sizeof(*w));
    w->sample_rate = sample_rate;
    w->air_alpha = exp(-BK_TWO_PI * 5000.0 / w->sample_rate);
    for (int i = 0; i < BK_STEREO_WIDTH_NUM_PARAMS; i++) w->params[i] = k_params[i].def;
    update_derived(w);
    return BK_OK;
}

void bk_stereo_width_reset(bk_stereo_width *w) {
    w->side_lp = 0.0;
    w->hp_x = w->hp_y = 0.0;
}

void bk_stereo_width_set_param(bk_stereo_width *w, int param, float value) {
    if (param < 0 || param >= BK_STEREO_WIDTH_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == w->params[param]) return;
    w->params[param] = v;
    update_derived(w);
}

float bk_stereo_width_get_param(const bk_stereo_width *w, int param) {
    if (param < 0 || param >= BK_STEREO_WIDTH_NUM_PARAMS) return 0.0f;
    return w->params[param];
}

void bk_stereo_width_tick(bk_stereo_width *w, float *l, float *r) {
    double dry_l = *l, dry_r = *r;
    double mid = (dry_l + dry_r) * 0.5;
    double side = (dry_l - dry_r) * 0.5;

    /* Mono bass: subtract a lowpass of the side. */
    double bass = w->params[BK_STEREO_WIDTH_BASS_MONO];
    w->side_lp = w->bass_alpha * w->side_lp + (1.0 - w->bass_alpha) * side;
    side -= bass * w->side_lp;

    /* Air: add a highpass of the side. */
    double hp = w->air_alpha * (w->hp_y + side - w->hp_x);
    w->hp_x = side;
    w->hp_y = hp;
    side += (double)w->params[BK_STEREO_WIDTH_AIR] * 1.5 * hp;

    side *= (double)w->params[BK_STEREO_WIDTH_WIDTH];

    double mix = w->params[BK_STEREO_WIDTH_MIX];
    *l = (float)(dry_l * (1.0 - mix) + (mid + side) * mix);
    *r = (float)(dry_r * (1.0 - mix) + (mid - side) * mix);
}

void bk_stereo_width_process(bk_stereo_width *w, const float *in_l, const float *in_r,
                             float *out_l, float *out_r, int frames) {
    for (int i = 0; i < frames; i++) {
        float l = in_l[i], r = in_r[i];
        bk_stereo_width_tick(w, &l, &r);
        out_l[i] = l;
        out_r[i] = r;
    }
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    (void)mem; (void)size;
    return bk_stereo_width_init((bk_stereo_width *)u, sr);
}
static void  g_reset(void *u) { bk_stereo_width_reset((bk_stereo_width *)u); }
static void  g_set(void *u, int p, float v) { bk_stereo_width_set_param((bk_stereo_width *)u, p, v); }
static float g_get(const void *u, int p) {
    return bk_stereo_width_get_param((const bk_stereo_width *)u, p);
}
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_stereo_width_process((bk_stereo_width *)u, in[0], in[1], out[0], out[1], n);
}

const bk_unit_class bk_stereo_width_class = {
    .id = "stereo_width",
    .name = "Stereo Width",
    .category = "stereo",
    .description = "Mid/side width control from mono to double-wide, with mono bass "
        "for a tight low end and air for sparkly high-frequency width.",
    .references = NULL,
    .num_inputs = 2,
    .num_outputs = 2,
    .num_params = BK_STEREO_WIDTH_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_stereo_width),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
