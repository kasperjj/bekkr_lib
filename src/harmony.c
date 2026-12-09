/*
 * bekkr — harmony helpers. See include/bekkr/harmony.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include "bekkr/harmony.h"

#include <math.h>

/* ── Small integer helpers ────────────────────────────────────────── */

/* Floor division and matching non-negative remainder for b > 0. */
static int floor_div(int a, int b) {
    int q = a / b;
    if ((a % b) != 0 && a < 0) q--;
    return q;
}

static int pos_mod(int a, int b) {
    int r = a % b;
    return r < 0 ? r + b : r;
}

static void sort_ints(int *a, int n) {
    for (int i = 1; i < n; i++) {
        int v = a[i], j = i - 1;
        while (j >= 0 && a[j] > v) { a[j + 1] = a[j]; j--; }
        a[j + 1] = v;
    }
}

/* Keep notes and pitches in a range where int arithmetic is safe and
 * NaN can't reach a comparison. */
static double sanitize_pitch(double x) {
    if (!(x == x)) return 60.0;
    if (x < -1.0e5) return -1.0e5;
    if (x > 1.0e5) return 1.0e5;
    return x;
}

/* ── Scales ───────────────────────────────────────────────────────── */

static const int scale_steps[BK_SCALE_COUNT][7] = {
    { 0, 2, 4, 5, 7, 9, 11 },   /* major */
    { 0, 2, 3, 5, 7, 8, 10 },   /* natural minor */
    { 0, 2, 3, 5, 7, 9, 10 },   /* dorian */
    { 0, 1, 3, 5, 7, 8, 10 },   /* phrygian */
    { 0, 2, 4, 6, 7, 9, 11 },   /* lydian */
    { 0, 2, 4, 5, 7, 9, 10 },   /* mixolydian */
    { 0, 1, 3, 5, 6, 8, 10 },   /* locrian */
    { 0, 2, 3, 5, 7, 8, 11 },   /* harmonic minor */
    { 0, 2, 3, 5, 7, 9, 11 },   /* melodic minor */
};

static const char *const scale_names[BK_SCALE_COUNT] = {
    "major", "minor", "dorian", "phrygian", "lydian", "mixolydian",
    "locrian", "harmonic minor", "melodic minor",
};

static int valid_scale(bk_scale s) {
    return ((int)s >= 0 && (int)s < BK_SCALE_COUNT) ? (int)s : 0;
}

const char *bk_scale_name(bk_scale s) {
    if ((int)s < 0 || (int)s >= BK_SCALE_COUNT) return NULL;
    return scale_names[s];
}

int bk_scale_interval(bk_scale s, int degree) {
    int o = floor_div(degree, 7);
    return scale_steps[valid_scale(s)][degree - 7 * o] + 12 * o;
}

int bk_scale_note(int key, bk_scale s, int degree, int octave) {
    return 12 * (octave + 1) + pos_mod(key, 12) + bk_scale_interval(s, degree);
}

int bk_scale_contains(int key, bk_scale s, int note) {
    int pc = pos_mod(note - key, 12);
    const int *t = scale_steps[valid_scale(s)];
    for (int i = 0; i < 7; i++)
        if (t[i] == pc) return 1;
    return 0;
}

int bk_scale_quantize(float note, int key, bk_scale s) {
    double x = sanitize_pitch(note);
    int f = (int)floor(x);
    int best = f;
    double best_d = 1e9;
    /* The widest gap in any of the scales is 3 semitones, so the
     * nearest scale note lies within f - 2 .. f + 3. */
    for (int c = f - 3; c <= f + 4; c++) {
        if (!bk_scale_contains(key, s, c)) continue;
        double d = fabs(x - (double)c);
        if (d < best_d) { best_d = d; best = c; }
    }
    return best;
}

/* ── Chord qualities ──────────────────────────────────────────────── */

typedef struct chord_def {
    const char *name;
    int n;
    int iv[5];
} chord_def;

static const chord_def chord_defs[BK_CHORD_QUALITY_COUNT] = {
    { "maj",     3, { 0, 4, 7 } },
    { "min",     3, { 0, 3, 7 } },
    { "7",       4, { 0, 4, 7, 10 } },
    { "maj7",    4, { 0, 4, 7, 11 } },
    { "m7",      4, { 0, 3, 7, 10 } },
    { "dim",     3, { 0, 3, 6 } },
    { "m7b5",    4, { 0, 3, 6, 10 } },
    { "dim7",    4, { 0, 3, 6, 9 } },
    { "aug",     3, { 0, 4, 8 } },
    { "sus2",    3, { 0, 2, 7 } },
    { "sus4",    3, { 0, 5, 7 } },
    { "6",       4, { 0, 4, 7, 9 } },
    { "m6",      4, { 0, 3, 7, 9 } },
    { "add9",    4, { 0, 4, 7, 14 } },
    { "9",       5, { 0, 4, 7, 10, 14 } },
    { "maj9",    5, { 0, 4, 7, 11, 14 } },
    { "m9",      5, { 0, 3, 7, 10, 14 } },
    { "m(maj7)", 4, { 0, 3, 7, 11 } },
    { "maj7#5",  4, { 0, 4, 8, 11 } },
};

static const chord_def *quality_def(bk_chord_quality q) {
    int i = ((int)q >= 0 && (int)q < BK_CHORD_QUALITY_COUNT) ? (int)q : 0;
    return &chord_defs[i];
}

const char *bk_chord_quality_name(bk_chord_quality q) {
    if ((int)q < 0 || (int)q >= BK_CHORD_QUALITY_COUNT) return NULL;
    return chord_defs[q].name;
}

int bk_chord_quality_size(bk_chord_quality q) {
    return quality_def(q)->n;
}

int bk_chord_from_quality(int root_note, bk_chord_quality q, int *out, int max) {
    if (!out || max <= 0) return 0;
    const chord_def *d = quality_def(q);
    int n = d->n < max ? d->n : max;
    for (int i = 0; i < n; i++) out[i] = root_note + d->iv[i];
    return n;
}

/* ── Diatonic chords ──────────────────────────────────────────────── */

static int clamp_size(int size) {
    return size < 1 ? 1 : (size > 7 ? 7 : size);
}

int bk_chord_diatonic(int key, bk_scale s, int degree, int size, int octave,
                      int *out, int max) {
    if (!out || max <= 0) return 0;
    int n = clamp_size(size);
    if (n > max) n = max;
    for (int k = 0; k < n; k++)
        out[k] = bk_scale_note(key, s, degree + 2 * k, octave);
    return n;
}

bk_chord_quality bk_chord_diatonic_quality(bk_scale s, int degree, int size) {
    if (size < 3 || size > 5) return BK_CHORD_NONE;
    int iv[5];
    int root = bk_scale_interval(s, degree);
    for (int k = 0; k < size; k++)
        iv[k] = bk_scale_interval(s, degree + 2 * k) - root;
    for (int q = 0; q < BK_CHORD_QUALITY_COUNT; q++) {
        const chord_def *d = &chord_defs[q];
        if (d->n != size) continue;
        int k = 0;
        while (k < size && d->iv[k] == iv[k]) k++;
        if (k == size) return (bk_chord_quality)q;
    }
    return BK_CHORD_NONE;
}

/* ── Voicings ─────────────────────────────────────────────────────── */

static const char *const voicing_names[BK_VOICING_COUNT] = {
    "close", "spread", "wide", "drop 2", "drop 3",
};

const char *bk_voicing_name(bk_voicing v) {
    if ((int)v < 0 || (int)v >= BK_VOICING_COUNT) return NULL;
    return voicing_names[v];
}

/* Move one note an octave (by `dir` = +1 / -1), keeping `a` sorted. */
static void invert_once(int *a, int n, int dir) {
    if (dir > 0) {
        int v = a[0] + 12;
        int j = 0;
        while (j + 1 < n && a[j + 1] <= v) { a[j] = a[j + 1]; j++; }
        a[j] = v;
    } else {
        int v = a[n - 1] - 12;
        int j = n - 1;
        while (j > 0 && a[j - 1] >= v) { a[j] = a[j - 1]; j--; }
        a[j] = v;
    }
}

int bk_chord_voice(const int *notes, int n, bk_voicing v, int inversion,
                   int *out, int max) {
    if (!out || max <= 0 || !notes || n <= 0) return 0;
    if (n > BK_HARMONY_MAX_NOTES) n = BK_HARMONY_MAX_NOTES;
    if ((int)v < 0 || (int)v >= BK_VOICING_COUNT) v = BK_VOICING_CLOSE;

    int c[BK_HARMONY_MAX_NOTES];
    for (int i = 0; i < n; i++) c[i] = notes[i];
    sort_ints(c, n);

    /* Each full round of n inversions is just an octave shift. */
    int lim = 16 * n;
    if (inversion > lim) inversion = lim;
    if (inversion < -lim) inversion = -lim;
    int rounds = inversion / n, rest = inversion % n;
    for (int i = 0; i < n; i++) c[i] += 12 * rounds;
    for (int k = 0; k < (rest < 0 ? -rest : rest); k++)
        invert_once(c, n, rest > 0 ? 1 : -1);

    int r[BK_HARMONY_MAX_NOTES + 1];
    int m = 0;
    switch (v) {
    case BK_VOICING_SPREAD:
        r[m++] = c[0];
        if (n >= 3) r[m++] = c[2];
        for (int i = 1; i < n; i++)
            if (i != 2) r[m++] = c[i] + 12;
        r[m++] = c[0] + 24;
        break;
    case BK_VOICING_WIDE:
        r[m++] = c[0] - 12;
        if (n >= 3) r[m++] = c[2] - 12;
        for (int i = 1; i < n; i++) r[m++] = c[i];
        if (n < 3) r[m++] = c[0];   /* keep the bass pitch class on top */
        break;
    case BK_VOICING_DROP2:
    case BK_VOICING_DROP3: {
        int drop = (v == BK_VOICING_DROP2) ? 2 : 3;
        for (int i = 0; i < n; i++) r[m++] = c[i];
        if (n > drop) r[n - drop] -= 12;   /* drop 2 needs 3 notes, drop 3 needs 4 */
        break;
    }
    case BK_VOICING_CLOSE:
    default:
        for (int i = 0; i < n; i++) r[m++] = c[i];
        break;
    }
    sort_ints(r, m);
    if (m > max) m = max;
    for (int i = 0; i < m; i++) out[i] = r[i];
    return m;
}

int bk_chord_tone(const int *notes, int n, int index) {
    if (!notes || n <= 0) return 0;
    if (n > BK_HARMONY_MAX_NOTES) n = BK_HARMONY_MAX_NOTES;
    int c[BK_HARMONY_MAX_NOTES];
    for (int i = 0; i < n; i++) c[i] = notes[i];
    sort_ints(c, n);
    int stride = 12 * ((c[n - 1] - c[0]) / 12 + 1);
    int o = floor_div(index, n);
    return c[index - o * n] + stride * o;
}

/* ── Voice leading ────────────────────────────────────────────────── */

#define VL_MAX_TONES 8

/* Exact minimum-cost assignment of voices to tones by dynamic
 * programming over the set of tones covered so far. cost[i][j] is the
 * motion for voice i to take tone j, landing on note[i][j]. With at
 * least as many voices as tones every tone must be covered; otherwise
 * each voice takes a distinct tone. best[i][mask] is the least cost of
 * voices i.. given tones `mask` already covered; the forward pass then
 * picks the first (lowest j) choice that achieves it. */
static void vl_solve(int nv, int nt, const float cost[][VL_MAX_TONES],
                     const int note[][VL_MAX_TONES], int *out) {
    static const float INF = 1e30f;
    float best[BK_HARMONY_MAX_NOTES + 1][1 << VL_MAX_TONES];
    int full = (1 << nt) - 1;
    int cover = nv >= nt;

    for (int mask = 0; mask <= full; mask++)
        best[nv][mask] = (!cover || mask == full) ? 0.0f : INF;
    for (int i = nv - 1; i >= 0; i--) {
        for (int mask = 0; mask <= full; mask++) {
            float b = INF;
            for (int j = 0; j < nt; j++) {
                int bit = 1 << j;
                if (!cover && (mask & bit)) continue;
                float rest = best[i + 1][mask | bit];
                if (rest >= INF) continue;
                float c = cost[i][j] + rest;
                if (c < b) b = c;
            }
            best[i][mask] = b;
        }
    }

    int mask = 0;
    for (int i = 0; i < nv; i++) {
        float target = best[i][mask];
        int pick = -1;
        for (int j = 0; j < nt; j++) {
            int bit = 1 << j;
            if (!cover && (mask & bit)) continue;
            float rest = best[i + 1][mask | bit];
            if (rest >= INF) continue;
            float c = cost[i][j] + rest;
            if (c <= target + 1e-3f * (1.0f + target)) { pick = j; break; }
        }
        if (pick < 0) pick = 0;   /* unreachable */
        out[i] = note[i][pick];
        mask |= 1 << pick;
    }
}

typedef struct vl_setup {
    int nv;
    int nt;
    double x[BK_HARMONY_MAX_NOTES];
} vl_setup;

/* Common argument handling. Returns 0 if there is nothing to do. */
static int vl_begin(const float *current, int n_voices, const void *tones,
                    int n_tones, int *out, vl_setup *s) {
    if (!current || !out || n_voices <= 0) return 0;
    int nv = n_voices < BK_HARMONY_MAX_NOTES ? n_voices : BK_HARMONY_MAX_NOTES;
    for (int i = 0; i < n_voices; i++) {
        double x = sanitize_pitch(current[i]);
        if (i < nv) s->x[i] = x;
        out[i] = (int)floor(x + 0.5);   /* default: hold */
    }
    s->nv = nv;
    s->nt = (!tones || n_tones <= 0) ? 0 : n_tones;
    return 1;
}

int bk_voice_lead(const float *current, int n_voices,
                  const int *target, int n_target, int *out) {
    vl_setup s;
    if (!vl_begin(current, n_voices, target, n_target, out, &s)) return 0;
    if (s.nt == 0) return n_voices;
    int nt = s.nt < VL_MAX_TONES ? s.nt : VL_MAX_TONES;

    float cost[BK_HARMONY_MAX_NOTES][VL_MAX_TONES];
    int note[BK_HARMONY_MAX_NOTES][VL_MAX_TONES];
    for (int i = 0; i < s.nv; i++)
        for (int j = 0; j < nt; j++) {
            note[i][j] = target[j];
            cost[i][j] = (float)fabs(s.x[i] - (double)target[j]);
        }
    vl_solve(s.nv, nt, (const float (*)[VL_MAX_TONES])cost,
             (const int (*)[VL_MAX_TONES])note, out);
    return n_voices;
}

int bk_voice_lead_nearest(const float *current, int n_voices,
                          const int *chord, int n_chord, int *out) {
    vl_setup s;
    if (!vl_begin(current, n_voices, chord, n_chord, out, &s)) return 0;

    /* Distinct pitch classes in chord order. */
    int pc[VL_MAX_TONES];
    int nt = 0;
    for (int i = 0; i < s.nt && nt < VL_MAX_TONES; i++) {
        int p = pos_mod(chord[i], 12), dup = 0;
        for (int k = 0; k < nt; k++) if (pc[k] == p) dup = 1;
        if (!dup) pc[nt++] = p;
    }
    if (nt == 0) return n_voices;

    float cost[BK_HARMONY_MAX_NOTES][VL_MAX_TONES];
    int note[BK_HARMONY_MAX_NOTES][VL_MAX_TONES];
    for (int i = 0; i < s.nv; i++) {
        double x = s.x[i];
        for (int j = 0; j < nt; j++) {
            /* Nearest note of pitch class pc[j]; a tritone tie goes down. */
            int lo = pc[j] + 12 * (int)floor((x - pc[j]) / 12.0);
            int hi = lo + 12;
            int nn = (x - lo <= hi - x) ? lo : hi;
            note[i][j] = nn;
            cost[i][j] = (float)fabs(x - (double)nn);
        }
    }
    vl_solve(s.nv, nt, (const float (*)[VL_MAX_TONES])cost,
             (const int (*)[VL_MAX_TONES])note, out);
    return n_voices;
}
