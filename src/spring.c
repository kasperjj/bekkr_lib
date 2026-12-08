/*
 * bk_spring — see include/bekkr/spring.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Lengths below are in samples at 44.1 kHz and are rescaled at init.
 * Param mappings (voiced at 44.1 kHz):
 *   decay   0..1 → loop gain 0 .. 0.85.
 *   damping 0..1 → feedback lowpass cutoff 8 kHz .. 800 Hz (log).
 *   chirp   0..1 → allpass coefficient 0 .. 0.7 per stage (at 0 each
 *           stage is a plain one-sample delay, so the spring is an echo).
 * Each channel's output is the raw delay-line read (before damping), so
 * the first arrival is undamped; the damping only darkens recirculations.
 */
#include <string.h>

#include "dsp_delay.h"
#include "bekkr/spring.h"

static const int k_dly_len[2] = { 4423, 4937 };
#define HP_HZ 100.0

static const bk_param_info k_params[BK_SPRING_NUM_PARAMS] = {
    { "decay", "Decay", "",
      "How long the spring keeps ringing.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.6f, 0, NULL },
    { "damping", "Damping", "",
      "Tone of the ring: 0 is bright and splashy, 1 is warm and dull.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.35f, 0, NULL },
    { "chirp", "Chirp", "",
      "How deeply transients boing as they spread: 0 is a plain echo, 1 a "
      "full drippy sproing.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.5f, 0, NULL },
    { "mix", "Mix", "",
      "Dry/wet balance: 0 is dry only, 1 is spring only.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.3f, 0, NULL },
};

size_t bk_spring_memory_size(float sample_rate) {
    if (!(sample_rate > 0.0f)) return 0;
    size_t total = 0;
    for (int c = 0; c < 2; c++)
        total += bk_align16((size_t)bk_scale_len(k_dly_len[c], sample_rate) * sizeof(float));
    return total;
}

/* A first-order allpass y = -g·x + x[n-1] + g·y[n-1] voiced at 44.1 kHz,
 * mapped to the coefficient with the same break frequency at
 * `sample_rate` (bilinear warping). Identity at 44.1 kHz. */
static double warp_allpass(double g, double sample_rate) {
    double w = atan((1.0 - g) / (1.0 + g)) * (BK_REF_RATE / sample_rate);
    if (w > 0.45 * BK_PI) w = 0.45 * BK_PI;  /* below Nyquist at low rates */
    double t = tan(w);
    return (1.0 - t) / (1.0 + t);
}

static void update_derived(bk_spring *s, int param) {
    const int all = param < 0;
    double sr = s->sample_rate;
    s->decay = (double)s->params[BK_SPRING_DECAY] * 0.85;
    if (all || param == BK_SPRING_CHIRP)
        s->chirp = warp_allpass((double)s->params[BK_SPRING_CHIRP] * 0.70, sr);
    if (all || param == BK_SPRING_DAMPING) {
        double cutoff = 8000.0 * pow(800.0 / 8000.0, (double)s->params[BK_SPRING_DAMPING]);
        s->damp_alpha = exp(-BK_TWO_PI * cutoff / sr);
    }
}

bk_status bk_spring_init(bk_spring *s, float sample_rate, void *memory, size_t memory_size) {
    if (!s || !(sample_rate > 0.0f) || !memory) return BK_ERR_ARGUMENT;
    if (memory_size < bk_spring_memory_size(sample_rate)) return BK_ERR_MEMORY_SIZE;
    memset(s, 0, sizeof(*s));
    s->sample_rate = sample_rate;

    bk_arena arena = { (unsigned char *)memory, memory_size };
    for (int c = 0; c < 2; c++) {
        int len = bk_scale_len(k_dly_len[c], sample_rate);
        dsp_line_init(&s->dly[c], (float *)bk_arena_take(&arena, (size_t)len * sizeof(float)),
                      len);
    }
    s->hp_alpha = exp(-BK_TWO_PI * HP_HZ / (double)sample_rate);

    for (int i = 0; i < BK_SPRING_NUM_PARAMS; i++) s->params[i] = k_params[i].def;
    update_derived(s, -1);
    bk_spring_reset(s);
    return BK_OK;
}

void bk_spring_reset(bk_spring *s) {
    for (int c = 0; c < 2; c++) {
        dsp_line_clear(&s->dly[c]);
        for (int i = 0; i < BK_SPRING_STAGES; i++) s->ap_x[c][i] = s->ap_y[c][i] = 0.0;
        s->damp[c] = 0.0;
        s->hp_x[c] = s->hp_y[c] = 0.0;
    }
}

void bk_spring_set_param(bk_spring *s, int param, float value) {
    if (param < 0 || param >= BK_SPRING_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == s->params[param]) return;
    s->params[param] = v;
    update_derived(s, param);
}

float bk_spring_get_param(const bk_spring *s, int param) {
    if (param < 0 || param >= BK_SPRING_NUM_PARAMS) return 0.0f;
    return s->params[param];
}

static double spring_channel(bk_spring *s, int c, double x) {
    /* One-pole highpass: y = α(y[n-1] + x - x[n-1]). */
    double hp = s->hp_alpha * (s->hp_y[c] + x - s->hp_x[c]);
    s->hp_x[c] = x;
    s->hp_y[c] = hp;
    x = hp;

    /* Dispersion: every stage is unity-gain but delays lows more than
     * highs, so a click smears into a falling chirp. */
    const double g = s->chirp;
    double *ax = s->ap_x[c], *ay = s->ap_y[c];
    for (int i = 0; i < BK_SPRING_STAGES; i++) {
        double y = -g * x + ax[i] + g * ay[i];
        ax[i] = x;
        ay[i] = y;
        x = y;
    }

    double read = dsp_line_front(&s->dly[c]);
    s->damp[c] = s->damp_alpha * s->damp[c] + (1.0 - s->damp_alpha) * read;
    dsp_line_push(&s->dly[c], x + s->damp[c] * s->decay);
    return read;
}

void bk_spring_tick(bk_spring *s, float *l, float *r) {
    double dry_l = (double)*l, dry_r = (double)*r;
    double out_l = spring_channel(s, 0, dry_l);
    double out_r = spring_channel(s, 1, dry_r);
    double mix = s->params[BK_SPRING_MIX];
    *l = (float)((1.0 - mix) * dry_l + mix * out_l);
    *r = (float)((1.0 - mix) * dry_r + mix * out_r);
}

void bk_spring_process(bk_spring *s, const float *in_l, const float *in_r,
                       float *out_l, float *out_r, int frames) {
    for (int i = 0; i < frames; i++) {
        float l = in_l[i], r = in_r[i];
        bk_spring_tick(s, &l, &r);
        out_l[i] = l;
        out_r[i] = r;
    }
}

/* ── Generic interface ────────────────────────────────────────────── */

static size_t g_memory_size(const bk_unit_class *cls, float sr) { (void)cls; return bk_spring_memory_size(sr); }
static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    return bk_spring_init((bk_spring *)u, sr, mem, size);
}
static void  g_reset(void *u) { bk_spring_reset((bk_spring *)u); }
static void  g_set(void *u, int p, float v) { bk_spring_set_param((bk_spring *)u, p, v); }
static float g_get(const void *u, int p) { return bk_spring_get_param((const bk_spring *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_spring_process((bk_spring *)u, in[0], in[1], out[0], out[1], n);
}

const bk_unit_class bk_spring_class = {
    .id = "spring",
    .name = "Spring Reverb",
    .category = "reverb",
    .description = "The boing and drip of a spring tank: transients chirp downward as "
        "they spread and the tail rings close and slightly metallic. Surf guitar, dub "
        "sends, electric-piano amp character.",
    .references = NULL,
    .num_inputs = 2,
    .num_outputs = 2,
    .num_params = BK_SPRING_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_spring),
    .memory_size = g_memory_size,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
