/*
 * bk_sequence — see include/bekkr/sequence.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Handover between threads: the host publishes a sequence into a
 * single `pending` slot with an atomic exchange (whoever takes a pointer
 * out of the slot owns it); the audio thread hands finished sequences
 * back through a single-producer, single-consumer ring. The audio thread
 * never allocates or frees.
 */
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "atomic_common.h"
#include "internal.h"
#include "bekkr/sequence.h"

/* ── Sequences ────────────────────────────────────────────────────── */

typedef struct {
    int target, param;
    bk_seq_point *pts;
    int n, cap;
} lane_t;

typedef struct { double beat; bk_harmony h; } marker_t;

struct bk_sequence {
    double length;
    marker_t *marks;
    int nm, capm;
    bk_seq_note *notes;
    int n, cap;
    lane_t *lanes;
    int nl, capl;
    int when;               /* bk_seq_switch, set when queued */
    double switch_beat;     /* bk_sequence_player_queue_at: the song beat to switch at */
    int once;               /* bk_sequence_player_play_once_at */
};

static int grow(void **arr, int *cap, int need, size_t elem) {
    if (need <= *cap) return 1;
    int c = *cap ? *cap : 16;
    while (c < need) c *= 2;
    void *n = realloc(*arr, (size_t)c * elem);
    if (!n) return 0;
    *arr = n;
    *cap = c;
    return 1;
}

bk_sequence *bk_sequence_new(double length) {
    if (!(length > 0.0) || !isfinite(length)) return NULL;
    bk_sequence *s = (bk_sequence *)calloc(1, sizeof(*s));
    if (s) s->length = length;
    return s;
}

void bk_sequence_clear(bk_sequence *s) {
    if (!s) return;
    for (int i = 0; i < s->nl; i++) free(s->lanes[i].pts);
    s->n = 0;
    s->nl = 0;
    s->nm = 0;
}

void bk_sequence_free(bk_sequence *s) {
    if (!s) return;
    bk_sequence_clear(s);
    free(s->notes);
    free(s->lanes);
    free(s->marks);
    free(s);
}

bk_sequence *bk_sequence_clone(const bk_sequence *s) {
    if (!s) return NULL;
    bk_sequence *c = bk_sequence_new(s->length);
    if (!c) return NULL;
    if (s->n && !grow((void **)&c->notes, &c->cap, s->n, sizeof(bk_seq_note))) goto oom;
    if (s->n) memcpy(c->notes, s->notes, (size_t)s->n * sizeof(bk_seq_note));
    c->n = s->n;
    if (s->nm && !grow((void **)&c->marks, &c->capm, s->nm, sizeof(marker_t))) goto oom;
    if (s->nm) memcpy(c->marks, s->marks, (size_t)s->nm * sizeof(marker_t));
    c->nm = s->nm;
    if (s->nl && !grow((void **)&c->lanes, &c->capl, s->nl, sizeof(lane_t))) goto oom;
    for (int i = 0; i < s->nl; i++) {
        lane_t *d = &c->lanes[i];
        const lane_t *l = &s->lanes[i];
        memset(d, 0, sizeof(*d));
        d->target = l->target;
        d->param = l->param;
        c->nl = i + 1;
        if (l->n && !grow((void **)&d->pts, &d->cap, l->n, sizeof(bk_seq_point))) goto oom;
        if (l->n) memcpy(d->pts, l->pts, (size_t)l->n * sizeof(bk_seq_point));
        d->n = l->n;
    }
    return c;
oom:
    bk_sequence_free(c);
    return NULL;
}

double bk_sequence_length(const bk_sequence *s) { return s ? s->length : 0.0; }

void bk_sequence_set_length(bk_sequence *s, double length) {
    if (s && length > 0.0 && isfinite(length)) s->length = length;
}

/* First index whose start is > x (upper bound). */
static int notes_after(const bk_sequence *s, double x) {
    int lo = 0, hi = s->n;
    while (lo < hi) {
        int m = (lo + hi) / 2;
        if (s->notes[m].start <= x) lo = m + 1; else hi = m;
    }
    return lo;
}

/* First index whose start is >= x (lower bound). */
static int notes_from(const bk_sequence *s, double x) {
    int lo = 0, hi = s->n;
    while (lo < hi) {
        int m = (lo + hi) / 2;
        if (s->notes[m].start < x) lo = m + 1; else hi = m;
    }
    return lo;
}

bk_status bk_sequence_add_note(bk_sequence *s, double start, double length,
                               float key, float velocity, int target) {
    if (!s || !(start >= 0.0) || !isfinite(start) || !(length > 0.0) || !isfinite(length) ||
        !(key == key) || !(velocity == velocity))
        return BK_ERR_ARGUMENT;
    if (!grow((void **)&s->notes, &s->cap, s->n + 1, sizeof(bk_seq_note))) return BK_ERR_OUT_OF_MEMORY;
    int at = notes_after(s, start);
    memmove(s->notes + at + 1, s->notes + at, (size_t)(s->n - at) * sizeof(bk_seq_note));
    s->notes[at] = (bk_seq_note){ start, length, key, velocity, target };
    s->n++;
    return BK_OK;
}

int bk_sequence_num_notes(const bk_sequence *s) { return s ? s->n : 0; }
bk_seq_note *bk_sequence_notes(bk_sequence *s) { return s ? s->notes : NULL; }
const bk_seq_note *bk_sequence_notes_const(const bk_sequence *s) { return s ? s->notes : NULL; }

void bk_sequence_remove_note(bk_sequence *s, int i) {
    if (!s || i < 0 || i >= s->n) return;
    memmove(s->notes + i, s->notes + i + 1, (size_t)(s->n - i - 1) * sizeof(bk_seq_note));
    s->n--;
}

void bk_sequence_sort(bk_sequence *s) {
    if (!s) return;
    for (int i = 1; i < s->n; i++) {   /* insertion sort: stable, fast when nearly sorted */
        bk_seq_note x = s->notes[i];
        int j = i - 1;
        while (j >= 0 && s->notes[j].start > x.start) { s->notes[j + 1] = s->notes[j]; j--; }
        s->notes[j + 1] = x;
    }
}

int bk_sequence_lane(bk_sequence *s, int target, int param) {
    if (!s || param < 0) return -1;
    for (int i = 0; i < s->nl; i++)
        if (s->lanes[i].target == target && s->lanes[i].param == param) return i;
    if (!grow((void **)&s->lanes, &s->capl, s->nl + 1, sizeof(lane_t))) return -1;
    lane_t *l = &s->lanes[s->nl];
    memset(l, 0, sizeof(*l));
    l->target = target;
    l->param = param;
    return s->nl++;
}

int bk_sequence_num_lanes(const bk_sequence *s) { return s ? s->nl : 0; }

void bk_sequence_lane_info(const bk_sequence *s, int lane, int *target, int *param) {
    int ok = s && lane >= 0 && lane < s->nl;
    if (target) *target = ok ? s->lanes[lane].target : 0;
    if (param) *param = ok ? s->lanes[lane].param : -1;
}

bk_status bk_sequence_add_point(bk_sequence *s, int lane, double beat, float value,
                                bk_seq_curve curve) {
    if (!s || lane < 0 || lane >= s->nl || !(beat >= 0.0) || !isfinite(beat) || !(value == value))
        return BK_ERR_ARGUMENT;
    lane_t *l = &s->lanes[lane];
    int c = curve == BK_SEQ_LINEAR || curve == BK_SEQ_SMOOTH ? (int)curve : BK_SEQ_STEP;
    int at = 0;
    while (at < l->n && l->pts[at].beat < beat) at++;
    if (at < l->n && l->pts[at].beat == beat) {
        l->pts[at].value = value;
        l->pts[at].curve = c;
        return BK_OK;
    }
    if (!grow((void **)&l->pts, &l->cap, l->n + 1, sizeof(bk_seq_point))) return BK_ERR_OUT_OF_MEMORY;
    memmove(l->pts + at + 1, l->pts + at, (size_t)(l->n - at) * sizeof(bk_seq_point));
    l->pts[at] = (bk_seq_point){ beat, value, c };
    l->n++;
    return BK_OK;
}

int bk_sequence_num_points(const bk_sequence *s, int lane) {
    return s && lane >= 0 && lane < s->nl ? s->lanes[lane].n : 0;
}

const bk_seq_point *bk_sequence_points(const bk_sequence *s, int lane) {
    return s && lane >= 0 && lane < s->nl ? s->lanes[lane].pts : NULL;
}

void bk_sequence_clear_lane(bk_sequence *s, int lane) {
    if (s && lane >= 0 && lane < s->nl) s->lanes[lane].n = 0;
}

static float lane_eval(const lane_t *l, double beat) {
    if (l->n == 0) return 0.0f;
    if (beat <= l->pts[0].beat) return l->pts[0].value;
    int lo = 0, hi = l->n;           /* last point with beat <= x */
    while (hi - lo > 1) {
        int m = (lo + hi) / 2;
        if (l->pts[m].beat <= beat) lo = m; else hi = m;
    }
    const bk_seq_point *a = &l->pts[lo];
    if (lo == l->n - 1 || a->curve == BK_SEQ_STEP) return a->value;
    const bk_seq_point *b = &l->pts[lo + 1];
    double x = (beat - a->beat) / (b->beat - a->beat);
    if (a->curve == BK_SEQ_SMOOTH) x = 0.5 - 0.5 * cos(BK_PI * x);
    return (float)((double)a->value + ((double)b->value - (double)a->value) * x);
}

float bk_sequence_lane_value(const bk_sequence *s, int lane, double beat) {
    if (!s || lane < 0 || lane >= s->nl) return 0.0f;
    return lane_eval(&s->lanes[lane], beat);
}

bk_status bk_sequence_add_harmony(bk_sequence *s, double beat, const bk_harmony *h) {
    if (!s || !h || !(beat >= 0.0) || !isfinite(beat)) return BK_ERR_ARGUMENT;
    bk_harmony c = *h;
    if (c.chord_size < 0) c.chord_size = 0;
    if (c.chord_size > BK_HARMONY_MAX_CHORD) c.chord_size = BK_HARMONY_MAX_CHORD;
    c.key = ((c.key % 12) + 12) % 12;
    int at = 0;
    while (at < s->nm && s->marks[at].beat < beat) at++;
    if (at < s->nm && s->marks[at].beat == beat) { s->marks[at].h = c; return BK_OK; }
    if (!grow((void **)&s->marks, &s->capm, s->nm + 1, sizeof(marker_t))) return BK_ERR_OUT_OF_MEMORY;
    memmove(s->marks + at + 1, s->marks + at, (size_t)(s->nm - at) * sizeof(marker_t));
    s->marks[at] = (marker_t){ beat, c };
    s->nm++;
    return BK_OK;
}

int bk_sequence_num_harmonies(const bk_sequence *s) { return s ? s->nm : 0; }

const bk_harmony *bk_sequence_harmony_marker(const bk_sequence *s, int i, double *beat) {
    if (!s || i < 0 || i >= s->nm) return NULL;
    if (beat) *beat = s->marks[i].beat;
    return &s->marks[i].h;
}

const bk_harmony *bk_sequence_harmony_at(const bk_sequence *s, double beat) {
    if (!s || s->nm == 0) return NULL;
    int lo = 0, hi = s->nm;   /* first marker after beat */
    while (lo < hi) {
        int m = (lo + hi) / 2;
        if (s->marks[m].beat <= beat) lo = m + 1; else hi = m;
    }
    return &s->marks[lo > 0 ? lo - 1 : s->nm - 1].h;
}

bk_status bk_sequence_merge(bk_sequence *dst, const bk_sequence *src, double offset) {
    if (!dst || !src || !isfinite(offset)) return BK_ERR_ARGUMENT;
    for (int i = 0; i < src->nm; i++) {
        if (src->marks[i].beat + offset < 0.0) continue;
        bk_status st = bk_sequence_add_harmony(dst, src->marks[i].beat + offset, &src->marks[i].h);
        if (st != BK_OK) return st;
    }
    for (int i = 0; i < src->n; i++) {
        const bk_seq_note *n = &src->notes[i];
        if (n->start + offset < 0.0) continue;
        bk_status st = bk_sequence_add_note(dst, n->start + offset, n->length, n->key, n->velocity, n->target);
        if (st != BK_OK) return st;
    }
    for (int i = 0; i < src->nl; i++) {
        const lane_t *l = &src->lanes[i];
        int d = bk_sequence_lane(dst, l->target, l->param);
        if (d < 0) return BK_ERR_OUT_OF_MEMORY;
        for (int k = 0; k < l->n; k++) {
            if (l->pts[k].beat + offset < 0.0) continue;
            bk_status st = bk_sequence_add_point(dst, d, l->pts[k].beat + offset, l->pts[k].value,
                                                 (bk_seq_curve)l->pts[k].curve);
            if (st != BK_OK) return st;
        }
    }
    return BK_OK;
}

/* ── Player ───────────────────────────────────────────────────────── */

#define RETIRE_RING 32
#define SWITCH_AT_BEAT 100   /* internal bk_seq_switch value: switch_beat holds the beat */
/* Rounding tolerance, in frames: absorbs the error of a transport added
 * up block by block. Blocks own beats [start - tol, end - tol), the same
 * line frame_of() draws, so an event is never clamped into the wrong
 * block. */
#define FRAME_TOL 1e-6
#define SCRATCH 1024

typedef struct { double end; float key; int target; } sounding_t;

struct bk_sequence_player {
    float  sample_rate;
    double origin;
    int    loop, resolution;
    bk_sequence *pending;            /* host -> audio, exchanged atomically */
    bk_sequence *held;               /* audio: taken, waiting for its switch point */
    bk_sequence *cur;                /* audio: playing */
    bk_sequence *ring[RETIRE_RING];  /* audio -> host */
    int ring_head, ring_tail;        /* written by audio / by host */
    sounding_t sounding[BK_SEQ_MAX_SOUNDING];
    int nsounding;
    int playing;
    double expected;                 /* where the next block should start */
    int    clock;                    /* frames since playing began, mod resolution:
                                        the ramp grid doesn't depend on block size */
    bk_harmony harmony;              /* the marker in effect, copied */
    int    has_harmony;
    float lane_last[BK_SEQ_MAX_LANES];
    unsigned char lane_sent[BK_SEQ_MAX_LANES];
    int   dens_target[BK_SEQ_MAX_DENSITY];
    float dens[BK_SEQ_MAX_DENSITY];
    int   ndens;
    float dens_all;                  /* target -1 */
    double bar;                      /* beats in a bar, from the transport */
    int dropped;
    uint32_t switches;
    bk_event scratch[SCRATCH];
    int nscratch;
    /* the block being rendered */
    double b0, bpf;
    int frames;
};

bk_sequence_player *bk_sequence_player_new(float sample_rate) {
    if (!(sample_rate > 0.0f)) return NULL;
    bk_sequence_player *p = (bk_sequence_player *)calloc(1, sizeof(*p));
    if (!p) return NULL;
    p->sample_rate = sample_rate;
    p->loop = 1;
    p->resolution = 32;
    p->dens_all = 1.0f;
    p->bar = 4.0;
    return p;
}

void bk_sequence_player_free(bk_sequence_player *p) {
    if (!p) return;
    bk_sequence_free(p->pending);
    bk_sequence_free(p->held);
    bk_sequence_free(p->cur);
    bk_sequence *s;
    while ((s = bk_sequence_player_retired(p))) bk_sequence_free(s);
    free(p);
}

void bk_sequence_player_set_origin(bk_sequence_player *p, double beat) {
    if (p && isfinite(beat)) p->origin = beat;
}
void bk_sequence_player_set_loop(bk_sequence_player *p, int loop) { if (p) p->loop = loop != 0; }
void bk_sequence_player_set_resolution(bk_sequence_player *p, int frames) {
    if (!p) return;
    p->resolution = frames < 1 ? 1 : frames > 4096 ? 4096 : frames;
    p->clock = 0;
}

bk_sequence *bk_sequence_player_queue(bk_sequence_player *p, bk_sequence *s, bk_seq_switch when) {
    if (!p) return s;
    if (s) s->when = (int)when;
    return (bk_sequence *)BK_XCHG_PTR(&p->pending, s);
}

bk_sequence *bk_sequence_player_queue_at(bk_sequence_player *p, bk_sequence *s, double beat) {
    if (!p) return s;
    if (s) {
        s->when = SWITCH_AT_BEAT;
        s->switch_beat = isfinite(beat) ? beat : -1e300;
        s->once = 0;
    }
    return (bk_sequence *)BK_XCHG_PTR(&p->pending, s);
}

bk_sequence *bk_sequence_player_play_once_at(bk_sequence_player *p, bk_sequence *s, double beat) {
    if (!p) return s;
    if (s) {
        s->when = SWITCH_AT_BEAT;
        s->switch_beat = isfinite(beat) ? beat : -1e300;
        s->once = 1;
    }
    return (bk_sequence *)BK_XCHG_PTR(&p->pending, s);
}

bk_sequence *bk_sequence_player_retired(bk_sequence_player *p) {
    if (!p) return NULL;
    int tail = p->ring_tail;
    if (tail == BK_LOAD_INT(&p->ring_head)) return NULL;
    bk_sequence *s = p->ring[tail % RETIRE_RING];
    BK_STORE_INT(&p->ring_tail, tail + 1);
    return s;
}

static int ring_space(const bk_sequence_player *p) {
    return RETIRE_RING - (p->ring_head - BK_LOAD_INT((int *)&p->ring_tail));
}

static void retire(bk_sequence_player *p, bk_sequence *s) {
    if (!s) return;
    p->ring[p->ring_head % RETIRE_RING] = s;   /* space was checked before taking */
    BK_STORE_INT(&p->ring_head, p->ring_head + 1);
}

int bk_sequence_player_dropped(const bk_sequence_player *p) { return p ? p->dropped : 0; }
uint32_t bk_sequence_player_switches(const bk_sequence_player *p) { return p ? p->switches : 0; }

const bk_harmony *bk_sequence_player_harmony(const bk_sequence_player *p) {
    return p && p->has_harmony ? &p->harmony : NULL;
}

void bk_sequence_player_reset(bk_sequence_player *p) {
    if (!p) return;
    p->nsounding = 0;
    p->playing = 0;
    memset(p->lane_sent, 0, sizeof(p->lane_sent));
}

static void emit(bk_sequence_player *p, int frame, int type, int target, int param,
                 float value, float velocity) {
    if (p->nscratch >= SCRATCH) { p->dropped++; return; }
    p->scratch[p->nscratch++] = (bk_event){ frame, (int16_t)type, (int16_t)target, param, value, velocity, 0.0f, 0.0f };
}

static int frame_of(const bk_sequence_player *p, double beat) {
    double f = floor((beat - p->b0) / p->bpf + FRAME_TOL);
    if (f < 0.0) return 0;
    if (f > (double)(p->frames - 1)) return p->frames - 1;
    return (int)f;
}

static void release(bk_sequence_player *p, int i, int frame) {
    const sounding_t *s = &p->sounding[i];
    emit(p, frame, BK_EVENT_NOTE_OFF, s->target, 0, bk_note_to_hz(s->key), 0.0f);
    p->sounding[i] = p->sounding[--p->nsounding];
}

static void release_all(bk_sequence_player *p) {
    while (p->nsounding > 0) release(p, p->nsounding - 1, 0);
}

float bk_sequence_player_density(const bk_sequence_player *p, int target) {
    if (!p) return 1.0f;
    for (int i = 0; i < p->ndens; i++)
        if (p->dens_target[i] == target) return p->dens[i];
    return p->dens_all;
}

void bk_sequence_player_set_density(bk_sequence_player *p, int target, float density) {
    if (!p || !(density == density)) return;
    density = density < 0.0f ? 0.0f : density > 1.0f ? 1.0f : density;
    if (target < 0) { p->dens_all = density; return; }
    for (int i = 0; i < p->ndens; i++)
        if (p->dens_target[i] == target) { p->dens[i] = density; return; }
    if (p->ndens >= BK_SEQ_MAX_DENSITY) return;
    p->dens_target[p->ndens] = target;
    p->dens[p->ndens++] = density;
}

/* Where a note ranks for thinning, 0 .. 1 (kept while below the
 * density): its metric level, a quarter each (bar downbeats, beats,
 * eighths, the rest), then a hash of the note within the level. Notes
 * within 1/25 beat of a grid line count as on it, so humanized timing
 * keeps its place. */
static float note_rank(const bk_sequence_player *p, const bk_seq_note *n) {
    const double eps = 0.04;
    double x = n->start, r;
    int level = 3;
    if ((r = fmod(x, p->bar)) < eps || p->bar - r < eps) level = 0;
    else if ((r = fmod(x, 1.0)) < eps || 1.0 - r < eps) level = 1;
    else if ((r = fmod(x, 0.5)) < eps || 0.5 - r < eps) level = 2;
    uint32_t h = (uint32_t)(int64_t)llround(x * 960.0) * 0x9E3779B1u;
    h ^= (uint32_t)(int32_t)lrintf(n->key * 100.0f) * 0x85EBCA77u;
    h ^= (uint32_t)n->target * 0xC2B2AE3Du;
    h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12; h *= 0x297A2D39u; h ^= h >> 15;
    return ((float)level + (float)(h >> 8) / 16777216.0f) * 0.25f;
}

static void note_on(bk_sequence_player *p, const bk_seq_note *n, double at) {
    float d = bk_sequence_player_density(p, n->target);
    if (d < 1.0f && !(note_rank(p, n) < d)) return;   /* thinned out */
    int frame = frame_of(p, at);
    for (int j = p->nsounding - 1; j >= 0; j--)   /* re-struck: release the old one */
        if (p->sounding[j].target == n->target && fabsf(p->sounding[j].key - n->key) < 1e-4f)
            release(p, j, frame);
    if (p->nsounding >= BK_SEQ_MAX_SOUNDING) { p->dropped++; return; }
    float vel = n->velocity < 0.0f ? 0.0f : n->velocity > 1.0f ? 1.0f : n->velocity;
    emit(p, frame, BK_EVENT_NOTE_ON, n->target, 0, bk_note_to_hz(n->key), vel);
    /* end at least a frame after the start, so the off sorts after the on */
    double end = at + n->length, min_end = p->b0 + ((double)frame + 1.5) * p->bpf;
    p->sounding[p->nsounding++] = (sounding_t){ end > min_end ? end : min_end, n->key, n->target };
}

/* First point at or after beat x. */
static int points_from(const lane_t *l, double x) {
    int lo = 0, hi = l->n;
    while (lo < hi) {
        int m = (lo + hi) / 2;
        if (l->pts[m].beat < x) lo = m + 1; else hi = m;
    }
    return lo;
}

/* Position within the sequence of song beat x. */
static double seq_pos(const bk_sequence_player *p, const bk_sequence *s, double x) {
    double r = x - p->origin;
    if (p->loop) r -= floor(r / s->length) * s->length;
    return r;
}

static void send_lane(bk_sequence_player *p, int li, const lane_t *l, int frame, float v) {
    if (p->lane_sent[li] && p->lane_last[li] == v) return;
    p->lane_sent[li] = 1;
    p->lane_last[li] = v;
    emit(p, frame, BK_EVENT_PARAM, l->target, l->param, v, 0.0f);
}

/* Plays song beats [sa, sb) of `s`, landing on frames [fs, fe). */
static void play(bk_sequence_player *p, const bk_sequence *s, double sa, double sb, int fs, int fe) {
    const double len = s->length, tol = FRAME_TOL * p->bpf;
    sa -= tol;
    sb -= tol;
    long k0 = 0, k1 = 0;
    if (p->loop) {
        k0 = (long)floor((sa - p->origin) / len);
        k1 = (long)floor((sb - p->origin) / len);
    }
    /* notes */
    for (long k = k0; k <= k1; k++) {
        double base = p->origin + (double)k * len;
        double lo = sa - base, hi = sb - base;
        if (p->loop && hi > len) hi = len;
        for (int i = notes_from(s, lo); i < s->n && s->notes[i].start < hi; i++)
            note_on(p, &s->notes[i], base + s->notes[i].start);
    }
    /* automation */
    if (fe <= fs) return;
    const int res = p->resolution;
    for (int li = 0; li < s->nl && li < BK_SEQ_MAX_LANES; li++) {
        const lane_t *l = &s->lanes[li];
        if (l->n == 0) continue;
        double start_beat = p->b0 + (double)fs * p->bpf;
        if (start_beat < sa) start_beat = sa;
        if (!p->lane_sent[li]) send_lane(p, li, l, fs, lane_eval(l, seq_pos(p, s, start_beat)));
        /* breakpoints in order across loop passes, merged with the ramp
         * grid; at the same frame the grid goes first, so a step lands */
        long k = k0;
        double base = p->origin + (double)k * len;
        int pi = points_from(l, sa - base);
        int g = ((p->clock + fs + res - 1) / res) * res - p->clock;   /* first grid frame >= fs */
        for (;;) {
            int pf = INT_MAX;
            while (k <= k1) {
                double hi = sb - base;
                if (p->loop && hi > len) hi = len;
                if (pi < l->n && l->pts[pi].beat < hi) { pf = frame_of(p, base + l->pts[pi].beat); break; }
                k++;
                base = p->origin + (double)k * len;
                pi = 0;
            }
            int gf = g < fe ? g : INT_MAX;
            if (pf == INT_MAX && gf == INT_MAX) break;
            if (gf <= pf) {
                send_lane(p, li, l, gf, lane_eval(l, seq_pos(p, s, p->b0 + (double)gf * p->bpf)));
                g += res;
            } else {
                send_lane(p, li, l, pf, l->pts[pi].value);
                pi++;
            }
        }
    }
}

static int prio(int type) {
    return type == BK_EVENT_NOTE_OFF ? 0 : type == BK_EVENT_NOTE_ON ? 2 : 1;
}

/* Sorts the scratch events (stable) and copies what fits, note-offs
 * first. */
static int finish(bk_sequence_player *p, bk_event *out, int max) {
    bk_event *e = p->scratch;
    int n = p->nscratch;
    for (int i = 1; i < n; i++) {
        bk_event x = e[i];
        int j = i - 1;
        while (j >= 0 && (e[j].frame > x.frame ||
                          (e[j].frame == x.frame && prio(e[j].type) > prio(x.type)))) {
            e[j + 1] = e[j];
            j--;
        }
        e[j + 1] = x;
    }
    if (max < 0 || !out) max = 0;
    if (n <= max) {
        if (n) memcpy(out, e, (size_t)n * sizeof(bk_event));
        return n;
    }
    int offs = 0;
    for (int i = 0; i < n; i++) offs += e[i].type == BK_EVENT_NOTE_OFF;
    int room = max - offs, w = 0;   /* room for the rest, after every off */
    for (int i = 0; i < n && w < max; i++) {
        if (e[i].type != BK_EVENT_NOTE_OFF) {
            if (room <= 0) continue;
            room--;
        }
        out[w++] = e[i];
    }
    p->dropped += n - w;
    return w;
}

/* `at`: the song beat the new sequence takes over. */
static void switch_to_held(bk_sequence_player *p, double at) {
    retire(p, p->cur);
    p->cur = p->held;
    p->held = NULL;
    p->switches++;
    if (p->cur->once) {   /* plays once, from here */
        p->origin = at;
        p->loop = 0;
    }
    memset(p->lane_sent, 0, sizeof(p->lane_sent));
}

/* Where the held sequence takes over: where the playing one next comes
 * round (or ends), or the beat it was queued for, from x on. */
static double next_boundary(const bk_sequence_player *p, double x) {
    if (p->held->when == SWITCH_AT_BEAT) return p->held->switch_beat > x ? p->held->switch_beat : x;
    double len = p->cur->length;
    if (!p->loop) {
        double end = p->origin + len;
        return end > x ? end : x;
    }
    return p->origin + ceil((x - p->origin) / len - 1e-12) * len;
}

int bk_sequence_player_render(bk_sequence_player *p, const bk_transport *t, int frames,
                              bk_event *out, int max_events) {
    if (!p || !t || frames <= 0) return 0;
    p->nscratch = 0;
    p->frames = frames;
    if (ring_space(p) >= 2) {
        bk_sequence *np = (bk_sequence *)BK_XCHG_PTR(&p->pending, NULL);
        if (np) {
            retire(p, p->held);   /* displaced before it played */
            p->held = np;
        }
    }
    const double bpf = t->tempo / 60.0 / (double)p->sample_rate;
    if (!t->playing || !(bpf > 0.0) || !isfinite(bpf) || !isfinite(t->beat)) {
        release_all(p);
        p->playing = 0;
        if (p->held) switch_to_held(p, t->beat);   /* stopped: nothing to wait for */
        return finish(p, out, max_events);
    }
    p->b0 = t->beat;
    p->bpf = bpf;
    {
        int bpb = t->beats_per_bar > 0 ? t->beats_per_bar : 4, unit = t->beat_unit > 0 ? t->beat_unit : 4;
        p->bar = (double)bpb * 4.0 / (double)unit;
    }
    const double b1 = p->b0 + (double)frames * bpf;
    double sa = p->b0;
    if (p->playing && fabs(p->b0 - p->expected) <= 0.5 * bpf) {
        sa = p->expected;   /* continuous: start exactly where the last block ended */
    } else {
        release_all(p);     /* started, or jumped */
        memset(p->lane_sent, 0, sizeof(p->lane_sent));
        p->clock = 0;
    }
    p->playing = 1;
    p->expected = b1;
    if (p->held) {
        if (p->held->when == BK_SEQ_SWITCH_NOW || (!p->cur && p->held->when != SWITCH_AT_BEAT)) {
            switch_to_held(p, sa);
        } else {
            double bnd = next_boundary(p, sa);
            if (bnd < b1 - FRAME_TOL * bpf) {
                int fb = bnd <= sa ? 0 : frame_of(p, bnd);
                if (bnd > sa && p->cur) play(p, p->cur, sa, bnd, frame_of(p, sa), fb);
                switch_to_held(p, bnd > sa ? bnd : sa);
                if (bnd > sa) sa = bnd;
            }
        }
    }
    if (p->cur) {
        int fs = sa <= p->b0 ? 0 : frame_of(p, sa);
        play(p, p->cur, sa, b1, fs, frames);
        const bk_harmony *h = bk_sequence_harmony_at(p->cur, seq_pos(p, p->cur, sa));
        p->has_harmony = h != NULL;
        if (h) p->harmony = *h;
    }
    for (int i = p->nsounding - 1; i >= 0; i--)
        if (p->sounding[i].end < b1 - FRAME_TOL * bpf) release(p, i, frame_of(p, p->sounding[i].end));
    p->clock = (int)(((long)p->clock + frames) % p->resolution);
    return finish(p, out, max_events);
}
