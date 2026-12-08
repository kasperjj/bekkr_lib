/*
 * bk_channel — a mixer channel strip: trim, polarity, pan, fader, mute.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Signal flow:
 *
 *   in ─ trim ─ polarity ─ pan ─ mute ─┬─────────── pre-fader out (2, 3)
 *                                      └─ fader ─── post-fader out (0, 1)
 *
 * In mono mode only the left input is used and pan places it with a
 * constant-power law (centre -3 dB per side). In stereo mode pan is a
 * balance: centre leaves both sides at unity, turning fades the far side.
 *
 * The pre-fader outputs feed sends that should not follow the fader
 * (monitor mixes, a reverb send kept constant while the channel fades);
 * the post-fader outputs feed the bus and post-fader sends. Mute silences
 * both. Solo mute is a second mute meant for a mixer's solo logic (see
 * bk_mixer), so a channel's own mute and the solo state never fight.
 *
 * Every gain change, by the host or by modulation, is smoothed over a
 * few milliseconds so faders and mutes never click. Levels are in dB;
 * the fader's bottom (-80 dB) is silence.
 *
 * Example:
 *   bk_channel ch;
 *   bk_channel_init(&ch, 48000.0f);
 *   bk_channel_set_param(&ch, BK_CHANNEL_SOURCE, BK_CHANNEL_MONO);
 *   bk_channel_set_param(&ch, BK_CHANNEL_PAN, -0.3f);
 *   bk_channel_set_param(&ch, BK_CHANNEL_LEVEL, -6.0f);
 *   bk_channel_process(&ch, in, NULL, out_l, out_r, NULL, NULL, n);
 */
#ifndef BEKKR_CHANNEL_H
#define BEKKR_CHANNEL_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_channel_param {
    BK_CHANNEL_TRIM = 0,    /* dB, -24 .. 12, default 0: input gain */
    BK_CHANNEL_POLARITY,    /* bool, default 0: 1 inverts */
    BK_CHANNEL_PAN,         /* -1 .. 1, default 0: pan (mono) or balance (stereo) */
    BK_CHANNEL_LEVEL,       /* dB, -80 .. 6, default 0: the fader; -80 is silence */
    BK_CHANNEL_MUTE,        /* bool, default 0 */
    BK_CHANNEL_SOLO_MUTE,   /* bool, default 0: muted by a mixer's solo logic */
    BK_CHANNEL_SOURCE,      /* enum bk_channel_source, default stereo */
    BK_CHANNEL_NUM_PARAMS
} bk_channel_param;

typedef enum bk_channel_source {
    BK_CHANNEL_STEREO = 0,
    BK_CHANNEL_MONO           /* left input only, panned */
} bk_channel_source;

#define BK_CHANNEL_SILENT_DB (-80.0f)

typedef struct bk_channel {
    float  params[BK_CHANNEL_NUM_PARAMS];
    double sample_rate;
    float  coef;                  /* smoothing coefficient */
    float  pre_target[2], post_target;
    float  pre[2], post;          /* smoothed gains */
} bk_channel;

bk_status bk_channel_init(bk_channel *c, float sample_rate);
void  bk_channel_reset(bk_channel *c);
void  bk_channel_set_param(bk_channel *c, int param, float value);
float bk_channel_get_param(const bk_channel *c, int param);
/* in_r is ignored in mono mode and may be NULL there. Any output pointer
 * except post_l may be NULL. */
void  bk_channel_process(bk_channel *c, const float *in_l, const float *in_r,
                         float *post_l, float *post_r, float *pre_l, float *pre_r,
                         int frames);

extern const bk_unit_class bk_channel_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_CHANNEL_H */
