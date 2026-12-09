/*
 * Composition tools — see include/bekkr/compose.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include <math.h>
#include <stdlib.h>

#include "dsp_rng.h"
#include "bekkr/compose.h"

#define MAX_STEPS 1024

/* The place's step range, or 0 if it is unusable. */
static int place_range(const bk_sequence *s, const bk_seq_place *pl, double *start, double *end) {
    if (!s || !pl || !(pl->step > 0.0) || !(pl->gate > 0.0) || !isfinite(pl->start) ||
        !(pl->start >= 0.0) || !isfinite(pl->step) || !isfinite(pl->gate))
        return 0;
    *start = pl->start;
    *end = pl->end > pl->start && isfinite(pl->end) ? pl->end : bk_sequence_length(s);
    return *end > *start;
}

/* Step k's start, or a negative value past the end. */
static double step_at(const bk_seq_place *pl, double start, double end, long k) {
    double t = start + (double)k * pl->step;
    return t < end - 1e-9 ? t : -1.0;
}

static bk_status add(bk_sequence *s, const bk_seq_place *pl, double t, float key) {
    return bk_sequence_add_note(s, t, pl->step * pl->gate, key, pl->velocity, pl->target);
}

/* ── Rhythm ───────────────────────────────────────────────────────── */

int bk_euclid(int *hits, int steps, int pulses, int rotation) {
    if (!hits || steps < 1 || steps > MAX_STEPS) return -1;
    if (pulses < 0) pulses = 0;
    if (pulses > steps) pulses = steps;
    int r = rotation % steps;
    if (r < 0) r += steps;
    for (int i = 0; i < steps; i++)   /* evenly spread: the Bresenham line */
        hits[(i + r) % steps] = (int)(((long)i * pulses) % steps) < pulses;
    return pulses;
}

bk_status bk_seq_rhythm(bk_sequence *s, const int *hits, int steps, const bk_seq_place *pl,
                        float key) {
    double start, end;
    if (!hits || steps < 1 || !place_range(s, pl, &start, &end)) return BK_ERR_ARGUMENT;
    double t;
    for (long k = 0; (t = step_at(pl, start, end, k)) >= 0.0; k++) {
        if (!hits[k % steps]) continue;
        bk_status st = add(s, pl, t, key);
        if (st != BK_OK) return st;
    }
    return BK_OK;
}

bk_status bk_seq_euclid(bk_sequence *s, int steps, int pulses, int rotation,
                        const bk_seq_place *pl, float key) {
    int hits[MAX_STEPS];
    if (bk_euclid(hits, steps, pulses, rotation) < 0) return BK_ERR_ARGUMENT;
    return bk_seq_rhythm(s, hits, steps, pl, key);
}

/* ── Melody and harmony ───────────────────────────────────────────── */

bk_status bk_seq_arpeggio(bk_sequence *s, const int *chord, int n, bk_arp_pattern pattern,
                          int octaves, const bk_seq_place *pl, uint32_t seed) {
    double start, end;
    if (!chord || n < 1 || n > BK_HARMONY_MAX_NOTES || octaves < 1 || octaves > 10 ||
        !place_range(s, pl, &start, &end))
        return BK_ERR_ARGUMENT;
    int tones[BK_HARMONY_MAX_NOTES * 10 * 2];
    int nt = 0;
    for (int o = 0; o < octaves; o++)
        for (int i = 0; i < n; i++)
            tones[nt++] = pattern == BK_ARP_AS_GIVEN ? chord[i] + 12 * o
                                                     : bk_chord_tone(chord, n, o * n + i);
    if (pattern == BK_ARP_DOWN) {
        for (int i = 0; i < nt / 2; i++) { int x = tones[i]; tones[i] = tones[nt - 1 - i]; tones[nt - 1 - i] = x; }
    } else if (pattern == BK_ARP_UP_DOWN) {
        for (int i = nt - 2; i >= 1; i--) tones[nt + (nt - 2 - i)] = tones[i];
        if (nt > 2) nt = 2 * nt - 2;
    }
    uint32_t rng = dsp_rng_seed(seed);
    double t;
    for (long k = 0; (t = step_at(pl, start, end, k)) >= 0.0; k++) {
        int tone = pattern == BK_ARP_RANDOM ? tones[dsp_rng_u32(&rng) % (uint32_t)nt]
                                            : tones[k % nt];
        bk_status st = add(s, pl, t, (float)tone);
        if (st != BK_OK) return st;
    }
    return BK_OK;
}

bk_status bk_seq_progression(bk_sequence *s, int key, bk_scale scale, const int *degrees, int n,
                             int size, int octave, bk_voicing voicing, int voice_lead,
                             const bk_seq_place *pl) {
    double start, end;
    if (!degrees || n < 1 || !place_range(s, pl, &start, &end)) return BK_ERR_ARGUMENT;
    int prev[BK_HARMONY_MAX_NOTES];
    int nprev = 0;
    double t;
    for (long k = 0; (t = step_at(pl, start, end, k)) >= 0.0; k++) {
        int notes[BK_HARMONY_MAX_NOTES], voiced[BK_HARMONY_MAX_NOTES];
        int nn = bk_chord_diatonic(key, scale, degrees[k % n], size, octave, notes, BK_HARMONY_MAX_NOTES);
        if (nn < 1) return BK_ERR_ARGUMENT;
        int nv;
        if (voice_lead && nprev > 0) {
            float cur[BK_HARMONY_MAX_NOTES];
            for (int i = 0; i < nprev; i++) cur[i] = (float)prev[i];
            nv = bk_voice_lead_nearest(cur, nprev, notes, nn, voiced);
        } else {
            nv = bk_chord_voice(notes, nn, voicing, 0, voiced, BK_HARMONY_MAX_NOTES);
        }
        for (int i = 0; i < nv; i++) {
            bk_status st = add(s, pl, t, (float)voiced[i]);
            if (st != BK_OK) return st;
            prev[i] = voiced[i];
        }
        nprev = nv;
        bk_harmony h;
        h.key = key;
        h.scale = (int)scale;
        h.chord_size = nn < BK_HARMONY_MAX_CHORD ? nn : BK_HARMONY_MAX_CHORD;
        for (int i = 0; i < h.chord_size; i++) h.chord[i] = notes[i];
        bk_status st = bk_sequence_add_harmony(s, t, &h);
        if (st != BK_OK) return st;
    }
    return BK_OK;
}

bk_status bk_seq_walk(bk_sequence *s, int key, bk_scale scale, int octave, int low, int high,
                      int max_step, const int *hits, int steps, const bk_seq_place *pl,
                      uint32_t seed) {
    double start, end;
    if (low > high || max_step < 0 || (hits && steps < 1) || !place_range(s, pl, &start, &end))
        return BK_ERR_ARGUMENT;
    uint32_t rng = dsp_rng_seed(seed);
    int d = 0 < low ? low : 0 > high ? high : 0;
    double t;
    for (long k = 0; (t = step_at(pl, start, end, k)) >= 0.0; k++) {
        if (hits && !hits[k % steps]) continue;
        bk_status st = add(s, pl, t, (float)bk_scale_note(key, scale, d, octave));
        if (st != BK_OK) return st;
        if (max_step > 0 && high > low) {
            d += (int)(dsp_rng_u32(&rng) % (uint32_t)(2 * max_step + 1)) - max_step;
            while (d < low || d > high) d = d < low ? 2 * low - d : 2 * high - d;   /* reflect */
        }
    }
    return BK_OK;
}

/* ── Transforms ───────────────────────────────────────────────────── */

static double wrap(double t, double len) {
    t -= floor(t / len) * len;
    return t < len ? t : 0.0;
}

static float clamp01(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }

void bk_seq_transpose(bk_sequence *s, float semitones) {
    if (!(semitones == semitones)) return;
    bk_seq_note *n = bk_sequence_notes(s);
    for (int i = 0; i < bk_sequence_num_notes(s); i++) n[i].key += semitones;
}

void bk_seq_transpose_scale(bk_sequence *s, int key, bk_scale scale, int degrees) {
    bk_seq_note *n = bk_sequence_notes(s);
    for (int i = 0; i < bk_sequence_num_notes(s); i++) {
        int snapped = bk_scale_quantize(n[i].key, key, scale);
        int d = (int)floor((double)(snapped - key) / 12.0) * 7;   /* near; then exact */
        while (bk_scale_note(key, scale, d, -1) < snapped) d++;
        while (bk_scale_note(key, scale, d, -1) > snapped) d--;
        n[i].key = (float)bk_scale_note(key, scale, d + degrees, -1);
    }
}

void bk_seq_quantize(bk_sequence *s, double grid, float strength) {
    if (!(grid > 0.0) || !(strength == strength)) return;
    double len = bk_sequence_length(s), k = (double)clamp01(strength);
    bk_seq_note *n = bk_sequence_notes(s);
    for (int i = 0; i < bk_sequence_num_notes(s); i++) {
        double q = floor(n[i].start / grid + 0.5) * grid;
        n[i].start = wrap(n[i].start + (q - n[i].start) * k, len);
    }
    bk_sequence_sort(s);
}

void bk_seq_swing(bk_sequence *s, double grid, float amount) {
    if (!(grid > 0.0) || !(amount == amount)) return;
    double len = bk_sequence_length(s);
    bk_seq_note *n = bk_sequence_notes(s);
    for (int i = 0; i < bk_sequence_num_notes(s); i++) {
        long step = (long)floor(n[i].start / grid + 0.5);
        if (step % 2 != 0) n[i].start = wrap(n[i].start + (double)amount * grid / 3.0, len);
    }
    bk_sequence_sort(s);
}

void bk_seq_humanize(bk_sequence *s, double timing, float velocity, uint32_t seed) {
    if (!(timing >= 0.0) || !(velocity >= 0.0f)) return;
    uint32_t rng = dsp_rng_seed(seed);
    double len = bk_sequence_length(s);
    bk_seq_note *n = bk_sequence_notes(s);
    for (int i = 0; i < bk_sequence_num_notes(s); i++) {
        double dt = dsp_rng_bipolar(&rng) * timing;
        double dv = dsp_rng_bipolar(&rng) * (double)velocity;
        n[i].start = wrap(n[i].start + dt, len);
        n[i].velocity = clamp01((float)((double)n[i].velocity * (1.0 + dv)));
    }
    bk_sequence_sort(s);
}

void bk_seq_thin(bk_sequence *s, float keep, uint32_t seed) {
    if (!(keep == keep)) return;
    uint32_t rng = dsp_rng_seed(seed);
    for (int i = 0; i < bk_sequence_num_notes(s); ) {
        if (dsp_rng_unit(&rng) >= (double)keep) bk_sequence_remove_note(s, i);
        else i++;
    }
}

void bk_seq_velocity(bk_sequence *s, float scale, float offset) {
    if (!(scale == scale) || !(offset == offset)) return;
    bk_seq_note *n = bk_sequence_notes(s);
    for (int i = 0; i < bk_sequence_num_notes(s); i++)
        n[i].velocity = clamp01(n[i].velocity * scale + offset);
}

/* ── Automation ───────────────────────────────────────────────────── */

bk_status bk_seq_ramp(bk_sequence *s, int lane, double start, double end, float from, float to,
                      bk_seq_curve curve) {
    if (!(end > start)) return BK_ERR_ARGUMENT;
    bk_status st = bk_sequence_add_point(s, lane, start, from, curve);
    return st != BK_OK ? st : bk_sequence_add_point(s, lane, end, to, BK_SEQ_STEP);
}

bk_status bk_seq_lane_wave(bk_sequence *s, int lane, bk_seq_wave wave, double start, double end,
                           double period, float lo, float hi, uint32_t seed) {
    if (!s || !(period > 0.0) || !(end > start) || !(start >= 0.0) || !isfinite(end) ||
        !(lo == lo) || !(hi == hi) || (end - start) / period > 1e6)
        return BK_ERR_ARGUMENT;
    uint32_t rng = dsp_rng_seed(seed);
    bk_status st = BK_OK;
    if (wave == BK_SEQ_WAVE_SINE || wave == BK_SEQ_WAVE_TRIANGLE) {
        /* extremes every half period; eased halves of a cosine are exact */
        bk_seq_curve c = wave == BK_SEQ_WAVE_SINE ? BK_SEQ_SMOOTH : BK_SEQ_LINEAR;
        for (long k = 0; st == BK_OK; k++) {
            double t = start + (double)k * period * 0.5;
            if (t > end + 1e-9) break;
            st = bk_sequence_add_point(s, lane, t, k % 2 ? hi : lo, c);
        }
    } else if (wave == BK_SEQ_WAVE_SAW) {
        for (long k = 0; st == BK_OK; k++) {
            double t = start + (double)k * period;
            if (t >= end - 1e-9) break;
            double top = t + period < end ? t + period - 1e-6 : end;
            float v = (float)((double)lo + ((double)hi - lo) * (top - t) / period);
            st = bk_sequence_add_point(s, lane, t, lo, BK_SEQ_LINEAR);
            if (st == BK_OK) st = bk_sequence_add_point(s, lane, top, v, BK_SEQ_STEP);
        }
    } else {
        bk_seq_curve c = wave == BK_SEQ_WAVE_RANDOM_SMOOTH ? BK_SEQ_SMOOTH : BK_SEQ_STEP;
        for (long k = 0; st == BK_OK; k++) {
            double t = start + (double)k * period;
            if (t > end + 1e-9) break;
            float v = (float)((double)lo + ((double)hi - lo) * dsp_rng_unit(&rng));
            st = bk_sequence_add_point(s, lane, t, v, c);
        }
    }
    return st;
}
