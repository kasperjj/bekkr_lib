/*
 * bk_tape_loop — see include/bekkr/tape_loop.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original controls: speed is the old signed
 * value / 50 (±50 → ±1, ±100 → ±2); trim in, trim out, drive and mix
 * are the old 0..100 value / 100; freeze unchanged. As in the original,
 * a trim out at or before trim in becomes trim in + 0.01 (1% of the
 * buffer), and if that runs past the end the loop is the last 1%.
 */
#include <string.h>

#include "internal.h"
#include "dsp_delay.h"
#include "bekkr/tape_loop.h"

#define BUF_LEN_REF 88200.0   /* 2 s at 44.1 kHz */

static const bk_param_info k_params[BK_TAPE_LOOP_NUM_PARAMS] = {
    { "speed", "Speed", "",
      "Playhead rate, signed. Frozen: 1 is normal, -1 reversed, 0 "
      "paused, ±2 double. While recording the input keeps flowing past, "
      "so 0 plays delayed at normal speed and 1 at double.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -2.0f, 2.0f, 1.0f, 0, NULL },
    { "trim_in", "Trim In", "",
      "Loop start within the recorded two seconds: 0 is the oldest "
      "audio, 1 the newest. Move it to slide the loop; the playhead "
      "follows.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
    { "trim_out", "Trim Out", "",
      "Loop end within the recorded two seconds. Always kept after trim "
      "in.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 1.0f, 0, NULL },
    { "freeze", "Freeze", "",
      "Stop recording so the captured phrase stays put while you sculpt "
      "the loop.",
      BK_PARAM_BOOL, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
    { "drive", "Drive", "",
      "Tape-style compression and gentle even-order saturation on the "
      "loop: clean at 0, warmer and crunchier as it rises.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
    { "mix", "Mix", "",
      "Dry/wet balance: 0 is dry only, 1 is the loop only.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 1.0f, 0, NULL },
};

size_t bk_tape_loop_memory_size(float sample_rate) {
    if (!(sample_rate > 0.0f)) return 0;
    return (size_t)bk_scale_len(BUF_LEN_REF, sample_rate) * sizeof(float);
}

bk_status bk_tape_loop_init(bk_tape_loop *t, float sample_rate, void *memory, size_t memory_size) {
    if (!t || !(sample_rate > 0.0f) || !memory) return BK_ERR_ARGUMENT;
    if (memory_size < bk_tape_loop_memory_size(sample_rate)) return BK_ERR_MEMORY_SIZE;
    memset(t, 0, sizeof(*t));
    t->sample_rate = sample_rate;
    t->buf = (float *)memory;
    t->buf_len = bk_scale_len(BUF_LEN_REF, sample_rate);
    for (int i = 0; i < BK_TAPE_LOOP_NUM_PARAMS; i++) t->params[i] = k_params[i].def;
    memset(t->buf, 0, (size_t)t->buf_len * sizeof(float));
    bk_tape_loop_reset(t);
    return BK_OK;
}

void bk_tape_loop_reset(bk_tape_loop *t) {
    /* Keep the captured audio while frozen: that is the point of freeze. */
    if (t->params[BK_TAPE_LOOP_FREEZE] < 0.5f) {
        memset(t->buf, 0, (size_t)t->buf_len * sizeof(float));
        t->write = 0;
    }
    t->play = 0.0;
}

void bk_tape_loop_set_param(bk_tape_loop *t, int param, float value) {
    if (param < 0 || param >= BK_TAPE_LOOP_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == t->params[param]) return;
    t->params[param] = v;
}

float bk_tape_loop_get_param(const bk_tape_loop *t, int param) {
    if (param < 0 || param >= BK_TAPE_LOOP_NUM_PARAMS) return 0.0f;
    return t->params[param];
}

float bk_tape_loop_tick(bk_tape_loop *t, float input) {
    const int n = t->buf_len;
    const double dn = (double)n;
    double t1 = t->params[BK_TAPE_LOOP_TRIM_IN];
    double t2 = t->params[BK_TAPE_LOOP_TRIM_OUT];
    if (t2 <= t1) t2 = t1 + 0.01;
    if (t2 > 1.0) { t1 = 0.99; t2 = 1.0; }

    if (t->params[BK_TAPE_LOOP_FREEZE] < 0.5f) {
        t->buf[t->write] = input;
        if (++t->write >= n) t->write = 0;
    }

    double loop_len = (t2 - t1) * dn;
    if (loop_len < 1.0) loop_len = 1.0;

    /* Trim in, chronological → absolute via the write head. */
    double t1_abs = (double)t->write + t1 * dn;
    while (t1_abs >= dn) t1_abs -= dn;

    /* Advance in loop-relative space: forward and reverse share one
     * symmetric modular wrap, and a shrinking loop folds the playhead
     * back inside. */
    t->play += (double)t->params[BK_TAPE_LOOP_SPEED];
    while (t->play >= loop_len) t->play -= loop_len;
    while (t->play < 0.0) t->play += loop_len;

    double abs_pos = t1_abs + t->play;
    while (abs_pos >= dn) abs_pos -= dn;
    while (abs_pos < 0.0) abs_pos += dn;
    double wet = dsp_ring_lerp(t->buf, n, abs_pos);

    /* Biased tanh, blended in by drive: transparent at 0. */
    double drive_n = t->params[BK_TAPE_LOOP_DRIVE];
    if (drive_n > 0.0) {
        double gain = 1.0 + drive_n * 5.0;
        double bias = 0.1 * drive_n;
        double shaped = (tanh(wet * gain + bias) - tanh(bias)) / tanh(gain);
        wet = (1.0 - drive_n) * wet + drive_n * shaped;
    }

    double mix = t->params[BK_TAPE_LOOP_MIX];
    return (float)((1.0 - mix) * (double)input + mix * wet);
}

void bk_tape_loop_process(bk_tape_loop *t, const float *in, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_tape_loop_tick(t, in[i]);
}

/* ── Generic interface ────────────────────────────────────────────── */

static size_t g_memory_size(const bk_unit_class *cls, float sr) { (void)cls; return bk_tape_loop_memory_size(sr); }
static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    return bk_tape_loop_init((bk_tape_loop *)u, sr, mem, size);
}
static void  g_reset(void *u) { bk_tape_loop_reset((bk_tape_loop *)u); }
static void  g_set(void *u, int p, float v) { bk_tape_loop_set_param((bk_tape_loop *)u, p, v); }
static float g_get(const void *u, int p) { return bk_tape_loop_get_param((const bk_tape_loop *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_tape_loop_process((bk_tape_loop *)u, in[0], out[0], n);
}

const bk_unit_class bk_tape_loop_class = {
    .id = "tape_loop",
    .name = "Tape Loop",
    .category = "looper",
    .description = "Two-second tape loop with movable trim points, signed speed, freeze "
        "and tape drive, for capturing a phrase and sculpting it into a loop.",
    .references = NULL,
    .num_inputs = 1,
    .num_outputs = 1,
    .num_params = BK_TAPE_LOOP_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_tape_loop),
    .memory_size = g_memory_size,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
