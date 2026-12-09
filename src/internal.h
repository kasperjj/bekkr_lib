/*
 * Private helpers shared between unit implementations. Not installed.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#ifndef BEKKR_INTERNAL_H
#define BEKKR_INTERNAL_H

#include <math.h>
#include <stddef.h>
#include <stdint.h>

#include "bekkr/core.h"

#define BK_PI     3.14159265358979323846
#define BK_TWO_PI 6.28318530717958647692

/* Many voicings were tuned by ear at 44.1 kHz. Constants expressed in
 * samples or as per-sample coefficients are rescaled from this rate so
 * units sound the same at any sample rate. */
#define BK_REF_RATE 44100.0

static inline double bk_clampd(double x, double lo, double hi) {
    return x < lo ? lo : (x > hi ? hi : x);
}

/* Note contract (see bk_unit_class.note_off): nonzero when frequencies
 * `a` and `b` name the same note, within a relative 1e-4. */
static inline int bk_same_note(double a, double b) {
    if (a == b) return 1;
    if (!(b != 0.0)) return 0;
    return fabs(a / b - 1.0) < 1e-4;
}

/* Clamp `v` into a param's range, rounding for discrete types. */
float bk_param_sanitize(const bk_param_info *info, float v);

/* The notes a container has sent a unit and not yet released, so
 * all-notes-off can release them through the unit's own note_off.
 * Remembers the 32 most recent. */
#define BK_HELD_NOTES 32
typedef struct { float note[BK_HELD_NOTES]; int count; } bk_held_notes;

static inline void bk_held_add(bk_held_notes *h, float hz) {
    if (!(hz > 0.0f)) return;
    for (int i = 0; i < h->count; i++) if (bk_same_note(h->note[i], hz)) return;
    if (h->count == BK_HELD_NOTES) {   /* full: forget the oldest */
        for (int i = 1; i < BK_HELD_NOTES; i++) h->note[i - 1] = h->note[i];
        h->count--;
    }
    h->note[h->count++] = hz;
}

static inline void bk_held_remove(bk_held_notes *h, float hz) {
    for (int i = 0; i < h->count; i++)
        if (bk_same_note(h->note[i], hz)) {
            for (int k = i + 1; k < h->count; k++) h->note[k - 1] = h->note[k];
            h->count--;
            return;
        }
}

/* Should a unit whose own beat clock reads `own` (advancing `beat_inc`
 * per sample) jump to the host's `host` beat? Not when they agree to
 * within two samples: re-syncing to a hair behind a step boundary the
 * unit already crossed would fire the step twice. */
static inline int bk_transport_off_grid(double own, double host, double beat_inc) {
    double d = own - host;
    if (d < 0.0) d = -d;
    return !(d <= 2.0 * beat_inc + 1e-9);
}

/* One-pole smoothing coefficient for time constant `tau` seconds. */
static inline double bk_onepole_tau(double tau, double sample_rate) {
    return 1.0 - exp(-1.0 / (tau * sample_rate));
}

/* One-pole lowpass coefficient for cutoff `hz`. */
static inline double bk_onepole_hz(double hz, double sample_rate) {
    return 1.0 - exp(-BK_TWO_PI * hz / sample_rate);
}

/* A one-pole coefficient `a` tuned at BK_REF_RATE (y += a·(x − y)),
 * converted to the coefficient with the same time constant at
 * `sample_rate`. */
static inline double bk_onepole_rescale(double a, double sample_rate) {
    if (a >= 1.0) return 1.0;
    return 1.0 - pow(1.0 - a, BK_REF_RATE / sample_rate);
}

/* A length in samples at BK_REF_RATE, rescaled to `sample_rate`. */
static inline int bk_scale_len(double len_at_ref, double sample_rate) {
    int n = (int)(len_at_ref * sample_rate / BK_REF_RATE + 0.5);
    return n < 1 ? 1 : n;
}

/* PolyBLEP residual for a unit-amplitude step at phase 0, phase
 * increment `dt`. Subtract at a falling edge, add at a rising one.
 * (Välimäki & Huovilainen 2007.) */
static inline double bk_polyblep(double t, double dt) {
    if (t < dt) {
        t /= dt;
        return t + t - t * t - 1.0;
    } else if (t > 1.0 - dt) {
        t = (t - 1.0) / dt;
        return t * t + t + t + 1.0;
    }
    return 0.0;
}

/* 4-point, 3rd-order Hermite read from a circular buffer at fractional
 * position `pos` (0 <= pos < len). */
static inline double bk_ring_hermite(const float *buf, int len, double pos) {
    int i1 = (int)pos;
    double f = pos - (double)i1;
    int i0 = i1 - 1; if (i0 < 0) i0 += len;
    int i2 = i1 + 1; if (i2 >= len) i2 -= len;
    int i3 = i2 + 1; if (i3 >= len) i3 -= len;
    double y0 = (double)buf[i0], y1 = (double)buf[i1];
    double y2 = (double)buf[i2], y3 = (double)buf[i3];
    double c1 = 0.5 * (y2 - y0);
    double c2 = y0 - 2.5 * y1 + 2.0 * y2 - 0.5 * y3;
    double c3 = 0.5 * (y3 - y0) + 1.5 * (y1 - y2);
    return ((c3 * f + c2) * f + c1) * f + y1;
}

/* Carve `bytes` (rounded up to 16-byte alignment) off a memory block.
 * Returns NULL when the block is exhausted. */
typedef struct bk_arena {
    unsigned char *ptr;
    size_t left;
} bk_arena;

static inline size_t bk_align16(size_t n) { return (n + 15u) & ~(size_t)15u; }

static inline void *bk_arena_take(bk_arena *a, size_t bytes) {
    size_t n = bk_align16(bytes);
    if (n > a->left) return NULL;
    void *p = a->ptr;
    a->ptr += n;
    a->left -= n;
    return p;
}

#endif /* BEKKR_INTERNAL_H */
