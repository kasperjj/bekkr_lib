/*
 * bk_rumble — see include/bekkr/rumble.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Comb lengths are in samples at 44.1 kHz and are rescaled at init.
 * Param mappings:
 *   decay  s, used directly: each comb's gain is 0.001^(len / (decay·sr)).
 *   tone   Hz, used directly (the original 0..100 knob swept 40..350 Hz
 *          log; its default 30 is 76.68 Hz).
 *   drive  0..1 → tanh drive 1 .. 4. The loop uses tanh(fb·x·d)/d, so the
 *          small-signal gain stays at fb and drive only shapes how hard
 *          loud tails bend.
 *   duck   0..1 → duck depth (gain = 1 − duck · env^curve).
 *   duck_shape 0..1 → release 0.15 · 10^shape s, curve exponent
 *          1 − 0.7·shape.
 * The DC blocker is a one-pole highpass with pole 0.997 at 44.1 kHz,
 * rescaled to the same corner at other rates.
 */
#include <string.h>

#include "dsp_delay.h"
#include "bekkr/rumble.h"

static const int k_comb_len[BK_RUMBLE_COMBS] = { 1693, 2017, 2399, 2837 };
#define HP_POLE_REF 0.997
#define ATTACK_S    0.002

static const bk_param_info k_params[BK_RUMBLE_NUM_PARAMS] = {
    { "decay", "Decay", "s",
      "Length of the sub tail (time to fall 60 dB).",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.5f, 10.0f, 6.2f, 0, NULL },
    { "tone", "Tone", "Hz",
      "Lowpass inside the combs: low values keep the tail a pure sub "
      "rumble, higher values let more growl through.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 40.0f, 350.0f, 76.6765f, 0, NULL },
    { "drive", "Drive", "",
      "Saturation inside the loop: loud tails compress and thicken "
      "instead of booming.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.25f, 0, NULL },
    { "duck", "Duck", "",
      "How far the tail ducks under each hit on the input. 0 leaves the "
      "rumble steady, 1 clears it completely for the kick.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.7f, 0, NULL },
    { "duck_shape", "Duck Shape", "",
      "How the tail recovers after a hit: 0 snaps back to a steady plateau, "
      "1 breathes back slowly and climbs into the next kick.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.3f, 0, NULL },
    { "mix", "Mix", "",
      "Dry/wet balance: 0 is dry only, 1 is rumble only.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.35f, 0, NULL },
};

size_t bk_rumble_memory_size(float sample_rate) {
    if (!(sample_rate > 0.0f)) return 0;
    size_t total = 0;
    for (int i = 0; i < BK_RUMBLE_COMBS; i++)
        total += bk_align16((size_t)bk_scale_len(k_comb_len[i], sample_rate) * sizeof(float));
    return total;
}

static void update_derived(bk_rumble *rb, int param) {
    const int all = param < 0;
    double sr = rb->sample_rate;
    if (all || param == BK_RUMBLE_DECAY) {
        double decay_s = rb->params[BK_RUMBLE_DECAY];
        for (int i = 0; i < BK_RUMBLE_COMBS; i++)
            rb->fb[i] = pow(0.001, (double)rb->comb[i].len / (decay_s * sr));
    }
    if (all || param == BK_RUMBLE_TONE)
        rb->lp_coef = bk_onepole_hz(rb->params[BK_RUMBLE_TONE], sr);
    rb->drive = 1.0 + (double)rb->params[BK_RUMBLE_DRIVE] * 3.0;
    if (all || param == BK_RUMBLE_DUCK_SHAPE) {
        double shape = rb->params[BK_RUMBLE_DUCK_SHAPE];
        rb->rel_coef = bk_onepole_tau(0.15 * pow(10.0, shape), sr);
        rb->curve_exp = 1.0 - shape * 0.7;
    }
}

bk_status bk_rumble_init(bk_rumble *rb, float sample_rate, void *memory, size_t memory_size) {
    if (!rb || !(sample_rate > 0.0f) || !memory) return BK_ERR_ARGUMENT;
    if (memory_size < bk_rumble_memory_size(sample_rate)) return BK_ERR_MEMORY_SIZE;
    memset(rb, 0, sizeof(*rb));
    rb->sample_rate = sample_rate;

    bk_arena arena = { (unsigned char *)memory, memory_size };
    for (int i = 0; i < BK_RUMBLE_COMBS; i++) {
        int len = bk_scale_len(k_comb_len[i], sample_rate);
        dsp_line_init(&rb->comb[i], (float *)bk_arena_take(&arena, (size_t)len * sizeof(float)),
                      len);
    }
    rb->hp_pole = pow(HP_POLE_REF, BK_REF_RATE / (double)sample_rate);
    rb->att_coef = bk_onepole_tau(ATTACK_S, sample_rate);

    for (int i = 0; i < BK_RUMBLE_NUM_PARAMS; i++) rb->params[i] = k_params[i].def;
    update_derived(rb, -1);
    bk_rumble_reset(rb);
    return BK_OK;
}

void bk_rumble_reset(bk_rumble *rb) {
    for (int i = 0; i < BK_RUMBLE_COMBS; i++) {
        dsp_line_clear(&rb->comb[i]);
        rb->lp[i] = 0.0;
    }
    rb->hp_x = rb->hp_y = 0.0;
    rb->env = 0.0;
}

void bk_rumble_set_param(bk_rumble *rb, int param, float value) {
    if (param < 0 || param >= BK_RUMBLE_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == rb->params[param]) return;
    rb->params[param] = v;
    update_derived(rb, param);
}

float bk_rumble_get_param(const bk_rumble *rb, int param) {
    if (param < 0 || param >= BK_RUMBLE_NUM_PARAMS) return 0.0f;
    return rb->params[param];
}

float bk_rumble_tick(bk_rumble *rb, float input) {
    double in = (double)input;
    const double drive = rb->drive;

    double sum = 0.0;
    for (int i = 0; i < BK_RUMBLE_COMBS; i++) {
        double delayed = dsp_line_front(&rb->comb[i]);
        rb->lp[i] += rb->lp_coef * (delayed - rb->lp[i]);
        double fbv = tanh(rb->lp[i] * rb->fb[i] * drive) / drive;
        dsp_line_push(&rb->comb[i], in + fbv);
        sum += rb->lp[i];
    }
    double wet = sum / (double)BK_RUMBLE_COMBS;

    /* DC blocker. */
    double hp = rb->hp_pole * (rb->hp_y + wet - rb->hp_x);
    rb->hp_x = wet;
    rb->hp_y = hp;

    /* Self-sidechain: duck the wet by the input's envelope. */
    double mag = fabs(in);
    if (mag > rb->env) rb->env += rb->att_coef * (mag - rb->env);
    else               rb->env += rb->rel_coef * (mag - rb->env);
    double duck_g = 1.0 - (double)rb->params[BK_RUMBLE_DUCK] * pow(rb->env, rb->curve_exp);
    if (duck_g < 0.0) duck_g = 0.0;
    /* Squared duck gain plus fixed 2× makeup, as voiced. */
    double wet_out = hp * duck_g * duck_g * 2.0;

    double mix = rb->params[BK_RUMBLE_MIX];
    return (float)(in * (1.0 - mix) + wet_out * mix);
}

void bk_rumble_process(bk_rumble *rb, const float *in, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_rumble_tick(rb, in[i]);
}

/* ── Generic interface ────────────────────────────────────────────── */

static size_t g_memory_size(const bk_unit_class *cls, float sr) { (void)cls; return bk_rumble_memory_size(sr); }
static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    return bk_rumble_init((bk_rumble *)u, sr, mem, size);
}
static void  g_reset(void *u) { bk_rumble_reset((bk_rumble *)u); }
static void  g_set(void *u, int p, float v) { bk_rumble_set_param((bk_rumble *)u, p, v); }
static float g_get(const void *u, int p) { return bk_rumble_get_param((const bk_rumble *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_rumble_process((bk_rumble *)u, in[0], out[0], n);
}

const bk_unit_class bk_rumble_class = {
    .id = "rumble",
    .name = "Rumble",
    .category = "reverb",
    .description = "Techno sub-bass tail between kicks: dark, saturated comb reverb "
        "that ducks under each hit on its input and swells back in behind it. Put it "
        "on the kick.",
    .references = "M. R. Schroeder, \"Natural Sounding Artificial Reverberation\", "
        "J. Audio Eng. Soc. 10(3), 1962.",
    .num_inputs = 1,
    .num_outputs = 1,
    .num_params = BK_RUMBLE_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_rumble),
    .memory_size = g_memory_size,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
