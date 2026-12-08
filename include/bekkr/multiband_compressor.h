/*
 * bk_multiband_compressor — three-band stereo bus compressor.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Glue for the master bus that treats lows, mids and highs separately,
 * so the kick can pump the bass band without ducking the cymbals. Each
 * band has its own threshold; ratio and speed are shared. Use it before
 * a limiter to even out the spectral balance: bass below 200 Hz won't
 * trigger reduction in the air band, and vice versa. Stereo in, stereo
 * out.
 *
 * Topology: 4th-order Linkwitz-Riley crossovers (two cascaded
 * Butterworth biquads) at 2 kHz, then 200 Hz on the lower branch,
 * split the signal into low / mid / high. Each band gets a
 * stereo-linked peak detector with attack/release one-poles and a 6 dB
 * soft-knee curve; the bands are summed back. No makeup gain.
 *
 * References:
 *   S. H. Linkwitz, "Active Crossover Networks for Noncoincident
 *   Drivers", J. Audio Eng. Soc. 24(1), 1976.
 *   D. Giannoulis, M. Massberg and J. D. Reiss, "Digital Dynamic Range
 *   Compressor Design—A Tutorial and Analysis", J. Audio Eng. Soc.
 *   60(6), 2012.
 *
 * Example:
 *   bk_multiband_compressor c;
 *   bk_multiband_compressor_init(&c, 48000.0f);
 *   bk_multiband_compressor_set_param(&c, BK_MULTIBAND_COMPRESSOR_THRESHOLD_LOW, -15.0f);
 *   bk_multiband_compressor_process(&c, in_l, in_r, out_l, out_r, n);
 */
#ifndef BEKKR_MULTIBAND_COMPRESSOR_H
#define BEKKR_MULTIBAND_COMPRESSOR_H

#include "bekkr/core.h"
#include "bekkr/meter.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_multiband_compressor_param {
    BK_MULTIBAND_COMPRESSOR_THRESHOLD_LOW = 0,  /* dB, -30 .. 0, default -9 */
    BK_MULTIBAND_COMPRESSOR_THRESHOLD_MID,      /* dB, -30 .. 0, default -6 */
    BK_MULTIBAND_COMPRESSOR_THRESHOLD_HIGH,     /* dB, -30 .. 0, default -6 */
    BK_MULTIBAND_COMPRESSOR_RATIO,              /* 1.5 .. 10, default 4.05 */
    BK_MULTIBAND_COMPRESSOR_SPEED,              /* 0 .. 1 (slow .. fast), default 0.4 */
    BK_MULTIBAND_COMPRESSOR_NUM_PARAMS
} bk_multiband_compressor_param;

typedef enum bk_multiband_compressor_band {
    BK_MULTIBAND_COMPRESSOR_LOW = 0,   /* below 200 Hz */
    BK_MULTIBAND_COMPRESSOR_MID,       /* 200 Hz .. 2 kHz */
    BK_MULTIBAND_COMPRESSOR_HIGH       /* above 2 kHz */
} bk_multiband_compressor_band;

typedef struct bk_multiband_compressor {
    float  params[BK_MULTIBAND_COMPRESSOR_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double atk_coef, rel_coef;
    /* Linkwitz-Riley crossovers [2 kHz, 200 Hz][low, high][coef] */
    double xo[2][2][5];
    /* runtime state: [crossover][channel][section][2] */
    double xo_state[2][2][4][2];
    double env[3];
    double gr_db[3];
    bk_gr_meter gr_meter;      /* gain reduction, see the class meter hook */
} bk_multiband_compressor;

bk_status bk_multiband_compressor_init(bk_multiband_compressor *c, float sample_rate);
void  bk_multiband_compressor_reset(bk_multiband_compressor *c);
void  bk_multiband_compressor_set_param(bk_multiband_compressor *c, int param, float value);
float bk_multiband_compressor_get_param(const bk_multiband_compressor *c, int param);
/* Gain reduction of `band` (bk_multiband_compressor_band) on the most
 * recent sample, dB (>= 0). */
float bk_multiband_compressor_get_gain_reduction_db(const bk_multiband_compressor *c,
                                                    int band);
void  bk_multiband_compressor_tick(bk_multiband_compressor *c, float *l, float *r);
void  bk_multiband_compressor_process(bk_multiband_compressor *c, const float *in_l,
                                      const float *in_r, float *out_l, float *out_r,
                                      int frames);

extern const bk_unit_class bk_multiband_compressor_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_MULTIBAND_COMPRESSOR_H */
