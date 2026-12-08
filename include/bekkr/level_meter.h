/*
 * bk_level_meter_unit — a stereo level meter you can put anywhere.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Passes its input through unchanged and meters it: sample peak with a
 * falling needle and a peak hold, RMS, the highest sample since reset
 * and a clip count. Read it from any thread with bk_level_meter_read()
 * on the embedded meter (see bekkr/meter.h); the "level_meter" class is
 * this struct, so a unit instance can be cast to it.
 *
 * Two control outputs carry the level as signals for a patch: the peak
 * needle and the RMS, linear (1 = full scale), louder side of the two.
 * Modulate with them, e.g. open a filter as a part gets louder.
 *
 * Example:
 *   bk_level_meter_unit lm;
 *   bk_level_meter_unit_init(&lm, 48000.0f);
 *   bk_level_meter_unit_process(&lm, l, r, l, r, n);     // in place
 *   bk_level_reading rd;
 *   bk_level_meter_read(&lm.meter, NULL, &rd);           // any thread
 */
#ifndef BEKKR_LEVEL_METER_H
#define BEKKR_LEVEL_METER_H

#include "bekkr/core.h"
#include "bekkr/meter.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_level_meter_param {
    BK_LEVEL_METER_FALL = 0,   /* dB/s, 1 .. 200, default 20 */
    BK_LEVEL_METER_HOLD,       /* s, 0 .. 10, default 1.5 */
    BK_LEVEL_METER_WINDOW,     /* s, 0.01 .. 3, default 0.3: RMS averaging */
    BK_LEVEL_METER_CLIP,       /* dBFS, -20 .. 6, default 0 */
    BK_LEVEL_METER_NUM_PARAMS
} bk_level_meter_param;

typedef struct bk_level_meter_unit {
    float  params[BK_LEVEL_METER_NUM_PARAMS];
    double sample_rate;
    bk_level_meter meter;
} bk_level_meter_unit;

bk_status bk_level_meter_unit_init(bk_level_meter_unit *u, float sample_rate);
void  bk_level_meter_unit_reset(bk_level_meter_unit *u);
void  bk_level_meter_unit_set_param(bk_level_meter_unit *u, int param, float value);
float bk_level_meter_unit_get_param(const bk_level_meter_unit *u, int param);
/* Meters and copies in → out (in place is fine). in_r / out_r may be
 * NULL for mono. */
void  bk_level_meter_unit_process(bk_level_meter_unit *u, const float *in_l, const float *in_r,
                                  float *out_l, float *out_r, int frames);

extern const bk_unit_class bk_level_meter_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_LEVEL_METER_H */
