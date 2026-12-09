/*
 * bk_granular_freeze — see include/bekkr/granular_freeze.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original 0..100 controls: amount, scatter and
 * mix are the old value / 100. The original pitch counted scale degrees
 * of the current key's mode (±14 = ±2 octaves); here it is plain
 * semitones (±24). The freeze was driven by MIDI notes; here by
 * note_on / note_off.
 */
#include <string.h>

#include "granular_common.h"
#include "dsp_rng.h"
#include "bekkr/granular_freeze.h"

#define BUF_LEN_REF 88200.0   /* 2 s at 44.1 kHz */
#define CAPTURE_REF 44100.0   /* 1 s capture window */

static const bk_param_info k_params[BK_GRANULAR_FREEZE_NUM_PARAMS] = {
    { "amount", "Amount", "",
      "Grain size and density together: 0 is short (30 ms), sparse "
      "grains; 1 is long (250 ms), heavily overlapping grains for a "
      "smooth sustain.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.5f, 0, NULL },
    { "scatter", "Scatter", "",
      "How far grain start points spread across the captured second: 0 "
      "is a locked loop from one spot, 1 a chaotic cloud of the whole "
      "slice.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.6f, 0, NULL },
    { "pitch", "Pitch", "st",
      "Transposition of the frozen grains in semitones.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -24.0f, 24.0f, 0.0f, 0, NULL },
    { "mix", "Mix", "",
      "Dry/wet balance while frozen: 0 is dry only, 1 is the frozen "
      "cloud only. When not frozen the input passes through untouched.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.8f, 0, NULL },
};

static void update_derived(bk_granular_freeze *f, int param) {
    const int all = param < 0;
    double sr = f->sample_rate;
    if (all || param == BK_GRANULAR_FREEZE_PITCH)
        f->base_ratio = pow(2.0, (double)f->params[BK_GRANULAR_FREEZE_PITCH] / 12.0);
    if (param == BK_GRANULAR_FREEZE_PITCH) return;

    double amt = (double)f->params[BK_GRANULAR_FREEZE_AMOUNT];
    int size = (int)((30.0 + 220.0 * amt) * 0.001 * sr);
    if (size < 64) size = 64;
    if (size >= f->buf_len / 2) size = f->buf_len / 2;
    f->size_samples = size;
    f->density = 2.0 + 6.0 * amt;
    int spawn = (int)((double)size / f->density);
    if (spawn < 16) spawn = 16;
    f->spawn_interval = spawn;

    /* Capture window: read back up to 1 s before the freeze point. */
    int max_back = bk_scale_len(CAPTURE_REF, sr);
    int min_back = size;
    if (max_back >= f->buf_len) max_back = f->buf_len - 1;
    if (min_back > max_back) min_back = max_back;
    f->max_back = max_back;
    f->min_back = min_back;
    f->center_back = (max_back + min_back) / 2;
    int half_range = (max_back - min_back) / 2;
    f->spread = (int)((double)f->params[BK_GRANULAR_FREEZE_SCATTER] * (double)half_range);
}

size_t bk_granular_freeze_memory_size(float sample_rate) {
    if (!(sample_rate > 0.0f)) return 0;
    return (size_t)bk_scale_len(BUF_LEN_REF, sample_rate) * sizeof(float);
}

bk_status bk_granular_freeze_init(bk_granular_freeze *f, float sample_rate, void *memory,
                                  size_t memory_size) {
    if (!f || !(sample_rate > 0.0f) || !memory) return BK_ERR_ARGUMENT;
    if (memory_size < bk_granular_freeze_memory_size(sample_rate)) return BK_ERR_MEMORY_SIZE;
    memset(f, 0, sizeof(*f));
    f->sample_rate = sample_rate;
    f->buf = (float *)memory;
    f->buf_len = bk_scale_len(BUF_LEN_REF, sample_rate);
    for (int i = 0; i < BK_GRANULAR_FREEZE_NUM_PARAMS; i++) f->params[i] = k_params[i].def;
    update_derived(f, -1);
    bk_granular_freeze_reset(f);
    return BK_OK;
}

void bk_granular_freeze_reset(bk_granular_freeze *f) {
    memset(f->buf, 0, (size_t)f->buf_len * sizeof(float));
    memset(f->grains, 0, sizeof(f->grains));
    f->write = 0;
    f->clock = 0;
    f->frozen = 0;
    f->capture_pos = 0;
    f->held_notes = 0;
    f->rng = dsp_rng_seed(f->seed);
}

void bk_granular_freeze_seed(bk_granular_freeze *f, uint32_t seed) {
    f->seed = seed;
    f->rng = dsp_rng_seed(seed);
}

void bk_granular_freeze_set_param(bk_granular_freeze *f, int param, float value) {
    if (param < 0 || param >= BK_GRANULAR_FREEZE_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == f->params[param]) return;
    f->params[param] = v;
    update_derived(f, param);
}

float bk_granular_freeze_get_param(const bk_granular_freeze *f, int param) {
    if (param < 0 || param >= BK_GRANULAR_FREEZE_NUM_PARAMS) return 0.0f;
    return f->params[param];
}

/* Freeze and push `freq` onto the held-note stack (-1: anonymous). */
static void freeze_on(bk_granular_freeze *f, float freq) {
    f->frozen = 1;
    f->capture_pos = f->write;
    if (f->held_notes == BK_GRANULAR_FREEZE_MAX_NOTES) {   /* drop the oldest */
        for (int i = 1; i < BK_GRANULAR_FREEZE_MAX_NOTES; i++) f->notes[i - 1] = f->notes[i];
        f->held_notes--;
    }
    f->notes[f->held_notes++] = freq;
    /* Clean retrigger. */
    for (int g = 0; g < BK_GRANULAR_NUM_GRAINS; g++) f->grains[g].active = 0;
    f->clock = 0;
}

/* Remove held entry `i`; unfreeze when none are left. */
static void freeze_off(bk_granular_freeze *f, int i) {
    for (int k = i + 1; k < f->held_notes; k++) f->notes[k - 1] = f->notes[k];
    f->held_notes--;
    if (f->held_notes <= 0) {
        f->held_notes = 0;
        f->frozen = 0;
    }
}

void bk_granular_freeze_note_on(bk_granular_freeze *f) { freeze_on(f, -1.0f); }

void bk_granular_freeze_note_off(bk_granular_freeze *f) {
    if (f->held_notes > 0) freeze_off(f, f->held_notes - 1);
    else f->frozen = 0;
}

int bk_granular_freeze_is_frozen(const bk_granular_freeze *f) {
    return f->frozen;
}

float bk_granular_freeze_tick(bk_granular_freeze *f, float input) {
    const int len = f->buf_len;

    /* Record only while not frozen, preserving the captured slice. */
    if (!f->frozen) {
        f->buf[f->write] = input;
        if (++f->write >= len) f->write = 0;
    }

    if (f->frozen && f->clock <= 0) {
        f->clock = f->spawn_interval;
        for (int i = 0; i < BK_GRANULAR_NUM_GRAINS; i++) {
            bk_granular_grain *gr = &f->grains[i];
            if (gr->active) continue;
            gr->active = 1;
            gr->phase = 0.0;
            gr->length = f->size_samples;

            int spread = f->spread;
            int jitter = (spread > 0)
                ? (dsp_rng_31(&f->rng) % (spread * 2 + 1) - spread) : 0;
            int back = f->center_back + jitter;
            if (back < f->min_back) back = f->min_back;
            if (back > f->max_back) back = f->max_back;
            int start = f->capture_pos - back;
            while (start < 0) start += len;
            gr->pos = (double)start;

            gr->pitch = f->base_ratio;
            gr->amp = 0.7 + ((double)(dsp_rng_31(&f->rng) % 1000) / 1000.0) * 0.3;
            break;
        }
    }
    if (f->frozen) f->clock--;

    int any_active = 0;
    double wet = bk_grains_sum(f->grains, BK_GRANULAR_NUM_GRAINS, f->buf, len, &any_active);
    if (f->density > 1.0) wet /= sqrt(f->density);

    /* Bypass when not frozen and no grain tail is left. */
    if (!f->frozen && !any_active) return input;

    double mix = f->params[BK_GRANULAR_FREEZE_MIX];
    return (float)((double)input * (1.0 - mix) + wet * mix);
}

void bk_granular_freeze_process(bk_granular_freeze *f, const float *in, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_granular_freeze_tick(f, in[i]);
}

static int grains_active(const bk_granular_freeze *f) {
    for (int g = 0; g < BK_GRANULAR_NUM_GRAINS; g++)
        if (f->grains[g].active) return 1;
    return 0;
}

int bk_granular_freeze_active(const bk_granular_freeze *f) {
    return f->frozen || grains_active(f);
}

/* ── Generic interface ────────────────────────────────────────────── */

static size_t g_memory_size(const bk_unit_class *cls, float sr) { (void)cls; return bk_granular_freeze_memory_size(sr); }
static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    return bk_granular_freeze_init((bk_granular_freeze *)u, sr, mem, size);
}
static void  g_reset(void *u) { bk_granular_freeze_reset((bk_granular_freeze *)u); }
static void  g_set(void *u, int p, float v) {
    bk_granular_freeze_set_param((bk_granular_freeze *)u, p, v);
}
static float g_get(const void *u, int p) {
    return bk_granular_freeze_get_param((const bk_granular_freeze *)u, p);
}
static void  g_seed(void *u, uint32_t seed) {
    bk_granular_freeze_seed((bk_granular_freeze *)u, seed);
}
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_granular_freeze_process((bk_granular_freeze *)u, in[0], out[0], n);
}
static void  g_note_on(void *u, float hz, float vel) {
    (void)vel;
    freeze_on((bk_granular_freeze *)u, hz);
}
/* Note contract: release only a held note; ignore any other. */
static void  g_note_off(void *u, float hz) {
    bk_granular_freeze *f = (bk_granular_freeze *)u;
    for (int i = f->held_notes - 1; i >= 0; i--)
        if (bk_same_note(f->notes[i], hz)) { freeze_off(f, i); return; }
}

static int   g_active(const void *u) { return bk_granular_freeze_active((const bk_granular_freeze *)u); }

const bk_unit_class bk_granular_freeze_class = {
    .id = "granular_freeze",
    .name = "Granular Freeze",
    .category = "granular",
    .description = "Hold a note to freeze the last second of input into a sustained "
        "grain cloud; release to let it fade and pass the input through again.",
    .references = NULL,
    .num_inputs = 1,
    .num_outputs = 1,
    .num_params = BK_GRANULAR_FREEZE_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_granular_freeze),
    .memory_size = g_memory_size,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .seed = g_seed,
    .note_on = g_note_on,
    .note_off = g_note_off,
    .active = g_active,
};
