/*
 * Meters: readings for display, safe to take from another thread.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Meters run on the audio thread, inside process(), and publish a
 * snapshot every few milliseconds. Any thread may read the latest
 * snapshot with the *_read() calls: a read never blocks the audio thread
 * and never sees a half-written snapshot (it retries instead). Readings
 * are in dB, ready to draw; silence reads BK_METER_FLOOR_DB, never -inf.
 *
 * Ballistics (rise, fall, hold, averaging) are computed at audio rate,
 * so a reading looks the same however often it is taken. Values marked
 * "since reset" latch until a reset, which any thread may request; the
 * audio thread carries it out at its next block.
 *
 * Stereo readings are [0] left, [1] right.
 *
 * bk_level_meter is the level meter's engine, embedded in units (the
 * level_meter unit, every bk_channel). Use it directly only to meter a
 * signal of your own on the audio thread.
 */
#ifndef BEKKR_METER_H
#define BEKKR_METER_H

#include <stdint.h>

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The reading of silence, in dB. */
#define BK_METER_FLOOR_DB (-120.0f)

/* When a reading was taken. */
typedef struct bk_meter_stamp {
    uint64_t frames;       /* samples metered when the snapshot was published */
    uint32_t sequence;     /* snapshots published so far */
} bk_meter_stamp;

typedef struct bk_level_reading {
    float peak[2];         /* dBFS: sample peak, instant rise, falls at the set rate */
    float peak_hold[2];    /* dBFS: highest recent peak, held for the hold time */
    float rms[2];          /* dBFS: RMS averaged over the window */
    float max_peak[2];     /* dBFS: highest peak since reset (starting from the needle at the reset) */
    uint32_t clips[2];     /* samples at or over the clip level since reset */
} bk_level_reading;

/* Stereo image, from the level meter's averaging window. */
typedef struct bk_stereo_reading {
    float correlation;     /* -1 (opposite) .. 0 (unrelated) .. 1 (mono); 0 in silence */
    float balance;         /* dB, right minus left RMS; 0 in silence */
} bk_stereo_reading;

/* Gain reduction of a dynamics unit, in dB (0 or negative). */
typedef struct bk_dynamics_reading {
    float gain_reduction;      /* dB, deepest over the last snapshot interval */
    float max_gain_reduction;  /* dB, deepest since reset */
} bk_dynamics_reading;

/* Level meter ballistics. */
typedef struct bk_level_ballistics {
    float fall;            /* dB/s the peak falls at, 1 .. 200 (default 20) */
    float hold;            /* s a peak is held, 0 .. 10 (default 1.5) */
    float window;          /* s RMS averaging time constant, 0.01 .. 3 (default 0.3) */
    float clip;            /* dBFS at or over which a sample counts as a clip, -20 .. 6 (default 0) */
} bk_level_ballistics;

#define BK_LEVEL_BALLISTICS_DEFAULT { 20.0f, 1.5f, 0.3f, 0.0f }

/* Internal: one published snapshot, in linear terms. */
typedef struct bk_level_snapshot {
    uint64_t frames;
    float peak[2], hold[2], mean_square[2], max[2], cross;
    uint32_t clips[2];
} bk_level_snapshot;

typedef struct bk_level_meter {
    bk_level_ballistics ballistics;
    double sample_rate;
    float  fall_mul, rms_coef, clip_level;
    int32_t hold_samples;
    float  peak[2], hold[2], mean_square[2], max[2], cross;
    int32_t hold_left[2];
    uint32_t clips[2];
    uint64_t frames;
    int32_t until_publish;
    uint32_t reset_seen;
    volatile uint32_t reset_request;   /* written by readers */
    volatile uint32_t sequence;        /* odd while publishing */
    bk_level_snapshot snap;
} bk_level_meter;

void bk_level_meter_init(bk_level_meter *m, float sample_rate);
void bk_level_meter_set_ballistics(bk_level_meter *m, const bk_level_ballistics *b);
/* Clears everything, latched values included (audio thread). */
void bk_level_meter_clear(bk_level_meter *m);
/* Meters a block; r may be NULL for a mono signal. */
void bk_level_meter_process(bk_level_meter *m, const float *l, const float *r, int frames);
/* Meters one stereo sample. */
void bk_level_meter_tick(bk_level_meter *m, float l, float r);
/* Latest snapshot (any thread). stamp may be NULL. */
void bk_level_meter_read(const bk_level_meter *m, bk_meter_stamp *stamp, bk_level_reading *out);
/* Stereo correlation and balance from the latest snapshot (any thread). */
void bk_level_meter_read_stereo(const bk_level_meter *m, bk_meter_stamp *stamp,
                                bk_stereo_reading *out);
/* Asks the audio thread to clear the "since reset" values (any thread). */
void bk_level_meter_request_reset(bk_level_meter *m);

/* ── Gain reduction ───────────────────────────────────────────────── */

typedef struct bk_gr_meter {
    double sample_rate;
    float  deepest_db;      /* reduction (positive dB) in this interval */
    float  lowest_gain;     /* or as a linear gain, from units that work in gain */
    float  max_db;          /* reduction since reset */
    int32_t until_publish;
    uint64_t frames;
    uint32_t reset_seen;
    volatile uint32_t reset_request;
    volatile uint32_t sequence;
    uint64_t snap_frames;
    float  snap_now, snap_max;
} bk_gr_meter;

void bk_gr_meter_init(bk_gr_meter *m, float sample_rate);
void bk_gr_meter_clear(bk_gr_meter *m);
/* One sample's reduction in dB (positive: turned down), or as a linear
 * gain (1: untouched). Audio thread. */
void bk_gr_meter_tick_db(bk_gr_meter *m, float reduction_db);
void bk_gr_meter_tick_gain(bk_gr_meter *m, float gain);
void bk_gr_meter_read(const bk_gr_meter *m, bk_meter_stamp *stamp, bk_dynamics_reading *out);
void bk_gr_meter_request_reset(bk_gr_meter *m);

/* ── Loudness (ITU-R BS.1770-4, EBU R 128) ───────────────────────── */

typedef struct bk_loudness_reading {
    float momentary;       /* LUFS, 400 ms window */
    float short_term;      /* LUFS, 3 s window */
    float integrated;      /* LUFS, gated, since reset */
    float range;           /* LU, loudness range (EBU Tech 3342) since reset; 0 until known */
    float true_peak[2];    /* dBTP, 4x oversampled, highest since reset */
    float max_momentary;   /* LUFS, since reset */
    float max_short_term;  /* LUFS, since reset */
} bk_loudness_reading;

#define BK_LOUDNESS_BINS 800      /* -70 .. +10 LUFS in 0.1 LU steps */
#define BK_LOUDNESS_BLOCKS 30     /* 100 ms blocks in the 3 s window */
#define BK_TRUE_PEAK_TAPS 16      /* per phase of the 4x interpolator */

typedef struct bk_loudness_snapshot {
    uint64_t frames;
    float momentary, short_term, integrated, range, max_momentary, max_short_term;
    float true_peak[2];   /* linear */
} bk_loudness_snapshot;

typedef struct bk_loudness_meter {
    double sample_rate;
    double pre_c[5], rlb_c[5], pre_s[2][2], rlb_s[2][2];
    int32_t block_len, block_pos;
    double block_acc;
    double blocks[BK_LOUDNESS_BLOCKS];
    int32_t blocks_filled, block_head;
    float  tp_coef[4][BK_TRUE_PEAK_TAPS];
    float  tp_hist[2][BK_TRUE_PEAK_TAPS];
    int32_t tp_pos;
    float  tp_max[2];
    uint32_t gate_count[BK_LOUDNESS_BINS];   /* 400 ms blocks, for integrated */
    double gate_energy[BK_LOUDNESS_BINS];
    double gate_sum; uint32_t gate_n;
    uint32_t range_count[BK_LOUDNESS_BINS];  /* 3 s values, for loudness range */
    double range_sum; uint32_t range_n;
    float momentary, short_term, integrated, range, max_momentary, max_short_term;
    uint64_t frames;
    uint32_t reset_seen;
    volatile uint32_t reset_request;
    volatile uint32_t sequence;
    bk_loudness_snapshot snap;
} bk_loudness_meter;

/* sample_rate: Hz. The meter takes stereo (or mono with r NULL). */
void bk_loudness_meter_init(bk_loudness_meter *m, float sample_rate);
void bk_loudness_meter_clear(bk_loudness_meter *m);
void bk_loudness_meter_process(bk_loudness_meter *m, const float *l, const float *r, int frames);
/* Any thread. Values not yet measurable (the first 400 ms, 3 s, or no
 * block above the gate) read BK_METER_FLOOR_DB; range reads 0. */
void bk_loudness_meter_read(const bk_loudness_meter *m, bk_meter_stamp *stamp,
                            bk_loudness_reading *out);
void bk_loudness_meter_request_reset(bk_loudness_meter *m);

/* Linear helpers for meter values: the floor for anything at or below
 * it. */
float bk_meter_db(float amplitude);

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_METER_H */
