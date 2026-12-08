/*
 * bk_env_follower — envelope follower: audio in, 0 .. 1 control out.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Tracks how loud its audio input is and outputs that as a control
 * signal, for amplitude-driven modulation: a drum loop opening a filter,
 * a vocal pushing a reverb send, a kick ducking a pad (invert on, route
 * to the pad's level). Feed it whatever you want to follow: a voice
 * before its effects, a bus after them, or another chain's output for
 * sidechain-style modulation. Audio is not passed through.
 *
 * Rise sets how fast the output catches transients, fall how slowly it
 * lets go. In the default dB response the level is mapped from `floor`
 * dBFS (0) to 0 dBFS (1) before smoothing, so quiet signals still give
 * a usable range and rise/fall follow perceived loudness; the linear
 * response follows raw amplitude instead. `gain` pre-scales the input
 * for sources that are too quiet or too loud. `invert` flips the
 * output (1 at silence, falling when the input is loud); the flip is
 * applied before smoothing, so the dip on a hit still uses the fast
 * rise time and the recovery the slow fall time.
 *
 * Mono audio in, one control output 0 .. 1.
 *
 * Example (drums open a filter):
 *   bk_env_follower f;
 *   bk_env_follower_init(&f, sr);
 *   for each sample:
 *     float e = bk_env_follower_tick(&f, drum_sample);
 *     bk_ladder_set_param(&flt, BK_LADDER_CUTOFF,
 *         bk_param_modulate(&bk_ladder_class.params[BK_LADDER_CUTOFF],
 *                           400.0f, 0.6f * e));
 */
#ifndef BEKKR_ENV_FOLLOWER_H
#define BEKKR_ENV_FOLLOWER_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_env_follower_param {
    BK_ENV_FOLLOWER_RISE = 0,   /* s, 0.0001 .. 1, default 0.004 */
    BK_ENV_FOLLOWER_FALL,       /* s, 0.001 .. 10, default 0.3 */
    BK_ENV_FOLLOWER_GAIN,       /* dB, -24 .. 24, default 0 */
    BK_ENV_FOLLOWER_FLOOR,      /* dB, -80 .. -12, default -40 */
    BK_ENV_FOLLOWER_RESPONSE,   /* enum bk_env_follower_response, default dB */
    BK_ENV_FOLLOWER_INVERT,     /* bool, default 0 */
    BK_ENV_FOLLOWER_NUM_PARAMS
} bk_env_follower_param;

typedef enum bk_env_follower_response {
    BK_ENV_FOLLOWER_DB = 0,     /* floor .. 0 dBFS → 0 .. 1 */
    BK_ENV_FOLLOWER_LINEAR      /* |x| → 0 .. 1, clipped */
} bk_env_follower_response;

typedef struct bk_env_follower {
    float  params[BK_ENV_FOLLOWER_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double rise_coef, fall_coef;
    double gain;
    double floor_db;
    double floor_amp;
    int    linear, invert;
    /* state */
    double env;
} bk_env_follower;

bk_status bk_env_follower_init(bk_env_follower *f, float sample_rate);
void  bk_env_follower_reset(bk_env_follower *f);
void  bk_env_follower_set_param(bk_env_follower *f, int param, float value);
float bk_env_follower_get_param(const bk_env_follower *f, int param);
/* One audio sample in, the envelope (0 .. 1) out. */
float bk_env_follower_tick(bk_env_follower *f, float in);
/* `in` audio, `out` envelope; may be the same buffer. */
void  bk_env_follower_process(bk_env_follower *f, const float *in, float *out, int frames);

extern const bk_unit_class bk_env_follower_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_ENV_FOLLOWER_H */
