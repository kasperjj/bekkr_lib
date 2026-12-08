/*
 * bk_mod_delay — modulation delay: one control input, three delayed
 * copies.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Feeds a control signal into a delay line and reads it back at 1×, 2×
 * and 3× the set time, so one LFO, envelope or sequence can drive
 * several params in a rhythmic canon: filter, then pan, then level,
 * each echoing the same gesture a beat later. The time follows the
 * tempo when `sync` picks a beat division (default 1/8), else `time`
 * in seconds. Time changes glide over ~50 ms instead of jumping.
 *
 * Control signals don't need audio-rate detail, so the line stores the
 * input averaged down to about 2 kHz (interpolated on read): 36 s of
 * history costs ~290 KB at any sample rate. Taps are therefore at least
 * ~1 ms long and smooth away detail above ~1 kHz.
 *
 * Needs host memory: bk_mod_delay_memory_size(sr) bytes cover the
 * longest tap (3 × 12 s: 1/1 at 20 BPM). With less memory, taps are
 * clamped to what fits (bk_mod_delay_max_time).
 *
 * Input: control, nominally -1 .. 1 (any range passes). Outputs 0..2:
 * the input delayed by 1×, 2× and 3× the time.
 *
 * Example (one LFO, three params in canon):
 *   size_t n = bk_mod_delay_memory_size(sr);
 *   bk_mod_delay md;
 *   bk_mod_delay_init(&md, sr, malloc(n), n);
 *   bk_mod_delay_set_param(&md, BK_MOD_DELAY_TEMPO, 124.0f);
 *   for each sample:
 *     float taps[3];
 *     bk_mod_delay_tick(&md, lfo_value, taps);
 *     cutoff = bk_param_modulate(cutoff_info, base_cutoff, 0.3f * lfo_value);
 *     pan    = bk_param_modulate(pan_info,    0.0f,        0.5f * taps[0]);
 *     level  = bk_param_modulate(level_info,  base_level,  0.2f * taps[1]);
 */
#ifndef BEKKR_MOD_DELAY_H
#define BEKKR_MOD_DELAY_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BK_MOD_DELAY_NUM_TAPS 3
/* Longest tap spacing the default memory size covers (s). */
#define BK_MOD_DELAY_MAX_SPACING 12.0f

typedef enum bk_mod_delay_param {
    BK_MOD_DELAY_TIME = 0,  /* s, 0.001 .. 4, default 0.25 (when sync is off) */
    BK_MOD_DELAY_SYNC,      /* enum bk_mod_delay_division, default 1/8 */
    BK_MOD_DELAY_TEMPO,     /* BPM, 20 .. 300, default 120 */
    BK_MOD_DELAY_NUM_PARAMS
} bk_mod_delay_param;

/* Tap spacing. "." = dotted, "T" = triplet. */
typedef enum bk_mod_delay_division {
    BK_MOD_DELAY_SYNC_OFF = 0,
    BK_MOD_DELAY_SYNC_1_1,
    BK_MOD_DELAY_SYNC_1_2_DOTTED,
    BK_MOD_DELAY_SYNC_1_2,
    BK_MOD_DELAY_SYNC_1_4_DOTTED,
    BK_MOD_DELAY_SYNC_1_4_TRIPLET,
    BK_MOD_DELAY_SYNC_1_4,
    BK_MOD_DELAY_SYNC_1_8_DOTTED,
    BK_MOD_DELAY_SYNC_1_8_TRIPLET,
    BK_MOD_DELAY_SYNC_1_8,
    BK_MOD_DELAY_SYNC_1_16
} bk_mod_delay_division;

typedef struct bk_mod_delay {
    float  params[BK_MOD_DELAY_NUM_PARAMS];
    double sample_rate;
    int    decim;          /* input samples per stored sample */
    float *buf;            /* stored (decimated) history */
    int    len;
    int    write;          /* next stored write index */
    double acc;            /* running sum of the current block */
    int    acc_n;          /* samples in the current block */
    double target;         /* tap-1 delay, samples */
    double cur;            /* glided tap-1 delay, samples (0 = snap) */
    double time_coef;
} bk_mod_delay;

/* Bytes of memory for taps up to 3 × BK_MOD_DELAY_MAX_SPACING. */
size_t bk_mod_delay_memory_size(float sample_rate);
bk_status bk_mod_delay_init(bk_mod_delay *d, float sample_rate, void *memory, size_t memory_size);
/* Clear the history (all taps read 0). */
void  bk_mod_delay_reset(bk_mod_delay *d);
void  bk_mod_delay_set_param(bk_mod_delay *d, int param, float value);
float bk_mod_delay_get_param(const bk_mod_delay *d, int param);
/* Longest tap spacing (s) the provided memory allows. */
float bk_mod_delay_max_time(const bk_mod_delay *d);
/* One input sample; writes the three taps to out[0..2]. */
void  bk_mod_delay_tick(bk_mod_delay *d, float in, float out[BK_MOD_DELAY_NUM_TAPS]);
/* out[0..2] are the tap buffers; any may be NULL. */
void  bk_mod_delay_process(bk_mod_delay *d, const float *in, float *const *out, int frames);

extern const bk_unit_class bk_mod_delay_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_MOD_DELAY_H */
