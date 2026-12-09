/*
 * bk_stutter — see include/bekkr/stutter.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original controls: slices and position are
 * unchanged; speed is the old signed value / 50 (±50 → ±1); freeze is
 * unchanged. The original's custom LFO-to-slice modulation mapping is
 * host business: set `position` to the slice you want.
 *
 * Edge blend (128 samples) and slice crossfade (256 samples) are 44.1 kHz
 * lengths, rescaled for other rates.
 */
#include <string.h>

#include "internal.h"
#include "dsp_delay.h"
#include "bekkr/stutter.h"

#define BUF_LEN_REF 88200.0   /* 2 s at 44.1 kHz */
#define EDGE_REF    128.0
#define XFADE_REF   256.0

static const bk_param_info k_params[BK_STUTTER_NUM_PARAMS] = {
    { "slices", "Slices", "",
      "How many equal slices the two-second loop is cut into: 1 loops the "
      "whole buffer, 16 gives 125 ms fragments.",
      BK_PARAM_INT, BK_CURVE_LINEAR, 1.0f, 16.0f, 4.0f, 0, NULL },
    { "position", "Position", "",
      "Which slice the playhead loops in, from 0 (the oldest audio). "
      "Values past the last slice play the last one. Step it with a "
      "sequencer or random source for spliced playback.",
      BK_PARAM_INT, BK_CURVE_LINEAR, 0.0f, 15.0f, 0.0f, 0, NULL },
    { "speed", "Speed", "",
      "Playhead rate, signed. Frozen: 1 is normal, -1 reversed, 0 a "
      "held moment, 2 double. While recording the input keeps flowing "
      "past, so 0 plays delayed at normal speed and 1 at double.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -2.0f, 2.0f, 1.0f, 0, NULL },
    { "freeze", "Freeze", "",
      "Stop recording so the captured audio stays put while you chop it.",
      BK_PARAM_BOOL, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
};

size_t bk_stutter_memory_size(float sample_rate) {
    if (!(sample_rate > 0.0f)) return 0;
    return (size_t)bk_scale_len(BUF_LEN_REF, sample_rate) * sizeof(float);
}

bk_status bk_stutter_init(bk_stutter *s, float sample_rate, void *memory, size_t memory_size) {
    if (!s || !(sample_rate > 0.0f) || !memory) return BK_ERR_ARGUMENT;
    if (memory_size < bk_stutter_memory_size(sample_rate)) return BK_ERR_MEMORY_SIZE;
    memset(s, 0, sizeof(*s));
    s->sample_rate = sample_rate;
    s->buf = (float *)memory;
    s->buf_len = bk_scale_len(BUF_LEN_REF, sample_rate);
    s->edge_len = bk_scale_len(EDGE_REF, sample_rate);
    s->xfade_len = bk_scale_len(XFADE_REF, sample_rate);
    for (int i = 0; i < BK_STUTTER_NUM_PARAMS; i++) s->params[i] = k_params[i].def;
    memset(s->buf, 0, (size_t)s->buf_len * sizeof(float));
    bk_stutter_reset(s);
    return BK_OK;
}

void bk_stutter_reset(bk_stutter *s) {
    /* Keep the captured audio while frozen: that is the point of freeze. */
    if (s->params[BK_STUTTER_FREEZE] < 0.5f) {
        memset(s->buf, 0, (size_t)s->buf_len * sizeof(float));
        s->write = 0;
    }
    s->chrono = 0.0;
    s->cur_slice = -1;
    s->prev_slices = 0;
    s->old_slice = 0;
    s->old_chrono = 0.0;
    s->xfade_left = 0;
}

void bk_stutter_set_param(bk_stutter *s, int param, float value) {
    if (param < 0 || param >= BK_STUTTER_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == s->params[param]) return;
    s->params[param] = v;
}

float bk_stutter_get_param(const bk_stutter *s, int param) {
    if (param < 0 || param >= BK_STUTTER_NUM_PARAMS) return 0.0f;
    return s->params[param];
}

/* Read at chronological offset `chrono` (0 = oldest sample). */
static double read_chrono(const bk_stutter *s, double chrono) {
    double n = (double)s->buf_len;
    double pos = (double)s->write + chrono;
    while (pos >= n) pos -= n;
    while (pos < 0.0) pos += n;
    return dsp_ring_lerp(s->buf, s->buf_len, pos);
}

/* Playhead read with the slice-edge blend: within `xs` samples of either
 * edge, mix in a phantom read from the opposite edge. */
static double read_slice(const bk_stutter *s, double chrono, double slice_start,
                         int slice_size, int xs) {
    double primary = read_chrono(s, chrono);
    if (xs <= 0) return primary;
    double off = chrono - slice_start;
    double alpha = 0.0, phantom_off = -1.0;
    if (off > (double)(slice_size - xs)) {
        alpha = (off - (double)(slice_size - xs)) / (double)xs;
        phantom_off = off - (double)(slice_size - xs);
    } else if (off < (double)xs) {
        alpha = ((double)xs - off) / (double)xs;
        phantom_off = off + (double)(slice_size - xs);
    }
    if (alpha > 1.0) alpha = 1.0;
    if (alpha < 0.0) alpha = 0.0;
    if (alpha <= 0.0) return primary;
    double phantom = read_chrono(s, slice_start + phantom_off);
    return primary * (1.0 - alpha) + phantom * alpha;
}

/* Advance a playhead and wrap it by the slice length minus the edge
 * blend, so the seam falls inside the blend region. */
static double advance(double chrono, double step, double slice_start, int slice_size, int xs) {
    double slice_end = slice_start + (double)slice_size;
    double eff = (xs > 0) ? (double)(slice_size - xs) : (double)slice_size;
    if (eff < 1.0) eff = (double)slice_size;
    chrono += step;
    while (chrono >= slice_end) chrono -= eff;
    while (chrono < slice_start) chrono += eff;
    return chrono;
}

float bk_stutter_tick(bk_stutter *s, float input) {
    const int len = s->buf_len;
    int slices = (int)s->params[BK_STUTTER_SLICES];
    int target = (int)s->params[BK_STUTTER_POSITION];
    double speed = s->params[BK_STUTTER_SPEED];

    if (s->params[BK_STUTTER_FREEZE] < 0.5f) {
        s->buf[s->write] = input;
        if (++s->write >= len) s->write = 0;
    }

    int slice_size = len / slices;
    if (target >= slices) target = slices - 1;
    if (target < 0) target = 0;
    double slice_start = (double)(target * slice_size);
    double slice_end = slice_start + (double)slice_size;

    int xs = s->edge_len;
    if (xs > slice_size / 3) xs = slice_size / 3;

    if (slices != s->prev_slices) {
        /* Slice count changed: keep the playhead, re-wrap into the new
         * slice so resizing doesn't jump. */
        while (s->chrono < slice_start) s->chrono += (double)slice_size;
        while (s->chrono >= slice_end) s->chrono -= (double)slice_size;
        s->cur_slice = target;
    } else if (target != s->cur_slice) {
        /* Moved to another slice: keep the old playhead running for the
         * crossfade and start the new one just past its edge blend. */
        s->old_slice = s->cur_slice;
        s->old_chrono = s->chrono;
        s->chrono = slice_start + (double)xs;
        s->cur_slice = target;
        s->xfade_left = s->xfade_len;
    }
    s->prev_slices = slices;

    double sample = read_slice(s, s->chrono, slice_start, slice_size, xs);

    if (s->xfade_left > 0) {
        double old_start = (double)(s->old_slice * slice_size);
        double old_sample = read_slice(s, s->old_chrono, old_start, slice_size, xs);
        double t = 1.0 - ((double)s->xfade_left / (double)s->xfade_len);
        if (t < 0.0) t = 0.0;
        if (t > 1.0) t = 1.0;
        double w_new = sin(t * BK_PI * 0.5);
        double w_old = cos(t * BK_PI * 0.5);
        sample = sample * w_new + old_sample * w_old;
        s->old_chrono = advance(s->old_chrono, speed, old_start, slice_size, xs);
        s->xfade_left--;
    }

    s->chrono = advance(s->chrono, speed, slice_start, slice_size, xs);
    return (float)sample;
}

void bk_stutter_process(bk_stutter *s, const float *in, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_stutter_tick(s, in[i]);
}

/* ── Generic interface ────────────────────────────────────────────── */

static size_t g_memory_size(const bk_unit_class *cls, float sr) { (void)cls; return bk_stutter_memory_size(sr); }
static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    return bk_stutter_init((bk_stutter *)u, sr, mem, size);
}
static void  g_reset(void *u) { bk_stutter_reset((bk_stutter *)u); }
static void  g_set(void *u, int p, float v) { bk_stutter_set_param((bk_stutter *)u, p, v); }
static float g_get(const void *u, int p) { return bk_stutter_get_param((const bk_stutter *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_stutter_process((bk_stutter *)u, in[0], out[0], n);
}

const bk_unit_class bk_stutter_class = {
    .id = "stutter",
    .name = "Stutter",
    .category = "looper",
    .description = "Micro-tape slice looper: loops one slice of the last two seconds at a "
        "signed speed for stutters, glitches and spliced, chopped-up phrases.",
    .references = NULL,
    .num_inputs = 1,
    .num_outputs = 1,
    .num_params = BK_STUTTER_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_stutter),
    .memory_size = g_memory_size,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
