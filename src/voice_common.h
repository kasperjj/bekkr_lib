/*
 * Private helpers shared by the voice units (saw_stack, sub_osc,
 * pulse_osc, phase_distortion, fm_voice, additive, formant_osc, noise,
 * plucked_string, bowed_string, blown_pipe). Not installed.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#ifndef BEKKR_VOICE_COMMON_H
#define BEKKR_VOICE_COMMON_H

#include <string.h>

#include "internal.h"

/* ── Pitch ────────────────────────────────────────────────────────── */

/* Semitones → frequency multiplier. Exactly 1 at 0. */
static inline double voice_semitones(double st) {
    return (st == 0.0) ? 1.0 : pow(2.0, st / 12.0);
}

/* Portamento: one-pole glide of `freq` toward `target`. `coef` == 0
 * means "no glide": snap exactly. */
static inline double voice_glide(double freq, double target, double coef) {
    if (coef <= 0.0) return target;
    return freq + (target - freq) * coef;
}

/* Glide time constant (s) → per-sample coefficient; 0 → no glide. */
static inline double voice_glide_coef(double tau, double sample_rate) {
    return (tau <= 0.0) ? 0.0 : bk_onepole_tau(tau, sample_rate);
}

/* ── Waveguide building blocks (bowed_string, blown_pipe) ─────────────
 *
 * A digital waveguide is delay lines (travelling waves) joined at
 * scattering junctions and terminated by lossy reflections (Smith,
 * "Physical modeling using digital waveguides", CMJ 16(4), 1992). */

/* Longest delay line at 44.1 kHz, in samples: one period of the lowest
 * note (≈ 10.8 Hz), so every pitch in the documented range fits. */
#define VOICE_WG_LEN_REF 4096

/* Fractional delay line: write one sample per tick, read any delay of
 * 1 .. len − 2 samples with linear interpolation (smooth under
 * modulation, so the delay can follow bends and legato note changes).
 * The struct is public (it lives in the unit structs), hence the guard
 * repeated in each header that embeds it. */
#ifndef BK_VOICE_DELAY_DEFINED
#define BK_VOICE_DELAY_DEFINED
typedef struct bk_voice_delay {
    float *buf;
    int    len;
    int    w;      /* next write index */
} bk_voice_delay;
#endif

static inline int voice_delay_len(double sample_rate) {
    return bk_scale_len(VOICE_WG_LEN_REF, sample_rate) + 4;
}

static inline void voice_delay_clear(bk_voice_delay *d) {
    memset(d->buf, 0, (size_t)d->len * sizeof(float));
    d->w = 0;
}

static inline void voice_delay_write(bk_voice_delay *d, double x) {
    d->buf[d->w] = (float)x;
    if (++d->w >= d->len) d->w = 0;
}

/* The sample written `delay` writes ago (1 = the latest), interpolated.
 * `delay` is clamped to 1 .. len − 2. */
static inline double voice_delay_read(const bk_voice_delay *d, double delay) {
    if (delay < 1.0) delay = 1.0;
    if (delay > (double)(d->len - 2)) delay = (double)(d->len - 2);
    int i = (int)delay;
    double f = delay - (double)i;
    int a = d->w - i;     if (a < 0) a += d->len;
    int b = a - 1;        if (b < 0) b += d->len;
    return (double)d->buf[a] + f * ((double)d->buf[b] - (double)d->buf[a]);
}

/* Magnitude and phase delay (in samples; negative = a lead) at `hz` of
 * the first-order section (b0 + b1 z⁻¹) / (1 + a1 z⁻¹). Loop filters'
 * delays are subtracted from the delay lines so a loop sounds at the
 * intended pitch; magnitudes give its loss per round trip. */
static inline void voice_first_order(double b0, double b1, double a1, double hz,
                                     double sample_rate, double *mag, double *delay) {
    double w = BK_TWO_PI * hz / sample_rate, c = cos(w), s = sin(w);
    double nr = b0 + b1 * c, ni = -b1 * s;
    double dr = 1.0 + a1 * c, di = -a1 * s;
    *mag = sqrt((nr * nr + ni * ni) / (dr * dr + di * di));
    *delay = (w > 0.0) ? -(atan2(ni, nr) - atan2(di, dr)) / w : 0.0;
}

/* The one-pole lowpass y += b · (x − y) as a first-order section. */
static inline void voice_onepole_response(double b, double hz, double sample_rate,
                                          double *mag, double *delay) {
    voice_first_order(b, 0.0, b - 1.0, hz, sample_rate, mag, delay);
}

/* ── Idle detection ───────────────────────────────────────────────────
 *
 * Waveguide voices have no envelope floor: their loops decay
 * exponentially forever. They count as idle once nothing drives them and
 * the loop signal has stayed below VOICE_SILENT (-100 dBFS) for `span`
 * samples in a row, at least one full trip round the loop, so nothing
 * louder is still circulating. Returns the updated run length, saturating
 * at `span`. */
#define VOICE_SILENT 1e-5

static inline int voice_quiet_update(int quiet, double level, int span) {
    if (!(level < VOICE_SILENT)) return 0;
    return quiet < span ? quiet + 1 : span;
}

/* Gain per pass of a loop of `period` samples that decays by 60 dB in
 * `t60` seconds. */
static inline double voice_t60_gain(double period, double t60, double sample_rate) {
    return pow(10.0, -3.0 * period / (t60 * sample_rate));
}

#endif /* BEKKR_VOICE_COMMON_H */
