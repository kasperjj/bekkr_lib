/*
 * bk_cloud — lush, endlessly modulated stereo wash reverb with shimmer.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * An endless, slow-blooming wash with a faintly chorused tail that never
 * sits still: the ambient pad bed, the infinite drone, the swell behind
 * a sparse arrangement. `set` picks a place, light to deep:
 *
 *   zephyr   small, fast flutter
 *   cirrus   thin, high air
 *   cumulus  neutral daylight
 *   halo     weightless and bright, no low end
 *   stratus  wide grey layer, the always-on pad bed
 *   aurora   deep, seasick pitch swirl
 *   vapor    dark, crushed, out of focus
 *   nimbus   the heaviest driven wash
 *
 * Stratus, vapor and nimbus saturate inside the tank, so dense moments
 * compress and bloom instead of piling up. Shimmer feeds the tail back
 * through a pitch shifter for a rising choir; `interval` picks the step
 * (+12 is the classic octave, +7 a halo of fifths, -12 a dark undertow).
 * Decay runs from a quarter second to a minute; predelay adds up to
 * 180 ms before the wash. Stereo in, stereo out.
 *
 * Topology: two fully independent channels (seeded differently, so the
 * tails are decorrelated by construction). Each: input L/R cross-mix →
 * one-pole highpass and lowpass → optional tanh drive with makeup →
 * predelay → (+ shimmer return) → 3..8 series allpass diffusers, each
 * with its own LFO-modulated delay → 4..8 parallel feedback lines, each
 * looping through a modulated delay, damping lowpass, optional tanh
 * saturation, a gain set for the requested RT60, and two fixed allpasses
 * that keep re-smearing every recirculation. The shimmer is a two-tap
 * windowed pitch shifter (100 ms sin² grains) on the tank output, then
 * lowpassed, highpassed, soft-clipped and fed back into the diffusers.
 * Every delay length comes from a fixed per-set random seed, so each set
 * is a reproducible space.
 *
 * Changing `set` rebuilds the tank and silences the tail (it clears about
 * 1 MB), so treat it as a preset switch, not a modulation target.
 * `interval` likewise jumps rather than glides.
 *
 * Memory: about 1.1 MB at 44.1 kHz, provided by you; ask
 * bk_cloud_memory_size(). Buffer sizes and all delay times scale with
 * sample rate.
 *
 * Example:
 *   size_t size = bk_cloud_memory_size(48000.0f);
 *   bk_cloud c;
 *   bk_cloud_init(&c, 48000.0f, malloc(size), size);
 *   bk_cloud_set_param(&c, BK_CLOUD_SET, BK_CLOUD_SET_STRATUS);
 *   bk_cloud_set_param(&c, BK_CLOUD_DECAY, 20.0f);
 *   bk_cloud_set_param(&c, BK_CLOUD_SHIMMER, 0.4f);
 *   bk_cloud_process(&c, in_l, in_r, out_l, out_r, n);
 */
#ifndef BEKKR_CLOUD_H
#define BEKKR_CLOUD_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_cloud_param {
    BK_CLOUD_SET = 0,     /* enum bk_cloud_set, default cumulus */
    BK_CLOUD_DECAY,       /* s, 0.25 .. 60, default ~6.7: RT60 */
    BK_CLOUD_PREDELAY,    /* s, 0 .. 0.18, default 0.0144 */
    BK_CLOUD_SHIMMER,     /* 0 .. 1, default 0: pitch-shifted feedback */
    BK_CLOUD_INTERVAL,    /* enum bk_cloud_interval, default +12 */
    BK_CLOUD_MIX,         /* 0 .. 1 (dry .. wet), default 0.3 */
    BK_CLOUD_NUM_PARAMS
} bk_cloud_param;

typedef enum bk_cloud_set {
    BK_CLOUD_SET_ZEPHYR = 0,
    BK_CLOUD_SET_CIRRUS,
    BK_CLOUD_SET_CUMULUS,
    BK_CLOUD_SET_HALO,
    BK_CLOUD_SET_STRATUS,
    BK_CLOUD_SET_AURORA,
    BK_CLOUD_SET_VAPOR,
    BK_CLOUD_SET_NIMBUS,
    BK_CLOUD_NUM_SETS
} bk_cloud_set;

typedef enum bk_cloud_interval {
    BK_CLOUD_INTERVAL_DOWN_OCTAVE = 0,  /* -12 st */
    BK_CLOUD_INTERVAL_FIFTH,            /* +7 st */
    BK_CLOUD_INTERVAL_OCTAVE,           /* +12 st */
    BK_CLOUD_INTERVAL_OCTAVE_FIFTH,     /* +19 st */
    BK_CLOUD_INTERVAL_TWO_OCTAVES       /* +24 st */
} bk_cloud_interval;

#define BK_CLOUD_MAX_LINES  8
#define BK_CLOUD_MAX_STAGES 8

/* One channel of the tank. Private. */
typedef struct bk_cloud_channel {
    float *pre;
    int    pre_pos;
    double in_hp_x, in_hp_y, in_lp;
    float *ap[BK_CLOUD_MAX_STAGES];
    int    ap_pos[BK_CLOUD_MAX_STAGES];
    int    ap_len[BK_CLOUD_MAX_STAGES];
    double ap_lfo_phase[BK_CLOUD_MAX_STAGES];
    double ap_lfo_inc[BK_CLOUD_MAX_STAGES];
    float *line[BK_CLOUD_MAX_LINES];
    int    line_pos[BK_CLOUD_MAX_LINES];
    double line_len[BK_CLOUD_MAX_LINES];  /* base read distance, samples */
    double line_lp[BK_CLOUD_MAX_LINES];
    double line_lfo_phase[BK_CLOUD_MAX_LINES];
    double line_lfo_inc[BK_CLOUD_MAX_LINES];
    double line_fb[BK_CLOUD_MAX_LINES];
    float *lap[BK_CLOUD_MAX_LINES][2];
    int    lap_pos[BK_CLOUD_MAX_LINES][2];
    int    lap_len[BK_CLOUD_MAX_LINES][2];
    float *shim;
    int    shim_pos;
    double shim_phase[2];
    double shim_lp, shim_hp_x, shim_hp_y, shim_ret;
} bk_cloud_channel;

typedef struct bk_cloud {
    float  params[BK_CLOUD_NUM_PARAMS];
    double sample_rate;
    void  *memory;
    size_t memory_size;
    int    set;            /* set the tank geometry was built for */
    /* buffer lengths, samples */
    int    pre_len, ap_buf_len, line_buf_len, lap_buf_len, shim_len;
    double shim_win;
    /* derived */
    int    pre_d;
    double shim_g, ratio;
    double damp_a, hp_a, lp_a, shim_lp_a, shim_hp_a;
    double mod_depth;      /* samples at this rate */
    bk_cloud_channel ch[2];
} bk_cloud;

size_t bk_cloud_memory_size(float sample_rate);
bk_status bk_cloud_init(bk_cloud *c, float sample_rate, void *memory, size_t memory_size);
void  bk_cloud_reset(bk_cloud *c);
void  bk_cloud_set_param(bk_cloud *c, int param, float value);
float bk_cloud_get_param(const bk_cloud *c, int param);
/* One stereo frame, in place. */
void  bk_cloud_tick(bk_cloud *c, float *l, float *r);
void  bk_cloud_process(bk_cloud *c, const float *in_l, const float *in_r,
                       float *out_l, float *out_r, int frames);

extern const bk_unit_class bk_cloud_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_CLOUD_H */
