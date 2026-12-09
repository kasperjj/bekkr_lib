/*
 * Motifs and forms — see include/bekkr/motif.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include <math.h>
#include <string.h>

#include "dsp_rng.h"
#include "bekkr/motif.h"

#define ON_BEAT 0.04   /* beats: this close to a beat counts as on it */

/* Seeds that differ by one give unrelated streams. */
static uint32_t scramble(uint32_t s) {
    s ^= s >> 16; s *= 0x7FEB352Du; s ^= s >> 15; s *= 0x846CA68Bu; s ^= s >> 16;
    return s ? s : 0x9E3779B9u;
}

static int on_beat(double b) { return fabs(b - floor(b + 0.5)) < ON_BEAT; }

void bk_motif_init(bk_motif *m, double length) {
    if (!m) return;
    m->length = length > 0.0 && isfinite(length) ? length : 4.0;
    m->n = 0;
}

static void insert_at(bk_motif *m, int i, const bk_motif_note *x) {
    memmove(&m->notes[i + 1], &m->notes[i], (size_t)(m->n - i) * sizeof(bk_motif_note));
    m->notes[i] = *x;
    m->n++;
}

static void remove_at(bk_motif *m, int i) {
    memmove(&m->notes[i], &m->notes[i + 1], (size_t)(m->n - i - 1) * sizeof(bk_motif_note));
    m->n--;
}

bk_status bk_motif_add(bk_motif *m, double start, double length, int degree, float velocity) {
    if (!m || m->n >= BK_MOTIF_MAX_NOTES || !(start >= 0.0) || !isfinite(start) || !(length > 0.0) ||
        !isfinite(length) || !(velocity == velocity))
        return BK_ERR_ARGUMENT;
    bk_motif_note x = { start, length, degree, velocity < 0.0f ? 0.0f : velocity > 1.0f ? 1.0f : velocity };
    int i = m->n;
    while (i > 0 && m->notes[i - 1].start > start) i--;
    insert_at(m, i, &x);
    return BK_OK;
}

static int rnd_int(uint32_t *r, int n) { return n > 0 ? (int)(dsp_rng_u32(r) % (uint32_t)n) : 0; }

bk_status bk_motif_generate(bk_motif *m, double length, double step, int notes, int low, int high,
                            float leap, uint32_t seed) {
    if (!m || !(length > 0.0) || !isfinite(length) || !(step > 0.0) || low > high || !(leap >= 0.0f))
        return BK_ERR_ARGUMENT;
    int slots = (int)floor(length / step + 1e-9);
    if (slots < 1) return BK_ERR_ARGUMENT;
    if (notes < 1) notes = 1;
    if (notes > slots) notes = slots;
    if (notes > BK_MOTIF_MAX_NOTES) notes = BK_MOTIF_MAX_NOTES;
    uint32_t r = scramble(seed);
    bk_motif_init(m, length);

    /* rhythm: the downbeat, then slots by weight (beats 3, others 1) */
    unsigned char on[1024] = { 0 };
    if (slots > 1024) return BK_ERR_ARGUMENT;
    on[0] = 1;
    for (int k = 1; k < notes; k++) {
        int total = 0;
        for (int i = 1; i < slots; i++)
            if (!on[i]) total += on_beat(i * step) ? 3 : 1;
        int x = rnd_int(&r, total);
        for (int i = 1; i < slots; i++) {
            if (on[i]) continue;
            x -= on_beat(i * step) ? 3 : 1;
            if (x < 0) { on[i] = 1; break; }
        }
    }

    /* line: from the tonic (or its third or fifth), mostly by step */
    static const int firsts[5] = { 0, 0, 0, 2, 4 };
    int d = firsts[rnd_int(&r, 5)];
    if (d < low || d > high) d = low > 0 ? low : high < 0 ? high : 0;
    int recover = 0;   /* after a leap: the direction to turn back in */
    for (int i = 0; i < slots; i++) {
        if (!on[i]) continue;
        int next = i + 1;
        while (next < slots && !on[next]) next++;
        double t = i * step, len = (next < slots ? next * step : length) - t;
        if (m->n > 0) {
            int move;
            if (recover) {
                move = recover;
                recover = 0;
            } else if (dsp_rng_unit(&r) < (double)leap) {
                move = 2 + rnd_int(&r, 4);
                if (dsp_rng_u32(&r) & 1u) move = -move;
                recover = move > 0 ? -1 : 1;
            } else {
                double x = dsp_rng_unit(&r);
                move = x < 0.15 ? 0 : x < 0.85 ? 1 : 2;
                if (dsp_rng_u32(&r) & 1u) move = -move;
            }
            if (d + move < low || d + move > high) {   /* turn at the edges */
                move = -move;
                recover = -recover;
            }
            d += move;
            if (d < low) d = low;
            if (d > high) d = high;
        }
        float vel = i == 0 ? 1.0f : on_beat(t) ? 0.9f : 0.75f;
        bk_motif_note x = { t, len, d, vel };
        m->notes[m->n++] = x;
    }
    return BK_OK;
}

void bk_motif_transpose(bk_motif *m, int degrees) {
    if (!m) return;
    for (int i = 0; i < m->n; i++) m->notes[i].degree += degrees;
}

void bk_motif_invert(bk_motif *m) {
    if (!m || m->n == 0) return;
    int axis = m->notes[0].degree;
    for (int i = 0; i < m->n; i++) m->notes[i].degree = 2 * axis - m->notes[i].degree;
}

void bk_motif_retrograde(bk_motif *m) {
    if (!m) return;
    for (int i = 0; i < m->n; i++) {
        double s = m->length - m->notes[i].start - m->notes[i].length;
        m->notes[i].start = s < 0.0 ? 0.0 : s;
    }
    for (int i = 0, j = m->n - 1; i < j; i++, j--) {
        bk_motif_note t = m->notes[i];
        m->notes[i] = m->notes[j];
        m->notes[j] = t;
    }
    /* the strongest beat stays first */
    float v0 = m->n ? m->notes[0].velocity : 0.0f;
    for (int i = 1; i < m->n; i++)
        if (m->notes[i].velocity > v0) v0 = m->notes[i].velocity;
    if (m->n) m->notes[0].velocity = v0;
}

void bk_motif_stretch(bk_motif *m, double factor) {
    if (!m || !(factor > 0.0) || !isfinite(factor)) return;
    m->length *= factor;
    for (int i = 0; i < m->n; i++) {
        m->notes[i].start *= factor;
        m->notes[i].length *= factor;
    }
}

void bk_motif_fragment(bk_motif *m, double from, double to) {
    if (!m || !(to > from) || !isfinite(from) || !isfinite(to)) return;
    int k = 0;
    for (int i = 0; i < m->n; i++) {
        bk_motif_note x = m->notes[i];
        if (x.start < from - 1e-9 || x.start >= to - 1e-9) continue;
        x.start -= from;
        if (x.start < 0.0) x.start = 0.0;
        if (x.start + x.length > to - from) x.length = to - from - x.start;
        if (x.length > 0.0) m->notes[k++] = x;
    }
    m->n = k;
    m->length = to - from;
}

void bk_motif_mutate(bk_motif *m, float amount, uint32_t seed) {
    if (!m || !(amount > 0.0f)) return;
    uint32_t r = scramble(seed);
    for (int i = 1; i < m->n; i++) {
        if (dsp_rng_unit(&r) < (double)amount) {
            int move = dsp_rng_unit(&r) < 0.75 ? 1 : 2;
            m->notes[i].degree += dsp_rng_u32(&r) & 1u ? move : -move;
        }
        if (dsp_rng_unit(&r) < 0.5 * (double)amount) {
            bk_motif_note *x = &m->notes[i];
            if (x->length >= 1.0 && m->n < BK_MOTIF_MAX_NOTES) {   /* split */
                bk_motif_note y = *x;
                x->length *= 0.5;
                y.start = x->start + x->length;
                y.length = x->length;
                y.degree += dsp_rng_u32(&r) & 1u ? 1 : -1;
                y.velocity *= 0.85f;
                insert_at(m, i + 1, &y);
                i++;
            } else if (i + 1 < m->n && x->length <= 0.5 && m->notes[i + 1].length <= 0.5) {   /* join */
                x->length = m->notes[i + 1].start + m->notes[i + 1].length - x->start;
                remove_at(m, i + 1);
            }
        }
    }
}

void bk_motif_end_on(bk_motif *m, int degree) {
    if (!m || m->n == 0) return;
    bk_motif_note *x = &m->notes[m->n - 1];
    int c = ((degree % 7) + 7) % 7, best = x->degree, bd = 99;
    for (int d = x->degree - 6; d <= x->degree + 6; d++) {
        if (((d % 7) + 7) % 7 != c) continue;
        int dist = d > x->degree ? d - x->degree : x->degree - d;
        if (dist < bd) { bd = dist; best = d; }
    }
    x->degree = best;
}

void bk_motif_append(bk_motif *dst, const bk_motif *src) {
    if (!dst || !src) return;
    bk_motif copy = *src;   /* src may be dst */
    for (int i = 0; i < copy.n && dst->n < BK_MOTIF_MAX_NOTES; i++) {
        bk_motif_note x = copy.notes[i];
        x.start += dst->length;
        dst->notes[dst->n++] = x;
    }
    dst->length += copy.length;
}

/* ── Into a sequence ──────────────────────────────────────────────── */

/* A chord tone for `note`, within a fifth of it: the nearest one that
 * still moves from the previous note played (prev, or -1) in the
 * direction the melody as written moves (dir: -1, 0, 1), so fitting
 * keeps the contour; failing that, holding the previous note rather
 * than turning back. Lower wins a tie. */
static int fit_note(int note, const bk_harmony *h, int prev, int dir) {
    int best = note, best_score = 1 << 30;
    for (int n = note - 7; n <= note + 7; n++) {
        int in = 0;
        for (int i = 0; i < h->chord_size && !in; i++) in = (((n - h->chord[i]) % 12) + 12) % 12 == 0;
        if (!in) continue;
        int score = 4 * (n > note ? n - note : note - n);
        if (prev >= 0 && dir != 0 && n == prev) score += 6;               /* a held note */
        else if (prev >= 0 && dir != 0 && (n - prev) * dir < 0) score += 13;  /* against the line */
        if (score < best_score) { best_score = score; best = n; }
    }
    return best;
}

bk_status bk_seq_motif(bk_sequence *s, const bk_motif *m, const bk_motif_place *p) {
    if (!s || !m || !p || !isfinite(p->start)) return BK_ERR_ARGUMENT;
    float gate = p->gate > 0.0f ? (p->gate > 2.0f ? 2.0f : p->gate) : 1.0f;
    int prev = -1;
    for (int i = 0; i < m->n; i++) {
        const bk_motif_note *x = &m->notes[i];
        double at = p->start + x->start;
        int note = bk_scale_note(p->key, p->scale, x->degree, p->octave);
        if (p->fit && (on_beat(at) || x->length >= 1.0)) {
            const bk_harmony *h = bk_sequence_harmony_at(s, at);
            int dir = i == 0 ? 0 : x->degree > m->notes[i - 1].degree ? 1 : x->degree < m->notes[i - 1].degree ? -1 : 0;
            if (h && h->chord_size > 0) note = fit_note(note, h, prev, dir);
        }
        prev = note;
        if (note < 0) note = 0;
        if (note > 127) note = 127;
        double len = x->length * (double)gate;
        float vel = x->velocity * p->velocity;
        bk_status st = bk_sequence_add_note(s, at, len > 0.005 ? len : 0.005, (float)note,
                                            vel < 0.0f ? 0.0f : vel > 1.0f ? 1.0f : vel, p->target);
        if (st != BK_OK) return st;
    }
    return BK_OK;
}

/* ── Forms ────────────────────────────────────────────────────────── */

static uint32_t mix(uint32_t seed, int letter, int primes) {
    uint32_t h = seed * 0x9E3779B1u ^ (uint32_t)letter * 0x85EBCA77u ^ (uint32_t)primes * 0xC2B2AE3Du;
    h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12;
    return h ? h : 1u;
}

bk_status bk_seq_form(bk_sequence *s, const char *form, const bk_motif *motifs, int n,
                      const bk_form_place *place, uint32_t seed) {
    if (!s || !form || !motifs || n < 1 || !place || !(place->section > 0.0) || !isfinite(place->section))
        return BK_ERR_ARGUMENT;
    /* parse: letters (with primes) and rests */
    int letter[64], primes[64], ns = 0;
    for (const char *c = form; *c; c++) {
        if (*c == ' ') continue;
        if (*c == '\'') {
            if (ns == 0 || letter[ns - 1] < 0) return BK_ERR_ARGUMENT;
            primes[ns - 1]++;
            continue;
        }
        if (ns >= 64) return BK_ERR_ARGUMENT;
        if (*c == '-') { letter[ns] = -1; primes[ns++] = 0; continue; }
        if (*c < 'A' || *c > 'Z') return BK_ERR_ARGUMENT;
        letter[ns] = *c - 'A';
        primes[ns++] = 0;
    }
    int last = -1;
    for (int k = 0; k < ns; k++)
        if (letter[k] >= 0) last = k;
    for (int k = 0; k < ns; k++) {
        if (letter[k] < 0) continue;
        bk_motif base;
        if (letter[k] < n) {
            base = motifs[letter[k]];
        } else {   /* contrast, derived from A */
            base = motifs[0];
            bk_motif_invert(&base);
            bk_motif_retrograde(&base);
            bk_motif_transpose(&base, letter[k] % 2 ? 2 : -2);
            bk_motif_mutate(&base, 0.4f, mix(seed, letter[k], 0));
        }
        for (int p = 1; p <= primes[k]; p++) bk_motif_mutate(&base, place->variation, mix(seed, letter[k], p));
        if (!(base.length > 0.0)) continue;
        bk_motif sec = base;   /* repeated to fill the section */
        while (sec.length < place->section - 1e-9 && sec.n < BK_MOTIF_MAX_NOTES) bk_motif_append(&sec, &base);
        bk_motif_fragment(&sec, 0.0, place->section);
        if (place->cadence && k == last) bk_motif_end_on(&sec, 0);
        bk_motif_place at = place->at;
        at.start = place->at.start + (double)k * place->section;
        bk_status st = bk_seq_motif(s, &sec, &at);
        if (st != BK_OK) return st;
    }
    return BK_OK;
}
