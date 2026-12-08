/*
 * bk_bus_drive — stereo saturation for a full mix.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Harmonic weight and warmth for the master bus, from gentle thickening
 * to aggressive grit. Drive adds character, not volume: quiet material
 * passes at unity while peaks compress and densify, so the overall
 * level holds. Mix blends with dry for parallel grit under a clean mix.
 * Stereo in, stereo out (channels processed independently).
 *
 * Topology: per channel, gain into a 2× oversampled tanh (Hermite
 * midpoint upsampling, 18 kHz Butterworth decimation lowpass) scaled
 * for small-signal unity, mixed against the dry signal delayed by one
 * sample to match the oversampler's latency. The wet path therefore
 * has one sample of latency.
 *
 * Example:
 *   bk_bus_drive d;
 *   bk_bus_drive_init(&d, 48000.0f);
 *   bk_bus_drive_set_param(&d, BK_BUS_DRIVE_DRIVE, 10.0f);
 *   bk_bus_drive_process(&d, in_l, in_r, out_l, out_r, n);
 */
#ifndef BEKKR_BUS_DRIVE_H
#define BEKKR_BUS_DRIVE_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_bus_drive_param {
    BK_BUS_DRIVE_DRIVE = 0,  /* dB, 0 .. 15.6 (1× .. 6×), default 7.96 */
    BK_BUS_DRIVE_MIX,        /* 0 .. 1 (dry .. wet), default 1 */
    BK_BUS_DRIVE_NUM_PARAMS
} bk_bus_drive_param;

typedef struct bk_bus_drive {
    float  params[BK_BUS_DRIVE_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double drive;   /* linear gain */
    double lp[5];   /* decimation lowpass b0, b1, b2, a1, a2 */
    /* state, per channel */
    double os_hist[2][3];
    double os_lp[2][2];
    double dry_z[2];
} bk_bus_drive;

bk_status bk_bus_drive_init(bk_bus_drive *d, float sample_rate);
void  bk_bus_drive_reset(bk_bus_drive *d);
void  bk_bus_drive_set_param(bk_bus_drive *d, int param, float value);
float bk_bus_drive_get_param(const bk_bus_drive *d, int param);
/* One stereo frame, in place. */
void  bk_bus_drive_tick(bk_bus_drive *d, float *l, float *r);
void  bk_bus_drive_process(bk_bus_drive *d, const float *in_l, const float *in_r,
                           float *out_l, float *out_r, int frames);

extern const bk_unit_class bk_bus_drive_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_BUS_DRIVE_H */
