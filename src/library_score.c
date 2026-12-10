/*
 * bk_library scores: compose steps as data, realized afresh each pass.
 * See include/bekkr/library.h and docs/format.md.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * A score is a list of parts. Each part makes notes, chords or
 * automation with one of the compose tools (bekkr/compose.h,
 * bekkr/markov.h, bekkr/motif.h) into a sequence of its own, which
 * starts with the harmony markers the parts before it wrote (so later
 * parts can follow the chords), gets the part's transforms, and is then
 * merged into the result. Every random choice is seeded from the
 * score's seed, the part's name and (unless the part says otherwise)
 * the pass, so pass n of a score is always the same music and pass
 * n + 1 is a new take on it.
 */
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bekkr/compose.h"
#include "bekkr/markov.h"
#include "bekkr/motif.h"
#include "library_internal.h"

/* ── Seeds ────────────────────────────────────────────────────────── */

static uint32_t mix32(uint32_t x) {
    x ^= x >> 16; x *= 0x7feb352du;
    x ^= x >> 15; x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

static uint32_t hash_str(const char *s) {
    uint32_t h = 2166136261u;
    while (*s) { h ^= (unsigned char)*s++; h *= 16777619u; }
    return h;
}

static uint32_t seed_of(uint32_t seed, const char *name, uint32_t pass) {
    return mix32(mix32(seed * 0x9E3779B9u ^ hash_str(name)) ^ mix32(pass * 0x85EBCA6Bu + 0x5bd1e995u));
}

/* ── Composing context ────────────────────────────────────────────── */

typedef struct {
    bk_library *lib;
    const bk_json *score;
    const char *score_name;
    double length;
    uint32_t seed, pass;
    int key, scale;              /* the score's */
    const char *mixer;
    const entry_t *mix;
} ctx_t;

typedef struct {
    const bk_json *part;
    const char *path;
    int key, scale;              /* the part's (the score's unless it says) */
    uint32_t seed;
    bk_seq_place place;
    int target;
} part_t;

/* ── Motifs ───────────────────────────────────────────────────────── */

static const char *const k_motif_keys[] = { "notes", "length", "generate", "from", "ops", "vary", NULL };
static const char *const k_gen_keys[] = { "length", "step", "notes", "low", "high", "leap", "seed", NULL };

static int motif_of(ctx_t *c, const bk_json *spec, const char *path, uint32_t seed, int depth, bk_motif *out);

/* A motif of the score's "motifs" by name: stable over passes unless it
 * says "vary". */
static int named_motif(ctx_t *c, const char *name, const char *path, int depth, bk_motif *out) {
    char p2[400];
    const bk_json *spec = bk_json_get(bk_json_get(c->score, "motifs"), name);
    if (!spec) return bkl_fail(c->lib, path, "no motif '%s' in the score's \"motifs\"", name);
    snprintf(p2, sizeof(p2), "items.%s.motifs.%s", c->score_name, name);
    int vary;
    if (!bkl_bool_field(c->lib, spec, "vary", 0, &vary, p2)) return 0;
    return motif_of(c, spec, p2, seed_of(c->seed, name, vary ? c->pass + 1 : 0), depth, out);
}

static int motif_of(ctx_t *c, const bk_json *spec, const char *path, uint32_t seed, int depth, bk_motif *out) {
    char p2[480];
    if (depth > 16) return bkl_fail(c->lib, path, "motifs refer to each other too deeply (a loop?)");
    if (bk_json_type_of(spec) == BK_JSON_STRING) return named_motif(c, bk_json_string(spec, ""), path, depth + 1, out);
    if (bk_json_type_of(spec) != BK_JSON_OBJECT) return bkl_fail(c->lib, path, "a motif is an object or a motif's name");
    bkl_check_keys(c->lib, spec, path, k_motif_keys);
    const bk_json *notes = bk_json_get(spec, "notes"), *gen = bk_json_get(spec, "generate");
    const char *from = bk_json_string(bk_json_get(spec, "from"), NULL);
    if (!!notes + !!gen + !!from != 1) return bkl_fail(c->lib, path, "a motif has one of \"notes\", \"generate\" or \"from\"");
    if (from) {
        if (!named_motif(c, from, path, depth + 1, out)) return 0;
    } else if (gen) {
        snprintf(p2, sizeof(p2), "%s.generate", path);
        bkl_check_keys(c->lib, gen, p2, k_gen_keys);
        double len, step, n, lo, hi, leap, sd;
        if (!bkl_num_field(c->lib, gen, "length", 4.0, &len, p2) || !bkl_num_field(c->lib, gen, "step", 0.5, &step, p2) ||
            !bkl_num_field(c->lib, gen, "notes", 5.0, &n, p2) || !bkl_num_field(c->lib, gen, "low", -2.0, &lo, p2) ||
            !bkl_num_field(c->lib, gen, "high", 5.0, &hi, p2) || !bkl_num_field(c->lib, gen, "leap", 0.3, &leap, p2) ||
            !bkl_num_field(c->lib, gen, "seed", 0.0, &sd, p2))
            return 0;
        if (bk_motif_generate(out, len, step, (int)n, (int)lo, (int)hi, (float)leap, mix32(seed + (uint32_t)sd)) != BK_OK)
            return bkl_fail(c->lib, p2, "can't make that motif (length, step, notes 1 .. %d, low <= high)", BK_MOTIF_MAX_NOTES);
    } else {
        double len;
        if (!bkl_num_field(c->lib, spec, "length", 4.0, &len, path)) return 0;
        if (!(len > 0.0)) return bkl_fail(c->lib, path, "'length' must be > 0");
        bk_motif_init(out, len);
        for (int i = 0; i < bk_json_size(notes); i++) {
            const bk_json *nt = bk_json_at(notes, i);
            snprintf(p2, sizeof(p2), "%s.notes.%d", path, i);
            if (bk_json_size(nt) < 3 || bk_json_size(nt) > 4 || !bkl_is_number(bk_json_at(nt, 0)) ||
                !bkl_is_number(bk_json_at(nt, 1)) || !bkl_is_number(bk_json_at(nt, 2)))
                return bkl_fail(c->lib, p2, "a motif note is [start, length, degree, velocity]");
            if (bk_motif_add(out, bk_json_number(bk_json_at(nt, 0), 0), bk_json_number(bk_json_at(nt, 1), 0),
                             (int)bk_json_number(bk_json_at(nt, 2), 0),
                             (float)bk_json_number(bk_json_at(nt, 3), 0.8)) != BK_OK)
                return bkl_fail(c->lib, p2, "not a valid motif note (or more than %d)", BK_MOTIF_MAX_NOTES);
        }
    }
    const bk_json *ops = bk_json_get(spec, "ops");
    for (int i = 0; i < bk_json_size(ops); i++) {
        const bk_json *op = bk_json_at(ops, i);
        snprintf(p2, sizeof(p2), "%s.ops.%d", path, i);
        const char *k = bk_json_key(op, 0);
        const bk_json *v = bk_json_at(op, 0);
        double x = bk_json_number(v, 0.0);
        if (bk_json_size(op) != 1 || !k) return bkl_fail(c->lib, p2, "an op is { \"name\": value }");
        if (strcmp(k, "transpose") == 0) bk_motif_transpose(out, (int)x);
        else if (strcmp(k, "invert") == 0) { if (bk_json_boolean(v, 1)) bk_motif_invert(out); }
        else if (strcmp(k, "retrograde") == 0) { if (bk_json_boolean(v, 1)) bk_motif_retrograde(out); }
        else if (strcmp(k, "stretch") == 0) {
            if (!(x > 0.0)) return bkl_fail(c->lib, p2, "stretch by a factor > 0");
            bk_motif_stretch(out, x);
        } else if (strcmp(k, "fragment") == 0) {
            if (bk_json_size(v) != 2) return bkl_fail(c->lib, p2, "fragment is [from, to] in beats");
            double a = bk_json_number(bk_json_at(v, 0), 0), b = bk_json_number(bk_json_at(v, 1), 0);
            if (!(b > a)) return bkl_fail(c->lib, p2, "fragment needs to > from");
            bk_motif_fragment(out, a, b);
        } else if (strcmp(k, "mutate") == 0) bk_motif_mutate(out, (float)x, mix32(seed ^ (uint32_t)(i * 7919)));
        else if (strcmp(k, "end_on") == 0) bk_motif_end_on(out, (int)x);
        else if (strcmp(k, "append") == 0) {
            bk_motif *m2 = (bk_motif *)malloc(sizeof(bk_motif));
            if (!m2) return bkl_fail(c->lib, p2, "out of memory");
            int ok = motif_of(c, v, p2, mix32(seed + (uint32_t)i), depth + 1, m2);
            if (ok) bk_motif_append(out, m2);
            free(m2);
            if (!ok) return 0;
        } else return bkl_fail(c->lib, p2, "no op '%s' (transpose, invert, retrograde, stretch, fragment, mutate, end_on, append)", k);
    }
    return 1;
}

/* ── Harmony helpers ──────────────────────────────────────────────── */

/* The root pitch class of a marker's chord: the tone whose diatonic
 * third and fifth are also in it; else the lowest; the key with no chord. */
static int chord_root(const bk_harmony *h) {
    if (!h || h->chord_size == 0) return h ? h->key : 0;
    int has[12] = { 0 }, low = h->chord[0];
    for (int i = 0; i < h->chord_size; i++) {
        has[((h->chord[i] % 12) + 12) % 12] = 1;
        if (h->chord[i] < low) low = h->chord[i];
    }
    for (int d = 0; d < 7; d++) {
        int pc = bk_scale_note(h->key, (bk_scale)h->scale, d, 4) % 12;
        if (has[pc] && has[bk_scale_note(h->key, (bk_scale)h->scale, d + 2, 4) % 12] &&
            has[bk_scale_note(h->key, (bk_scale)h->scale, d + 4, 4) % 12])
            return pc;
    }
    return ((low % 12) + 12) % 12;
}

/* "I", "ii", "V7", "vii°" ... → 0 .. 6, or a number as it is. */
static int degree_of(const bk_json *v, int *out) {
    if (bkl_is_number(v)) { *out = (int)bk_json_number(v, 0); return 1; }
    const char *s = bk_json_string(v, NULL);
    static const char *const romans[7] = { "i", "ii", "iii", "iv", "v", "vi", "vii" };
    if (!s) return 0;
    char low[8];
    size_t n = 0;
    while (s[n] && n < 7 && strchr("IViv", s[n])) { low[n] = (char)tolower((unsigned char)s[n]); n++; }
    low[n] = 0;
    for (const char *r = s + n; *r; r++)   /* a quality may follow: 7, o, +, ° */
        if (!(isdigit((unsigned char)*r) || *r == 'o' || *r == '+' || (unsigned char)*r >= 0x80)) return 0;
    for (int d = 0; d < 7; d++)
        if (strcmp(low, romans[d]) == 0) { *out = d; return 1; }
    return 0;
}

static int name_index(const char *s, const char *const *names, int n) {
    for (int i = 0; s && i < n; i++)
        if (bkl_str_eq_ci(s, names[i])) return i;
    return -1;
}

/* ── Rhythms ──────────────────────────────────────────────────────── */

/* hits from "x..x..x." (x, X, 1 hit; . 0 - _ rest) or [1, 0, 0, 1]. */
static int pattern_of(bk_library *lib, const bk_json *v, int *hits, int max, const char *path) {
    const char *s = bk_json_string(v, NULL);
    int n = 0;
    if (s) {
        for (; *s; s++) {
            if (*s == ' ' || *s == '|') continue;
            if (n >= max) return bkl_fail(lib, path, "pattern longer than %d steps", max) - 1;
            if (strchr("xX1", *s)) hits[n++] = 1;
            else if (strchr(".0-_", *s)) hits[n++] = 0;
            else return bkl_fail(lib, path, "a pattern is x (hit) and . (rest)") - 1;
        }
    } else if (bk_json_type_of(v) == BK_JSON_ARRAY) {
        for (int i = 0; i < bk_json_size(v); i++) {
            if (n >= max) return bkl_fail(lib, path, "pattern longer than %d steps", max) - 1;
            const bk_json *x = bk_json_at(v, i);
            hits[n++] = bk_json_type_of(x) == BK_JSON_BOOL ? bk_json_boolean(x, 0) : bk_json_number(x, 0) != 0.0;
        }
    } else {
        return bkl_fail(lib, path, "'pattern' is a string like \"x..x..x.\" or a list of 0 / 1") - 1;
    }
    if (n == 0) return bkl_fail(lib, path, "empty pattern") - 1;
    return n;
}

/* A note on every hit: a fixed note, the chord's root, or the chord. */
static int rhythm_into(ctx_t *c, part_t *p, bk_sequence *t, const int *hits, int steps) {
    const bk_json *nv = bk_json_get(p->part, "note");
    if (!nv || bkl_is_number(nv)) {
        if (bk_seq_rhythm(t, hits, steps, &p->place, (float)bk_json_number(nv, 60.0)) != BK_OK)
            return bkl_fail(c->lib, p->path, "can't place that rhythm (step > 0, gate > 0)");
        return 1;
    }
    const char *mode = bk_json_string(nv, "");
    int root = strcmp(mode, "root") == 0, chord = strcmp(mode, "chord") == 0;
    if (!root && !chord) return bkl_fail(c->lib, p->path, "'note' is a note number, \"root\" or \"chord\"");
    double oct;
    if (!bkl_num_field(c->lib, p->part, "octave", 2.0, &oct, p->path)) return 0;
    bk_sequence *tmp = bk_sequence_new(c->length);
    if (!tmp) return bkl_fail(c->lib, p->path, "out of memory");
    if (bk_seq_rhythm(tmp, hits, steps, &p->place, 0.0f) != BK_OK) {
        bk_sequence_free(tmp);
        return bkl_fail(c->lib, p->path, "can't place that rhythm (step > 0, gate > 0)");
    }
    const bk_seq_note *ns = bk_sequence_notes_const(tmp);
    for (int i = 0; i < bk_sequence_num_notes(tmp); i++) {
        const bk_harmony *h = bk_sequence_harmony_at(t, ns[i].start);
        bk_harmony tonic = { c->key, c->scale, { 0 }, 0 };
        if (!h) h = &tonic;
        if (root || h->chord_size == 0) {
            int k = chord_root(h) + 12 * ((int)oct + 1);
            bk_sequence_add_note(t, ns[i].start, ns[i].length, (float)k, ns[i].velocity, ns[i].target);
        } else {
            for (int j = 0; j < h->chord_size; j++)
                bk_sequence_add_note(t, ns[i].start, ns[i].length, (float)h->chord[j], ns[i].velocity, ns[i].target);
        }
    }
    bk_sequence_free(tmp);
    return 1;
}

/* ── Makes ────────────────────────────────────────────────────────── */

static int make_notes(ctx_t *c, part_t *p, bk_sequence *t) {
    char p2[480];
    const bk_json *notes = bk_json_get(p->part, "notes");
    for (int i = 0; i < bk_json_size(notes); i++) {
        const bk_json *n = bk_json_at(notes, i);
        snprintf(p2, sizeof(p2), "%s.notes.%d", p->path, i);
        int sz = bk_json_size(n), target = p->target;
        if (sz < 4 || sz > 5 || !bkl_is_number(bk_json_at(n, 0)) || !bkl_is_number(bk_json_at(n, 1)) ||
            !bkl_is_number(bk_json_at(n, 2)) || !bkl_is_number(bk_json_at(n, 3)))
            return bkl_fail(c->lib, p2, "a note is [start, length, key, velocity, target]");
        if (sz == 5 && !bkl_target_of(c->lib, bk_json_at(n, 4), c->mix, p2, &target)) return 0;
        if (bk_sequence_add_note(t, bk_json_number(bk_json_at(n, 0), 0) + p->place.start, bk_json_number(bk_json_at(n, 1), 0),
                                 (float)bk_json_number(bk_json_at(n, 2), 0), (float)bk_json_number(bk_json_at(n, 3), 0),
                                 target) != BK_OK)
            return bkl_fail(c->lib, p2, "not a valid note");
    }
    return 1;
}

static int make_sequence(ctx_t *c, part_t *p, bk_sequence *t) {
    const char *name = bk_json_string(bk_json_get(p->part, "sequence"), NULL);
    if (!name) return bkl_fail(c->lib, p->path, "'sequence' names a sequence or score item");
    const bk_json *it = bk_library_item(c->lib, name);
    bk_sequence *s;
    if (it && strcmp(bkl_kind_of(it), "score") == 0) {
        for (int i = 0; i < c->lib->depth; i++)
            if (strcmp(c->lib->building[i], name) == 0) return bkl_fail(c->lib, p->path, "score '%s' uses itself", name);
        s = bkl_compose(c->lib, name, c->pass);
    } else {
        s = bkl_sequence_of(c->lib, name);
    }
    if (!s) return 0;
    bk_status st = bk_sequence_merge(t, s, p->place.start);
    bk_sequence_free(s);
    return st == BK_OK ? 1 : bkl_fail(c->lib, p->path, "can't merge '%s'", name);
}

static int make_euclid(ctx_t *c, part_t *p, bk_sequence *t) {
    double steps, pulses, rot;
    if (!bkl_num_field(c->lib, p->part, "steps", 16.0, &steps, p->path) ||
        !bkl_num_field(c->lib, p->part, "pulses", 4.0, &pulses, p->path) ||
        !bkl_num_field(c->lib, p->part, "rotation", 0.0, &rot, p->path))
        return 0;
    static int hits[1024];
    if (steps < 1 || steps > 1024 || bk_euclid(hits, (int)steps, (int)pulses, (int)rot) < 0)
        return bkl_fail(c->lib, p->path, "'steps' must be 1 .. 1024");
    return rhythm_into(c, p, t, hits, (int)steps);
}

static int make_rhythm(ctx_t *c, part_t *p, bk_sequence *t) {
    static int hits[1024];
    int n = pattern_of(c->lib, bk_json_get(p->part, "pattern"), hits, 1024, p->path);
    return n > 0 && rhythm_into(c, p, t, hits, n);
}

static const char *const k_voicings[BK_VOICING_COUNT] = { "close", "spread", "wide", "drop2", "drop3" };

static int make_progression(ctx_t *c, part_t *p, bk_sequence *t) {
    char p2[480];
    int degrees[BK_MARKOV_MAX_WALK], n = 0;
    const bk_json *chords = bk_json_get(p->part, "chords"), *mk = bk_json_get(p->part, "markov");
    if (!!chords == !!mk) return bkl_fail(c->lib, p->path, "a progression has \"chords\" or \"markov\"");
    if (chords) {
        snprintf(p2, sizeof(p2), "%s.chords", p->path);
        for (int i = 0; i < bk_json_size(chords) && n < BK_MARKOV_MAX_WALK; i++)
            if (!degree_of(bk_json_at(chords, i), &degrees[n++]))
                return bkl_fail(c->lib, p2, "a chord is a degree: 0 .. 6 or I, ii, iii, IV, V, vi, vii");
        if (n == 0) return bkl_fail(c->lib, p2, "no chords");
    } else {
        static const char *const keys[] = { "learn", "harmony", "count", "start", "end", NULL };
        snprintf(p2, sizeof(p2), "%s.markov", p->path);
        bkl_check_keys(c->lib, mk, p2, keys);
        const bk_json *learn = bk_json_get(mk, "learn");
        int harmony;
        if (!bkl_bool_field(c->lib, mk, "harmony", learn ? 0 : 1, &harmony, p2)) return 0;
        bk_markov m;
        bk_markov_init(&m, 7);
        if (harmony) bk_markov_harmony(&m);
        for (int i = 0; i < bk_json_size(learn); i++) {
            int ex[64], k = 0;
            const bk_json *row = bk_json_at(learn, i);
            for (int j = 0; j < bk_json_size(row) && k < 64; j++)
                if (!degree_of(bk_json_at(row, j), &ex[k++]) || ex[k - 1] < 0 || ex[k - 1] > 6)
                    return bkl_fail(c->lib, p2, "'learn' is a list of progressions of degrees");
            bk_markov_learn(&m, ex, k, 1.0f);
        }
        const double span = (p->place.end > p->place.start ? p->place.end : c->length) - p->place.start;
        double count;
        int start = 0, end = -1;
        if (!bkl_num_field(c->lib, mk, "count", ceil(span / p->place.step - 1e-9), &count, p2)) return 0;
        if (bk_json_get(mk, "start") && !degree_of(bk_json_get(mk, "start"), &start))
            return bkl_fail(c->lib, p2, "'start' is a degree");
        if (bk_json_get(mk, "end") && !degree_of(bk_json_get(mk, "end"), &end))
            return bkl_fail(c->lib, p2, "'end' is a degree");
        if (count < 1 || count > BK_MARKOV_MAX_WALK) return bkl_fail(c->lib, p2, "'count' must be 1 .. %d", BK_MARKOV_MAX_WALK);
        n = bk_markov_walk(&m, start, (int)count, end, degrees, p->seed);
        if (n == 0) return bkl_fail(c->lib, p2, "no progression of %d chords from %d to %d", (int)count, start, end);
    }
    double size, oct;
    int vl;
    if (!bkl_num_field(c->lib, p->part, "size", 3.0, &size, p->path) ||
        !bkl_num_field(c->lib, p->part, "octave", 3.0, &oct, p->path) ||
        !bkl_bool_field(c->lib, p->part, "voice_lead", 1, &vl, p->path))
        return 0;
    const char *vn = bk_json_string(bk_json_get(p->part, "voicing"), "close");
    int v = name_index(vn, k_voicings, BK_VOICING_COUNT);
    if (v < 0) return bkl_fail(c->lib, p->path, "voicing '%s': close, spread, wide, drop2 or drop3", vn);
    if (bk_seq_progression(t, p->key, (bk_scale)p->scale, degrees, n, (int)size, (int)oct, (bk_voicing)v, vl,
                           &p->place) != BK_OK)
        return bkl_fail(c->lib, p->path, "can't place that progression");
    return 1;
}

static const char *const k_arps[] = { "up", "down", "up_down", "random", "as_given" };

static int make_arpeggio(ctx_t *c, part_t *p, bk_sequence *t) {
    const char *pn = bk_json_string(bk_json_get(p->part, "pattern"), "up");
    int pat = name_index(pn, k_arps, 5);
    double octaves;
    if (pat < 0) return bkl_fail(c->lib, p->path, "pattern '%s': up, down, up_down, random or as_given", pn);
    if (!bkl_num_field(c->lib, p->part, "octaves", 1.0, &octaves, p->path)) return 0;
    const bk_json *ch = bk_json_get(p->part, "chord");
    int notes[BK_HARMONY_MAX_CHORD * 2], n = 0;
    if (ch) {   /* a chord as given */
        for (int i = 0; i < bk_json_size(ch) && n < BK_HARMONY_MAX_CHORD * 2; i++) {
            if (!bkl_is_number(bk_json_at(ch, i))) return bkl_fail(c->lib, p->path, "'chord' is a list of notes");
            notes[n++] = (int)bk_json_number(bk_json_at(ch, i), 60);
        }
        if (n == 0 || bk_seq_arpeggio(t, notes, n, (bk_arp_pattern)pat, (int)octaves, &p->place, p->seed) != BK_OK)
            return bkl_fail(c->lib, p->path, "can't place that arpeggio");
        return 1;
    }
    /* the chords of the harmony, each over its own span */
    const double s0 = p->place.start, s1 = p->place.end > s0 ? p->place.end : c->length;
    const int nm = bk_sequence_num_harmonies(t);
    if (nm == 0) {   /* the tonic triad */
        n = bk_chord_diatonic(p->key, (bk_scale)p->scale, 0, 3, 4, notes, 8);
        return bk_seq_arpeggio(t, notes, n, (bk_arp_pattern)pat, (int)octaves, &p->place, p->seed) == BK_OK
                   ? 1 : bkl_fail(c->lib, p->path, "can't place that arpeggio");
    }
    for (int i = 0; i < nm; i++) {
        double b0, b1 = c->length;
        const bk_harmony *h = bk_sequence_harmony_marker(t, i, &b0);
        if (i + 1 < nm) bk_sequence_harmony_marker(t, i + 1, &b1);
        if (i == 0 && b0 > 0.0) {   /* before the first marker: the last chord, as the loop comes round */
            bk_seq_place pl = p->place;
            pl.start = s0;
            pl.end = b0 < s1 ? b0 : s1;
            const bk_harmony *last = bk_sequence_harmony_marker(t, nm - 1, NULL);
            if (pl.end > pl.start && last->chord_size)
                bk_seq_arpeggio(t, last->chord, last->chord_size, (bk_arp_pattern)pat, (int)octaves, &pl, p->seed);
        }
        bk_seq_place pl = p->place;
        pl.start = b0 > s0 ? b0 : s0;
        pl.end = b1 < s1 ? b1 : s1;
        if (!(pl.end > pl.start) || h->chord_size == 0) continue;
        if (bk_seq_arpeggio(t, h->chord, h->chord_size, (bk_arp_pattern)pat, (int)octaves, &pl, p->seed + (uint32_t)i) != BK_OK)
            return bkl_fail(c->lib, p->path, "can't place that arpeggio");
    }
    return 1;
}

static int make_walk(ctx_t *c, part_t *p, bk_sequence *t) {
    double oct, lo, hi, ms;
    if (!bkl_num_field(c->lib, p->part, "octave", 4.0, &oct, p->path) ||
        !bkl_num_field(c->lib, p->part, "low", -3.0, &lo, p->path) ||
        !bkl_num_field(c->lib, p->part, "high", 7.0, &hi, p->path) ||
        !bkl_num_field(c->lib, p->part, "max_step", 2.0, &ms, p->path))
        return 0;
    static int hits[1024];
    int n = 0;
    if (bk_json_get(p->part, "pattern") && (n = pattern_of(c->lib, bk_json_get(p->part, "pattern"), hits, 1024, p->path)) <= 0)
        return 0;
    if (bk_seq_walk(t, p->key, (bk_scale)p->scale, (int)oct, (int)lo, (int)hi, (int)ms, n ? hits : NULL, n, &p->place,
                    p->seed) != BK_OK)
        return bkl_fail(c->lib, p->path, "can't place that walk (low <= high, max_step >= 1)");
    return 1;
}

static int motif_place(ctx_t *c, part_t *p, bk_motif_place *mp) {
    double oct;
    int fit;
    if (!bkl_num_field(c->lib, p->part, "octave", 5.0, &oct, p->path) ||
        !bkl_bool_field(c->lib, p->part, "fit", 1, &fit, p->path))
        return 0;
    mp->key = p->key;
    mp->scale = (bk_scale)p->scale;
    mp->octave = (int)oct;
    mp->start = p->place.start;
    mp->target = p->target;
    mp->velocity = p->place.velocity;
    mp->gate = (float)p->place.gate;
    mp->fit = fit;
    return 1;
}

static int make_motif(ctx_t *c, part_t *p, bk_sequence *t) {
    char p2[480];
    snprintf(p2, sizeof(p2), "%s.motif", p->path);
    bk_motif *m = (bk_motif *)malloc(sizeof(bk_motif));
    bk_motif_place mp;
    int ok = m && motif_of(c, bk_json_get(p->part, "motif"), p2, p->seed, 0, m) && motif_place(c, p, &mp);
    if (!m) bkl_fail(c->lib, p->path, "out of memory");
    if (ok && !(m->length > 0.0)) ok = bkl_fail(c->lib, p2, "the motif has no length");
    const double end = p->place.end > p->place.start ? p->place.end : c->length;
    for (double at = p->place.start; ok && at < end - 1e-9; at += m->length) {   /* repeats to fill */
        mp.start = at;
        if (bk_seq_motif(t, m, &mp) != BK_OK) ok = bkl_fail(c->lib, p->path, "can't place that motif");
    }
    free(m);
    return ok;
}

static int make_form(ctx_t *c, part_t *p, bk_sequence *t) {
    char p2[480];
    const char *form = bk_json_string(bk_json_get(p->part, "form"), NULL);
    const bk_json *ms = bk_json_get(p->part, "motifs");
    if (!form) return bkl_fail(c->lib, p->path, "'form' is a string like \"AA'BA\"");
    int n = bk_json_size(ms);
    if (n < 1 || n > 26) return bkl_fail(c->lib, p->path, "'motifs' lists 1 .. 26 motifs (A, B, ...)");
    bk_motif *m = (bk_motif *)malloc(sizeof(bk_motif) * (size_t)n);
    if (!m) return bkl_fail(c->lib, p->path, "out of memory");
    int ok = 1;
    for (int i = 0; i < n && ok; i++) {
        snprintf(p2, sizeof(p2), "%s.motifs.%d", p->path, i);
        ok = motif_of(c, bk_json_at(ms, i), p2, mix32(p->seed + (uint32_t)i * 101u), 0, &m[i]);
    }
    bk_form_place fp;
    double section, variation;
    int cadence;
    if (ok) ok = motif_place(c, p, &fp.at) && bkl_num_field(c->lib, p->part, "section", m[0].length, &section, p->path) &&
                 bkl_num_field(c->lib, p->part, "variation", 0.3, &variation, p->path) &&
                 bkl_bool_field(c->lib, p->part, "cadence", 1, &cadence, p->path);
    if (ok) {
        fp.section = section;
        fp.variation = (float)variation;
        fp.cadence = cadence;
        if (bk_seq_form(t, form, m, n, &fp, p->seed) != BK_OK) ok = bkl_fail(c->lib, p->path, "can't place form '%s'", form);
    }
    free(m);
    return ok;
}

static const char *const k_curves[] = { "step", "linear", "smooth" };
static const char *const k_waves[] = { "sine", "triangle", "saw", "random_steps", "random_smooth" };

static int make_ramp(ctx_t *c, part_t *p, bk_sequence *t) {
    int lane = bkl_lane(c->lib, t, p->part, c->mixer, c->mix, p->path);
    double from, to;
    if (lane < 0 || !bkl_num_field(c->lib, p->part, "from", 0.0, &from, p->path) ||
        !bkl_num_field(c->lib, p->part, "to", 1.0, &to, p->path))
        return 0;
    const char *cn = bk_json_string(bk_json_get(p->part, "curve"), "linear");
    int cv = name_index(cn, k_curves, 3);
    if (cv < 0) return bkl_fail(c->lib, p->path, "curve '%s': step, linear or smooth", cn);
    const double end = p->place.end > p->place.start ? p->place.end : c->length;
    if (bk_seq_ramp(t, lane, p->place.start, end, (float)from, (float)to, (bk_seq_curve)cv) != BK_OK)
        return bkl_fail(c->lib, p->path, "can't place that ramp");
    return 1;
}

static int make_wave(ctx_t *c, part_t *p, bk_sequence *t) {
    int lane = bkl_lane(c->lib, t, p->part, c->mixer, c->mix, p->path);
    double period, lo, hi;
    if (lane < 0 || !bkl_num_field(c->lib, p->part, "period", 4.0, &period, p->path) ||
        !bkl_num_field(c->lib, p->part, "lo", 0.0, &lo, p->path) || !bkl_num_field(c->lib, p->part, "hi", 1.0, &hi, p->path))
        return 0;
    const char *wn = bk_json_string(bk_json_get(p->part, "wave"), "sine");
    int w = name_index(wn, k_waves, 5);
    if (w < 0) return bkl_fail(c->lib, p->path, "wave '%s': sine, triangle, saw, random_steps or random_smooth", wn);
    const double end = p->place.end > p->place.start ? p->place.end : c->length;
    if (bk_seq_lane_wave(t, lane, (bk_seq_wave)w, p->place.start, end, period, (float)lo, (float)hi, p->seed) != BK_OK)
        return bkl_fail(c->lib, p->path, "can't place that wave (period > 0)");
    return 1;
}

typedef int (*make_fn)(ctx_t *, part_t *, bk_sequence *);

typedef struct {
    const char *name;
    make_fn fn;
    double step, gate;
    const char *keys[10];
} make_t;

static const make_t k_makes[] = {
    { "notes", make_notes, 1.0, 1.0, { "notes" } },
    { "sequence", make_sequence, 1.0, 1.0, { "sequence" } },
    { "euclid", make_euclid, 0.25, 0.5, { "steps", "pulses", "rotation", "note", "octave" } },
    { "rhythm", make_rhythm, 0.25, 0.5, { "pattern", "note", "octave" } },
    { "progression", make_progression, 4.0, 1.0, { "chords", "markov", "size", "octave", "voicing", "voice_lead" } },
    { "arpeggio", make_arpeggio, 0.25, 0.9, { "chord", "pattern", "octaves" } },
    { "walk", make_walk, 0.5, 0.9, { "octave", "low", "high", "max_step", "pattern" } },
    { "motif", make_motif, 1.0, 1.0, { "motif", "octave", "fit" } },
    { "form", make_form, 1.0, 1.0, { "form", "motifs", "section", "variation", "cadence", "octave", "fit" } },
    { "ramp", make_ramp, 1.0, 1.0, { "param", "from", "to", "curve" } },
    { "wave", make_wave, 1.0, 1.0, { "param", "wave", "period", "lo", "hi" } },
};
#define NUM_MAKES ((int)(sizeof(k_makes) / sizeof(k_makes[0])))

static const char *const k_common[] = { "make", "target", "start", "end", "step", "gate", "velocity", "key", "scale",
                                        "vary", "every", "offset", "chance", "transform" };
#define NUM_COMMON ((int)(sizeof(k_common) / sizeof(k_common[0])))

/* ── Transforms ───────────────────────────────────────────────────── */

static int transforms(ctx_t *c, part_t *p, bk_sequence *t) {
    char p2[480];
    const bk_json *list = bk_json_get(p->part, "transform");
    if (list && bk_json_type_of(list) != BK_JSON_ARRAY) return bkl_fail(c->lib, p->path, "'transform' is a list");
    for (int i = 0; i < bk_json_size(list); i++) {
        const bk_json *op = bk_json_at(list, i);
        snprintf(p2, sizeof(p2), "%s.transform.%d", p->path, i);
        const char *k = bk_json_key(op, 0);
        const bk_json *v = bk_json_at(op, 0);
        if (bk_json_size(op) != 1 || !k) return bkl_fail(c->lib, p2, "a transform is { \"name\": value }");
        double a = bkl_is_number(v) ? bk_json_number(v, 0) : bk_json_number(bk_json_at(v, 0), NAN);
        double b = bk_json_number(bk_json_at(v, 1), NAN);
        uint32_t sd = mix32(p->seed ^ (uint32_t)(i + 1) * 0x27d4eb2du);
        int pair = bk_json_size(v) == 2 && isfinite(a) && isfinite(b);
        if (strcmp(k, "transpose") == 0 && bkl_is_number(v)) bk_seq_transpose(t, (float)a);
        else if (strcmp(k, "transpose_scale") == 0 && bkl_is_number(v)) bk_seq_transpose_scale(t, p->key, (bk_scale)p->scale, (int)a);
        else if (strcmp(k, "thin") == 0 && bkl_is_number(v)) bk_seq_thin(t, (float)a, sd);
        else if (strcmp(k, "quantize") == 0 && pair) bk_seq_quantize(t, a, (float)b);
        else if (strcmp(k, "swing") == 0 && pair) bk_seq_swing(t, a, (float)b);
        else if (strcmp(k, "humanize") == 0 && pair) bk_seq_humanize(t, a, (float)b, sd);
        else if (strcmp(k, "velocity") == 0 && pair) bk_seq_velocity(t, (float)a, (float)b);
        else
            return bkl_fail(c->lib, p2, "'%s': transpose n, transpose_scale n, thin keep, quantize [grid, strength], "
                            "swing [grid, amount], humanize [timing, velocity] or velocity [scale, offset]", k);
    }
    return 1;
}

/* ── Composing ────────────────────────────────────────────────────── */

static const char *const k_score_keys[] = { "kind", "name", "length", "mixer", "seed", "key", "scale", "motifs", "parts", NULL };

static int compose_part(ctx_t *c, const char *pname, const bk_json *part, const char *path, bk_sequence *out) {
    part_t p;
    memset(&p, 0, sizeof(p));
    p.part = part;
    p.path = path;
    const char *mname = bk_json_string(bk_json_get(part, "make"), NULL);
    const make_t *mk = NULL;
    for (int i = 0; i < NUM_MAKES && mname; i++)
        if (strcmp(k_makes[i].name, mname) == 0) mk = &k_makes[i];
    if (!mk) return bkl_fail(c->lib, path, "'make' is notes, sequence, euclid, rhythm, progression, arpeggio, walk, "
                                           "motif, form, ramp or wave");
    const char *keys[NUM_COMMON + 11];
    int nk = 0;
    for (int i = 0; i < NUM_COMMON; i++) keys[nk++] = k_common[i];
    for (int i = 0; i < 10 && mk->keys[i]; i++) keys[nk++] = mk->keys[i];
    keys[nk] = NULL;
    bkl_check_keys(c->lib, part, path, keys);

    double every, offset, chance;
    int vary;
    if (!bkl_num_field(c->lib, part, "every", 1.0, &every, path) || !bkl_num_field(c->lib, part, "offset", 0.0, &offset, path) ||
        !bkl_num_field(c->lib, part, "chance", 1.0, &chance, path) || !bkl_bool_field(c->lib, part, "vary", 1, &vary, path))
        return 0;
    if (every < 1) return bkl_fail(c->lib, path, "'every' must be >= 1");
    if ((long)c->pass % (long)every != (long)offset % (long)every) return 1;          /* not this pass */
    if (chance < 1.0 && (double)mix32(seed_of(c->seed, pname, c->pass + 1) ^ 0xC4A2CEu) / 4294967296.0 >= chance)
        return 1;                                                                    /* left out this time */
    p.seed = seed_of(c->seed, pname, vary ? c->pass + 1 : 0);
    p.key = c->key;
    p.scale = c->scale;
    if (bk_json_get(part, "key") && !bkl_pitch_class(bk_json_get(part, "key"), &p.key))
        return bkl_fail(c->lib, path, "'key' is a note name (\"F#\") or 0 .. 11");
    if (bk_json_get(part, "scale") && !bkl_scale_of(bk_json_get(part, "scale"), &p.scale))
        return bkl_fail(c->lib, path, "no scale '%s'", bk_json_string(bk_json_get(part, "scale"), "?"));
    if (!bkl_target_of(c->lib, bk_json_get(part, "target"), c->mix, path, &p.target)) return 0;
    double start, end, step, gate, vel;
    if (!bkl_num_field(c->lib, part, "start", 0.0, &start, path) || !bkl_num_field(c->lib, part, "end", 0.0, &end, path) ||
        !bkl_num_field(c->lib, part, "step", mk->step, &step, path) ||
        !bkl_num_field(c->lib, part, "gate", mk->gate, &gate, path) ||
        !bkl_num_field(c->lib, part, "velocity", 0.8, &vel, path))
        return 0;
    if (!(step > 0.0) || !(gate > 0.0)) return bkl_fail(c->lib, path, "'step' and 'gate' must be > 0");
    p.place = (bk_seq_place){ start, end, step, gate, (float)vel, p.target };

    /* the part works on its own sequence, holding the chords so far */
    bk_sequence *t = bk_sequence_new(c->length);
    if (!t) return bkl_fail(c->lib, path, "out of memory");
    for (int i = 0; i < bk_sequence_num_harmonies(out); i++) {
        double b;
        const bk_harmony *h = bk_sequence_harmony_marker(out, i, &b);
        bk_sequence_add_harmony(t, b, h);
    }
    int ok = mk->fn(c, &p, t) && transforms(c, &p, t);
    if (ok && bk_sequence_merge(out, t, 0.0) != BK_OK) ok = bkl_fail(c->lib, path, "too many notes");
    bk_sequence_free(t);
    return ok;
}

bk_sequence *bkl_compose(bk_library *lib, const char *name, uint32_t pass) {
    const bk_json *item = bk_library_item(lib, name);
    char path[256], p2[400];
    snprintf(path, sizeof(path), "items.%s", name);
    if (!item) return bkl_fail(lib, "items", "no item '%s'", name), NULL;
    if (strcmp(bkl_kind_of(item), "score") != 0) return bkl_fail(lib, path, "not a score"), NULL;
    if (lib->depth >= 64) return bkl_fail(lib, path, "scores nest too deeply"), NULL;
    bkl_check_keys(lib, item, path, k_score_keys);
    ctx_t c;
    memset(&c, 0, sizeof(c));
    c.lib = lib;
    c.score = item;
    c.score_name = name;
    c.pass = pass;
    double len, seed;
    if (!bkl_num_field(lib, item, "length", 16.0, &len, path) || !bkl_num_field(lib, item, "seed", 1.0, &seed, path))
        return NULL;
    if (!(len > 0.0)) return bkl_fail(lib, path, "'length' must be > 0"), NULL;
    c.length = len;
    c.seed = (uint32_t)(int64_t)seed;
    if (bk_json_get(item, "key") && !bkl_pitch_class(bk_json_get(item, "key"), &c.key))
        return bkl_fail(lib, path, "'key' is a note name (\"F#\") or 0 .. 11"), NULL;
    if (bk_json_get(item, "scale") && !bkl_scale_of(bk_json_get(item, "scale"), &c.scale))
        return bkl_fail(lib, path, "no scale '%s'", bk_json_string(bk_json_get(item, "scale"), "?")), NULL;
    if (!bkl_mixer_of(lib, item, path, &c.mixer, &c.mix)) return NULL;
    const bk_json *parts = bk_json_get(item, "parts");
    if (parts && bk_json_type_of(parts) != BK_JSON_OBJECT) return bkl_fail(lib, path, "'parts' must be an object"), NULL;
    bk_sequence *out = bk_sequence_new(len);
    if (!out) return bkl_fail(lib, path, "out of memory"), NULL;
    lib->building[lib->depth++] = (char *)name;
    int ok = 1;
    for (int i = 0; i < bk_json_size(parts) && ok; i++) {
        snprintf(p2, sizeof(p2), "%s.parts.%s", path, bk_json_key(parts, i));
        ok = compose_part(&c, bk_json_key(parts, i), bk_json_at(parts, i), p2, out);
    }
    lib->depth--;
    if (!ok) { bk_sequence_free(out); return NULL; }
    bk_sequence_sort(out);
    return out;
}

bk_sequence *bk_library_compose(bk_library *lib, const char *score, uint32_t pass) {
    if (!lib || !score) return NULL;
    lib->error[0] = 0;
    lib->depth = 0;
    return bkl_compose(lib, score, pass);
}

/* ── Following a score on a player ────────────────────────────────── */

static bkl_follow *follow_of(bk_library *lib, const bk_engine *e, int player) {
    for (int i = 0; i < lib->nfollow; i++)
        if (lib->follow[i].engine == e && lib->follow[i].player == player) return &lib->follow[i];
    return NULL;
}

static void follow_remove(bk_library *lib, int i) {
    free(lib->follow[i].score);
    lib->follow[i] = lib->follow[--lib->nfollow];
}

void bkl_follow_clear(bk_library *lib, const bk_engine *e) {
    for (int i = lib->nfollow - 1; i >= 0; i--)
        if (!e || lib->follow[i].engine == e) follow_remove(lib, i);
    if (!e) { free(lib->follow); lib->follow = NULL; lib->capfollow = 0; }
}

int bk_library_play_score(bk_library *lib, bk_engine *e, int player, const char *score, double when) {
    if (!lib || !e) return 0;
    bk_music_time t;
    bk_engine_time(e, &t);
    if (player < 0 || player >= t.num_players) return bkl_fail(lib, "play_score", "no player %d", player);
    bkl_follow *f = follow_of(lib, e, player);
    if (!score) {
        if (f) follow_remove(lib, (int)(f - lib->follow));
        return 1;
    }
    lib->error[0] = 0;
    lib->depth = 0;
    char *name = bkl_dup_str(score);
    bk_sequence *s = name ? bkl_compose(lib, score, 0) : NULL;
    if (!s) { free(name); return 0; }
    if (!f) {
        if (lib->nfollow == lib->capfollow) {
            int cap = lib->capfollow ? lib->capfollow * 2 : 8;
            bkl_follow *nf = (bkl_follow *)realloc(lib->follow, (size_t)cap * sizeof(bkl_follow));
            if (!nf) { free(name); bk_sequence_free(s); return bkl_fail(lib, "play_score", "out of memory"); }
            lib->follow = nf;
            lib->capfollow = cap;
        }
        f = &lib->follow[lib->nfollow++];
        memset(f, 0, sizeof(*f));
    } else {
        free(f->score);
    }
    f->engine = e;
    f->player = player;
    f->score = name;
    f->next_pass = 1;
    f->waiting = 1;
    f->mark = t.switches[player];
    if (!bk_engine_queue(e, player, s, when)) {
        bk_sequence_free(s);
        follow_remove(lib, (int)(f - lib->follow));
        return bkl_fail(lib, "play_score", "the engine's command queue is full");
    }
    return 1;
}

int bk_library_update(bk_library *lib, bk_engine *e) {
    if (!lib || !e) return 0;
    bk_music_time t;
    bk_engine_time(e, &t);
    int failed = 0;
    for (int i = lib->nfollow - 1; i >= 0; i--) {
        bkl_follow *f = &lib->follow[i];
        if (f->engine != e) continue;
        if (f->waiting && t.switches[f->player] != f->mark) f->waiting = 0;   /* the pass we queued is playing */
        if (f->waiting || !t.playing) continue;
        lib->error[0] = 0;
        lib->depth = 0;
        bk_sequence *s = bkl_compose(lib, f->score, f->next_pass);
        if (!s) { follow_remove(lib, i); failed++; continue; }   /* stops following; the error says why */
        if (!bk_engine_queue(e, f->player, s, BK_AT_LOOP)) { bk_sequence_free(s); continue; }   /* full: next time */
        f->waiting = 1;
        f->mark = t.switches[f->player];
        f->next_pass++;
    }
    bk_engine_collect(e);
    return failed;
}

uint32_t bk_library_score_pass(const bk_library *lib, const bk_engine *e, int player) {
    if (!lib) return 0;
    for (int i = 0; i < lib->nfollow; i++)
        if (lib->follow[i].engine == e && lib->follow[i].player == player) {
            uint32_t queued = lib->follow[i].next_pass - 1u;   /* the last pass handed to the engine */
            return lib->follow[i].waiting ? (queued ? queued - 1u : 0u) : queued;
        }
    return 0;
}
