/*
 * bk_bus_color — analog-hardware character for a mix, six presets.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * A sonic fingerprint: the sense that the mix passed through real
 * hardware, each preset a different machine.
 *   Velvet  — refined tube/transformer warmth.
 *   Felt    — soft, dampened, slightly fuzzy: old tape.
 *   Lacquer — glossy mechanical character with an air lift (record
 *             cartridge).
 *   Bronze  — heavy low-mid body, iron weight.
 *   Linen   — nearly transparent, just cohesion.
 *   Slate   — mid-forward broadcast bite.
 * Each bundles its own tonal curve, saturation, gentle compression and
 * time smear, and the two channels are mismatched slightly, like real
 * hardware. Drive scales the saturation, tone tilts darker or brighter,
 * mix blends with dry. Stereo in, stereo out.
 *
 * Topology, per channel unless noted: three-band EQ (low shelf, peak,
 * high shelf; each channel's corner frequencies detuned by the preset's
 * component tolerance) → 2× oversampled biased tanh, small-signal unity
 * → ~8 Hz DC blocker → stereo-linked soft-knee compressor (6 dB knee,
 * 100 Hz highpassed sidechain, fixed makeup) → convolution with the
 * preset's short impulse response → tilt EQ (complementary shelves at
 * 250 Hz and 2.5 kHz) → mix against dry delayed one sample to match the
 * oversampler.
 *
 * Memory: the six impulse responses and the convolution history live in
 * memory you provide; ask bk_bus_color_memory_size() (about 4 KB at
 * 44.1 kHz). Impulse responses are regenerated for the host rate so
 * their time shape holds.
 *
 * References:
 *   R. Bristow-Johnson, "Cookbook formulae for audio EQ biquad filter
 *   coefficients" (EQ, tilt and decimation filters).
 *
 * Example:
 *   size_t size = bk_bus_color_memory_size(48000.0f);
 *   bk_bus_color c;
 *   bk_bus_color_init(&c, 48000.0f, malloc(size), size);
 *   bk_bus_color_set_param(&c, BK_BUS_COLOR_PRESET, BK_BUS_COLOR_FELT);
 *   bk_bus_color_process(&c, in_l, in_r, out_l, out_r, n);
 */
#ifndef BEKKR_BUS_COLOR_H
#define BEKKR_BUS_COLOR_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_bus_color_param {
    BK_BUS_COLOR_PRESET = 0,  /* enum bk_bus_color_preset, default velvet */
    BK_BUS_COLOR_DRIVE,       /* 0 .. 1, default 0.3: saturation amount */
    BK_BUS_COLOR_TONE,        /* dB, -4 .. 4, default 0: tilt dark .. bright */
    BK_BUS_COLOR_MIX,         /* 0 .. 1 (dry .. wet), default 1 */
    BK_BUS_COLOR_NUM_PARAMS
} bk_bus_color_param;

typedef enum bk_bus_color_preset {
    BK_BUS_COLOR_VELVET = 0,
    BK_BUS_COLOR_FELT,
    BK_BUS_COLOR_LACQUER,
    BK_BUS_COLOR_BRONZE,
    BK_BUS_COLOR_LINEN,
    BK_BUS_COLOR_SLATE,
    BK_BUS_COLOR_NUM_PRESETS
} bk_bus_color_preset;

typedef struct bk_bus_color {
    float  params[BK_BUS_COLOR_NUM_PARAMS];
    double sample_rate;
    /* derived from the preset */
    double eq_c[2][3][5];                  /* biquads [ch][band] */
    double thr_db, makeup_db;              /* compressor */
    double comp_atk[BK_BUS_COLOR_NUM_PRESETS], comp_rel[BK_BUS_COLOR_NUM_PRESETS];
    /* derived from tone */
    double tilt_c[2][5];                   /* biquads [low, high] */
    /* fixed at init */
    double lp[5];                          /* oversampler decimation lowpass */
    double dc_pole, sc_hp_a;
    const float *ir[BK_BUS_COLOR_NUM_PRESETS];
    int    ir_len[BK_BUS_COLOR_NUM_PRESETS];
    float *conv[2];
    int    conv_len;
    /* state */
    double eq_s[2][3][2];                  /* [ch][band] */
    double tilt_s[2][2][2];                /* [ch][low, high] */
    double os_hist[2][3], os_lp[2][2];
    double dc_x[2], dc_y[2];
    double sc_x[2], sc_y[2];
    double comp_env;
    double dry_z[2];
    int    conv_pos[2];
} bk_bus_color;

size_t bk_bus_color_memory_size(float sample_rate);
bk_status bk_bus_color_init(bk_bus_color *c, float sample_rate, void *memory, size_t memory_size);
void  bk_bus_color_reset(bk_bus_color *c);
void  bk_bus_color_set_param(bk_bus_color *c, int param, float value);
float bk_bus_color_get_param(const bk_bus_color *c, int param);
/* One stereo frame, in place. */
void  bk_bus_color_tick(bk_bus_color *c, float *l, float *r);
void  bk_bus_color_process(bk_bus_color *c, const float *in_l, const float *in_r,
                           float *out_l, float *out_r, int frames);

extern const bk_unit_class bk_bus_color_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_BUS_COLOR_H */
