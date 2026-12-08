/*
 * bk_loudness_meter_unit — loudness and true peak, the way delivery
 * specifications measure them.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Passes stereo audio through unchanged and measures it per ITU-R
 * BS.1770-4 and EBU R 128: K-weighted momentary (400 ms) and short-term
 * (3 s) loudness in LUFS, gated integrated loudness and loudness range
 * (EBU Tech 3342) since reset, and the true peak per side, found by 4x
 * oversampling, in dBTP. Put it at the end of the master (after the
 * limiter) to see what a delivery check would report; read it from any
 * thread with bk_loudness_meter_read() on the embedded meter (see
 * bekkr/meter.h).
 *
 * Integrated loudness and range are kept as histograms in 0.1 LU steps,
 * so they run for any length with fixed memory; their resolution is
 * 0.1 LU. Momentary and short-term update every 100 ms.
 */
#ifndef BEKKR_LOUDNESS_METER_H
#define BEKKR_LOUDNESS_METER_H

#include "bekkr/core.h"
#include "bekkr/meter.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct bk_loudness_meter_unit {
    double sample_rate;
    bk_loudness_meter meter;
} bk_loudness_meter_unit;

bk_status bk_loudness_meter_unit_init(bk_loudness_meter_unit *u, float sample_rate);
void bk_loudness_meter_unit_reset(bk_loudness_meter_unit *u);
/* Meters and copies in → out (in place is fine); r pointers may be NULL
 * for mono. */
void bk_loudness_meter_unit_process(bk_loudness_meter_unit *u, const float *in_l, const float *in_r,
                                    float *out_l, float *out_r, int frames);

extern const bk_unit_class bk_loudness_meter_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_LOUDNESS_METER_H */
