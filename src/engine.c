/*
 * bk_engine — see include/bekkr/engine.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Commands travel through a bounded multi-producer queue (D. Vyukov's
 * bounded MPMC queue, used with one consumer: each slot carries a
 * sequence number, producers claim a slot with a compare-and-swap).
 * Sequences the audio thread lets go of go back through a single-
 * producer ring to bk_engine_collect. The time readout is a seqlock, as
 * in the meters.
 */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "atomic_common.h"
#include "internal.h"
#include "bekkr/engine.h"

#define BLOCK      256          /* largest block handed to the root */
#define MAX_EVENTS 2048         /* events per block */
#define TRASH      1024         /* sequences waiting for bk_engine_collect */
#define QMASK      ((size_t)BK_ENGINE_QUEUE - 1)
#define TOL        1e-6         /* frames: as the player's rounding tolerance */

enum { C_EVENT, C_PLAY, C_SEEK, C_TEMPO, C_SIGNATURE, C_QUEUE, C_ONCE, C_LOOP, C_ORIGIN,
       C_HARMONY_PLAYER, C_HARMONY, C_MACRO };

typedef struct {
    int    type;
    double when;
    double value;
    int    a, b;
    bk_event ev;
    int    n;
    int    players[BK_ENGINE_GROUP];
    bk_sequence *seqs[BK_ENGINE_GROUP];
    bk_harmony harmony;
    double seconds;     /* C_MACRO: glide */
} cmd_t;

typedef struct { size_t seq; cmd_t c; } cell_t;

enum { S_EVENT, S_TEMPO, S_MACRO };

typedef struct {
    double beat;
    int    tempo;       /* S_EVENT, S_TEMPO or S_MACRO */
    double value;
    double seconds;     /* S_MACRO: glide */
    int    macro;
    bk_event ev;
} sched_t;

#define MACRO_STEP 64   /* frames between param updates while a macro moves */

typedef struct {
    double value, target, rate;   /* rate: per frame */
    int    delay;                 /* frames before it starts moving (this block) */
} macro_t;

typedef struct {
    bk_macro_map m;
    int   macro;
    float last;
    int   sent;
} map_t;

struct bk_engine {
    const bk_unit_class *root;
    void  *unit;
    float  sample_rate;
    bk_transport tp;
    bk_sequence_player *players[BK_ENGINE_MAX_PLAYERS];
    int    nplayers;

    cell_t *cells;                  /* the command queue */
    size_t enq, deq;

    sched_t sched[BK_ENGINE_SCHEDULED];
    int    nsched;

    bk_sequence *trash[TRASH];      /* audio -> collect */
    int    trash_head, trash_tail;

    bk_event ev[MAX_EVENTS];
    int    nev;                     /* immediate events gathered for the next block */

    macro_t macros[BK_ENGINE_MAX_MACROS];
    int    nmacros;
    map_t  maps[BK_ENGINE_MAX_MAPS];
    int    nmaps;
    int    harmony_player;
    bk_harmony manual;              /* bk_engine_harmony */
    int    has_manual;
    bk_harmony harmony;             /* in effect this block */
    int    has_harmony;
    int    tseq;                    /* time readout seqlock */
    bk_music_time snap;
    int64_t frames;
    uint32_t blocks;
    int    dropped;
};

/* ── Setup ────────────────────────────────────────────────────────── */

bk_engine *bk_engine_new(const bk_unit_class *root, float sample_rate) {
    if (!root || !(sample_rate > 0.0f)) return NULL;
    bk_engine *e = (bk_engine *)calloc(1, sizeof(*e));
    if (!e) return NULL;
    e->cells = (cell_t *)calloc(BK_ENGINE_QUEUE, sizeof(cell_t));
    e->unit = bk_unit_new(root, sample_rate);
    if (!e->cells || !e->unit) {
        bk_unit_free(e->unit);
        free(e->cells);
        free(e);
        return NULL;
    }
    for (size_t i = 0; i < BK_ENGINE_QUEUE; i++) e->cells[i].seq = i;
    e->root = root;
    e->sample_rate = sample_rate;
    e->tp = (bk_transport){ 120.0, 0.0, 0, 4, 4, NULL };
    e->harmony_player = 0;
    e->snap.tempo = 120.0;
    e->snap.beats_per_bar = e->snap.beat_unit = 4;
    return e;
}

void bk_engine_collect(bk_engine *e);

void bk_engine_free(bk_engine *e) {
    if (!e) return;
    bk_engine_collect(e);
    for (int i = 0; i < e->nplayers; i++) bk_sequence_player_free(e->players[i]);
    /* sequences still in unread commands */
    while (e->deq != BK_LOAD_SIZE(&e->enq)) {
        cell_t *c = &e->cells[e->deq & QMASK];
        if (BK_LOAD_SIZE(&c->seq) != e->deq + 1) break;
        for (int i = 0; i < c->c.n; i++) bk_sequence_free(c->c.seqs[i]);
        e->deq++;
    }
    bk_unit_free(e->unit);
    free(e->cells);
    free(e);
}

void *bk_engine_unit(bk_engine *e) { return e ? e->unit : NULL; }

static void publish(bk_engine *e);

int bk_engine_add_player(bk_engine *e) {
    if (!e || e->nplayers >= BK_ENGINE_MAX_PLAYERS) return -1;
    bk_sequence_player *p = bk_sequence_player_new(e->sample_rate);
    if (!p) return -1;
    e->players[e->nplayers] = p;
    int i = e->nplayers++;
    publish(e);   /* so the readout knows the player before the first block */
    return i;
}

int bk_engine_add_macro(bk_engine *e, float value) {
    if (!e || e->nmacros >= BK_ENGINE_MAX_MACROS || !(value == value)) return -1;
    value = value < 0.0f ? 0.0f : value > 1.0f ? 1.0f : value;
    e->macros[e->nmacros] = (macro_t){ value, value, 0.0, 0 };
    return e->nmacros++;
}

bk_status bk_engine_macro_map(bk_engine *e, int macro, const bk_macro_map *m) {
    if (!e || !m || macro < 0 || macro >= e->nmacros || e->nmaps >= BK_ENGINE_MAX_MAPS) return BK_ERR_ARGUMENT;
    if (!(m->from >= 0.0f && m->to <= 1.0f && m->from <= m->to) || !isfinite(m->lo) || !isfinite(m->hi))
        return BK_ERR_ARGUMENT;
    if (m->kind == BK_MACRO_DENSITY && (m->target < 0 || m->target >= e->nplayers)) return BK_ERR_ARGUMENT;
    if (m->kind != BK_MACRO_DENSITY && m->kind != BK_MACRO_PARAM) return BK_ERR_ARGUMENT;
    if (m->shape == BK_MACRO_EXP && !(m->lo > 0.0f && m->hi > 0.0f)) return BK_ERR_ARGUMENT;
    if (m->shape != BK_MACRO_LINEAR && m->shape != BK_MACRO_EXP && m->shape != BK_MACRO_FADE)
        return BK_ERR_ARGUMENT;
    e->maps[e->nmaps++] = (map_t){ *m, macro, 0.0f, 0 };
    return BK_OK;
}

float bk_macro_map_value(const bk_macro_map *m, float v) {
    if (!m) return 0.0f;
    float p = m->to > m->from ? (v - m->from) / (m->to - m->from) : (v >= m->to ? 1.0f : 0.0f);
    p = p < 0.0f ? 0.0f : p > 1.0f ? 1.0f : p;
    switch (m->shape) {
    case BK_MACRO_EXP:
        return m->lo * powf(m->hi / m->lo, p);
    case BK_MACRO_FADE: {
        float a = m->lo <= -80.0f ? 0.0f : powf(10.0f, m->lo / 20.0f);
        float b = m->hi <= -80.0f ? 0.0f : powf(10.0f, m->hi / 20.0f);
        float g = sqrtf((1.0f - p) * a * a + p * b * b);
        float db = g > 0.0f ? 20.0f * log10f(g) : -80.0f;
        return db < -80.0f ? -80.0f : db;
    }
    default:
        return m->lo + p * (m->hi - m->lo);
    }
}

/* ── The command queue ────────────────────────────────────────────── */

static int send(bk_engine *e, const cmd_t *c) {
    if (!e) return 0;
    size_t pos = BK_LOAD_SIZE(&e->enq);
    cell_t *cell;
    for (;;) {
        cell = &e->cells[pos & QMASK];
        size_t seq = BK_LOAD_SIZE(&cell->seq);
        if (seq == pos) {
            if (BK_CAS_SIZE(&e->enq, &pos, pos + 1)) break;   /* claimed; else pos reloaded */
        } else if (seq < pos) {
            BK_ADD_INT(&e->dropped, 1);                        /* full */
            return 0;
        } else {
            pos = BK_LOAD_SIZE(&e->enq);
        }
    }
    cell->c = *c;
    BK_STORE_SIZE(&cell->seq, pos + 1);
    return 1;
}

/* The next command, or NULL. */
static cmd_t *peek(bk_engine *e) {
    cell_t *cell = &e->cells[e->deq & QMASK];
    return BK_LOAD_SIZE(&cell->seq) == e->deq + 1 ? &cell->c : NULL;
}

static void pop(bk_engine *e) {
    cell_t *cell = &e->cells[e->deq & QMASK];
    BK_STORE_SIZE(&cell->seq, e->deq + QMASK + 1);
    e->deq++;
}

int bk_engine_event(bk_engine *e, const bk_event *ev, double when) {
    if (!ev) return 0;
    cmd_t c = { C_EVENT, when, 0.0, 0, 0, *ev, 0, { 0 }, { 0 }, { 0 }, 0.0 };
    c.ev.frame = 0;
    return send(e, &c);
}

int bk_engine_note_on(bk_engine *e, int target, float key, float velocity, double when) {
    bk_event ev = { 0, BK_EVENT_NOTE_ON, (int16_t)target, 0, bk_note_to_hz(key), velocity, 0.0f, 0.0f };
    return bk_engine_event(e, &ev, when);
}

int bk_engine_note_off(bk_engine *e, int target, float key, double when) {
    bk_event ev = { 0, BK_EVENT_NOTE_OFF, (int16_t)target, 0, bk_note_to_hz(key), 0.0f, 0.0f, 0.0f };
    return bk_engine_event(e, &ev, when);
}

int bk_engine_param(bk_engine *e, int target, int param, float value, double when) {
    bk_event ev = { 0, BK_EVENT_PARAM, (int16_t)target, param, value, 0.0f, 0.0f, 0.0f };
    return bk_engine_event(e, &ev, when);
}

int bk_engine_sfx(bk_engine *e, int target, int effect, float x, float y, float pitch,
                  float velocity, double when) {
    bk_event ev = { 0, BK_EVENT_TRIGGER, (int16_t)target, effect, pitch, velocity, x, y };
    return bk_engine_event(e, &ev, when);
}

static int simple(bk_engine *e, int type, double value, int a, int b, double when) {
    cmd_t c;
    memset(&c, 0, sizeof(c));
    c.type = type;
    c.value = value;
    c.a = a;
    c.b = b;
    c.when = when;
    return send(e, &c);
}

int bk_engine_play(bk_engine *e, int playing) { return simple(e, C_PLAY, 0.0, playing != 0, 0, BK_NOW); }

int bk_engine_seek(bk_engine *e, double beat) {
    return isfinite(beat) ? simple(e, C_SEEK, beat, 0, 0, BK_NOW) : 0;
}

int bk_engine_tempo(bk_engine *e, double bpm, double when) {
    return bpm > 0.0 && bpm < 1e4 ? simple(e, C_TEMPO, bpm, 0, 0, when) : 0;
}

int bk_engine_time_signature(bk_engine *e, int beats_per_bar, int beat_unit) {
    if (beats_per_bar < 1 || beats_per_bar > 64 || (beat_unit != 1 && beat_unit != 2 &&
        beat_unit != 4 && beat_unit != 8 && beat_unit != 16 && beat_unit != 32))
        return 0;
    return simple(e, C_SIGNATURE, 0.0, beats_per_bar, beat_unit, BK_NOW);
}

static int seqs(bk_engine *e, int type, const int *players, bk_sequence *const *s, int n, double when) {
    if (!e || !players || !s || n < 1 || n > BK_ENGINE_GROUP) return 0;
    cmd_t c;
    memset(&c, 0, sizeof(c));
    c.type = type;
    c.when = when;
    c.n = n;
    for (int i = 0; i < n; i++) {
        if (players[i] < 0 || players[i] >= e->nplayers || !s[i]) return 0;
        c.players[i] = players[i];
        c.seqs[i] = s[i];
    }
    return send(e, &c);
}

int bk_engine_queue(bk_engine *e, int player, bk_sequence *s, double when) {
    return seqs(e, C_QUEUE, &player, &s, 1, when);
}

int bk_engine_queue_group(bk_engine *e, const int *players, bk_sequence *const *s, int n,
                          double when) {
    return seqs(e, C_QUEUE, players, s, n, when);
}

int bk_engine_play_once(bk_engine *e, int player, bk_sequence *s, double when) {
    return seqs(e, C_ONCE, &player, &s, 1, when == BK_AT_LOOP ? BK_NOW : when);
}

int bk_engine_macro(bk_engine *e, int macro, float value, double seconds, double when) {
    if (!e || macro < 0 || macro >= e->nmacros || !(value == value) || !(seconds >= 0.0) || !isfinite(seconds))
        return 0;
    cmd_t c;
    memset(&c, 0, sizeof(c));
    c.type = C_MACRO;
    c.when = when;
    c.a = macro;
    c.value = value < 0.0f ? 0.0 : value > 1.0f ? 1.0 : (double)value;
    c.seconds = seconds;
    return send(e, &c);
}

int bk_engine_harmony_player(bk_engine *e, int player) {
    return e && player >= -1 && player < BK_ENGINE_MAX_PLAYERS ? simple(e, C_HARMONY_PLAYER, 0.0, player, 0, BK_NOW) : 0;
}

int bk_engine_harmony(bk_engine *e, const bk_harmony *h) {
    cmd_t c;
    memset(&c, 0, sizeof(c));
    c.type = C_HARMONY;
    c.a = h != NULL;
    if (h) {
        c.harmony = *h;
        if (c.harmony.chord_size < 0) c.harmony.chord_size = 0;
        if (c.harmony.chord_size > BK_HARMONY_MAX_CHORD) c.harmony.chord_size = BK_HARMONY_MAX_CHORD;
        c.harmony.key = ((c.harmony.key % 12) + 12) % 12;
    }
    return send(e, &c);
}

int bk_engine_player_loop(bk_engine *e, int player, int loop) {
    return e && player >= 0 && player < e->nplayers ? simple(e, C_LOOP, 0.0, player, loop != 0, BK_NOW) : 0;
}

int bk_engine_player_origin(bk_engine *e, int player, double beat) {
    return e && player >= 0 && player < e->nplayers && isfinite(beat)
        ? simple(e, C_ORIGIN, beat, player, 0, BK_NOW) : 0;
}

/* ── Collecting ───────────────────────────────────────────────────── */

void bk_engine_collect(bk_engine *e) {
    if (!e) return;
    int tail = e->trash_tail;
    while (tail != BK_LOAD_INT(&e->trash_head)) {
        bk_sequence_free(e->trash[tail % TRASH]);
        tail++;
        BK_STORE_INT(&e->trash_tail, tail);
    }
    for (int i = 0; i < e->nplayers; i++) {
        bk_sequence *s;
        while ((s = bk_sequence_player_retired(e->players[i]))) bk_sequence_free(s);
    }
}

static int trash_space(const bk_engine *e) {
    return TRASH - (e->trash_head - BK_LOAD_INT((int *)&e->trash_tail));
}

static void discard(bk_engine *e, bk_sequence *s) {
    if (!s) return;
    e->trash[e->trash_head % TRASH] = s;   /* space checked before taking the command */
    BK_STORE_INT(&e->trash_head, e->trash_head + 1);
}

/* ── Applying commands (audio thread) ─────────────────────────────── */

static double bar_beats(const bk_transport *t) {
    int bpb = t->beats_per_bar > 0 ? t->beats_per_bar : 4, unit = t->beat_unit > 0 ? t->beat_unit : 4;
    return (double)bpb * 4.0 / (double)unit;
}

/* The beat `when` lands on, from the current position. */
static double landing(const bk_engine *e, double when) {
    double g = when == BK_NEXT_BAR ? bar_beats(&e->tp) : when;
    if (!(g > 0.0)) return e->tp.beat;
    return ceil(e->tp.beat / g - 1e-9) * g;
}

static int lands_now(const bk_engine *e, double when) {
    return !e->tp.playing || when == BK_NOW || (when < 0.0 && when != BK_NEXT_BAR && when != BK_AT_LOOP);
}

static void immediate(bk_engine *e, const bk_event *ev) {
    if (e->nev >= MAX_EVENTS / 2) { BK_ADD_INT(&e->dropped, 1); return; }
    e->ev[e->nev] = *ev;
    e->ev[e->nev].frame = 0;
    e->nev++;
}

static sched_t *schedule(bk_engine *e, double beat, int kind, double value, const bk_event *ev) {
    if (e->nsched >= BK_ENGINE_SCHEDULED) { BK_ADD_INT(&e->dropped, 1); return NULL; }
    sched_t *s = &e->sched[e->nsched++];
    s->beat = beat;
    s->tempo = kind;
    s->value = value;
    s->seconds = 0.0;
    s->macro = 0;
    if (ev) s->ev = *ev;
    return s;
}

/* Macro i heads for `value` over `seconds`, starting `delay` frames into
 * the next block. */
static void start_macro(bk_engine *e, int i, double value, double seconds, int delay) {
    macro_t *m = &e->macros[i];
    double frames = seconds * (double)e->sample_rate;
    m->target = value;
    m->rate = frames >= 1.0 ? fabs(value - m->value) / frames : HUGE_VAL;
    m->delay = delay;
}

static double macro_at(const macro_t *m, int f) {
    if (f < m->delay || m->value == m->target) return m->value;
    if (m->rate == HUGE_VAL) return m->target;
    double step = (double)(f - m->delay) * m->rate;
    if (step >= fabs(m->target - m->value)) return m->target;
    return m->value + (m->target > m->value ? step : -step);
}

/* Everything waiting lands now (the transport stopped or jumped). */
static void flush_scheduled(bk_engine *e) {
    for (int i = 0; i < e->nsched; i++) {
        const sched_t *s = &e->sched[i];
        if (s->tempo == S_TEMPO) e->tp.tempo = s->value;
        else if (s->tempo == S_MACRO) start_macro(e, s->macro, s->value, s->seconds, 0);
        else immediate(e, &s->ev);
    }
    e->nsched = 0;
}

/* Applies the next command; 0 if it has to wait (no room to discard). */
static int apply(bk_engine *e, const cmd_t *c) {
    switch (c->type) {
    case C_EVENT:
        if (lands_now(e, c->when) || landing(e, c->when) <= e->tp.beat) immediate(e, &c->ev);
        else schedule(e, landing(e, c->when), 0, 0.0, &c->ev);
        break;
    case C_TEMPO:
        if (lands_now(e, c->when) || landing(e, c->when) <= e->tp.beat) e->tp.tempo = c->value;
        else schedule(e, landing(e, c->when), 1, c->value, NULL);
        break;
    case C_PLAY:
        if (!c->a && e->tp.playing) flush_scheduled(e);
        e->tp.playing = c->a;
        break;
    case C_SEEK:
        flush_scheduled(e);
        e->tp.beat = c->value;
        break;
    case C_SIGNATURE:
        e->tp.beats_per_bar = c->a;
        e->tp.beat_unit = c->b;
        break;
    case C_LOOP:
        bk_sequence_player_set_loop(e->players[c->a], c->b);
        break;
    case C_ORIGIN:
        bk_sequence_player_set_origin(e->players[c->a], c->value);
        break;
    case C_HARMONY_PLAYER:
        e->harmony_player = c->a;
        break;
    case C_MACRO:
        if (lands_now(e, c->when) || landing(e, c->when) <= e->tp.beat) {
            start_macro(e, c->a, c->value, c->seconds, 0);
        } else {
            sched_t *s = schedule(e, landing(e, c->when), S_MACRO, c->value, NULL);
            if (s) { s->seconds = c->seconds; s->macro = c->a; }
        }
        break;
    case C_HARMONY:
        e->has_manual = c->a;
        if (c->a) e->manual = c->harmony;
        break;
    case C_QUEUE:
    case C_ONCE: {
        if (trash_space(e) < c->n) return 0;
        int now = lands_now(e, c->when) && c->when != BK_AT_LOOP;
        double at = now || c->when == BK_AT_LOOP ? e->tp.beat : landing(e, c->when);
        for (int i = 0; i < c->n; i++) {
            bk_sequence_player *p = e->players[c->players[i]];
            bk_sequence *old;
            if (c->type == C_ONCE) old = bk_sequence_player_play_once_at(p, c->seqs[i], at);
            else if (c->when == BK_AT_LOOP) old = bk_sequence_player_queue(p, c->seqs[i], BK_SEQ_SWITCH_AT_LOOP);
            else if (now) old = bk_sequence_player_queue(p, c->seqs[i], BK_SEQ_SWITCH_NOW);
            else old = bk_sequence_player_queue_at(p, c->seqs[i], at);
            discard(e, old);
        }
        break;
    }
    default:
        break;
    }
    return 1;
}

/* At most a queue's worth per block: producers that keep sending can't
 * hold the audio thread here. */
static void drain(bk_engine *e) {
    cmd_t *c;
    for (int k = 0; k < BK_ENGINE_QUEUE && (c = peek(e)) && apply(e, c); k++) pop(e);
}

/* ── Processing ───────────────────────────────────────────────────── */

static int prio(int type) {
    return type == BK_EVENT_NOTE_OFF ? 0 : type == BK_EVENT_NOTE_ON ? 2 : 1;
}

static void publish(bk_engine *e) {
    const bk_transport *t = &e->tp;
    bk_music_time m;
    m.frames = e->frames;
    m.sequence = e->blocks;
    m.beat = t->beat;
    m.tempo = t->tempo;
    m.playing = t->playing;
    m.beats_per_bar = t->beats_per_bar > 0 ? t->beats_per_bar : 4;
    m.beat_unit = t->beat_unit > 0 ? t->beat_unit : 4;
    double bar = bar_beats(t), b = floor(t->beat / bar);
    m.bar = (int)b;
    m.beat_in_bar = (t->beat - b * bar) * (double)m.beat_unit / 4.0;
    m.num_macros = e->nmacros;
    for (int i = 0; i < BK_ENGINE_MAX_MACROS; i++) m.macro[i] = i < e->nmacros ? (float)e->macros[i].value : 0.0f;
    m.num_players = e->nplayers;
    for (int i = 0; i < BK_ENGINE_MAX_PLAYERS; i++)
        m.switches[i] = i < e->nplayers ? bk_sequence_player_switches(e->players[i]) : 0;
    m.has_harmony = e->has_harmony;
    if (e->has_harmony) m.harmony = e->harmony;
    else memset(&m.harmony, 0, sizeof(m.harmony));
    BK_STORE_INT(&e->tseq, e->tseq + 1);   /* odd: writing */
    BK_FENCE();
    e->snap = m;
    BK_FENCE();
    BK_STORE_INT(&e->tseq, e->tseq + 1);
}

void bk_engine_time(const bk_engine *e, bk_music_time *out) {
    if (!e || !out) return;
    for (int tries = 0; tries < 1000; tries++) {
        int s0 = BK_LOAD_INT((int *)&e->tseq);
        if (s0 & 1) continue;
        BK_FENCE();
        bk_music_time m = e->snap;
        BK_FENCE();
        if (BK_LOAD_INT((int *)&e->tseq) == s0) { *out = m; return; }
    }
    *out = e->snap;   /* the writer is stuck mid-update: take it as it is */
}

int bk_engine_dropped(const bk_engine *e) { return e ? BK_LOAD_INT((int *)&e->dropped) : 0; }

/* The macros over the next n frames: param events every MACRO_STEP
 * frames where a mapped value changed, densities for the block; then
 * the macros move on. Returns the new event count. */
static int run_macros(bk_engine *e, int n, int nev) {
    for (int k = 0; k < e->nmaps; k++) {
        map_t *mp = &e->maps[k];
        const macro_t *m = &e->macros[mp->macro];
        if (mp->sent && m->value == m->target) continue;   /* still */
        for (int f = 0, nf; f < n; f = nf) {
            nf = f + MACRO_STEP;   /* and the frame a change starts on, exactly */
            if (m->delay > f && m->delay < nf) nf = m->delay;
            float v = bk_macro_map_value(&mp->m, (float)macro_at(m, f));
            if (mp->sent && v == mp->last) continue;
            mp->sent = 1;
            mp->last = v;
            if (mp->m.kind == BK_MACRO_DENSITY) {
                bk_sequence_player_set_density(e->players[mp->m.target], mp->m.param, v);
                break;   /* once a block */
            }
            if (nev >= MAX_EVENTS) { BK_ADD_INT(&e->dropped, 1); break; }
            e->ev[nev++] = (bk_event){ f, BK_EVENT_PARAM, (int16_t)mp->m.target, mp->m.param, v, 0.0f, 0.0f, 0.0f };
        }
    }
    for (int i = 0; i < e->nmacros; i++) {
        macro_t *m = &e->macros[i];
        m->value = macro_at(m, n);
        m->delay = m->delay > n ? m->delay - n : 0;
    }
    return nev;
}

/* One block of at most BLOCK frames; returns the frames run (shorter
 * when a tempo change is due inside it). */
static int run_block(bk_engine *e, const float *const *in, float *const *out, int frames) {
    bk_transport *t = &e->tp;
    double bpf = t->tempo / 60.0 / (double)e->sample_rate;
    int n = frames;
    if (t->playing) {
        /* tempo changes due now apply; one due later ends the block there */
        for (int i = 0; i < e->nsched; ) {
            sched_t *s = &e->sched[i];
            if (s->tempo != S_TEMPO) { i++; continue; }
            double f = (s->beat - t->beat) / bpf;
            if (f < 0.5) {
                t->tempo = s->value;
                e->sched[i] = e->sched[--e->nsched];
                bpf = t->tempo / 60.0 / (double)e->sample_rate;
                i = 0;
                continue;
            }
            int fi = (int)ceil(f - TOL);
            if (fi < n) n = fi;
            i++;
        }
    }
    int nev = e->nev;
    e->nev = 0;
    if (t->playing) {
        double b1 = t->beat + (double)n * bpf;
        for (int i = 0; i < e->nsched; ) {
            sched_t *s = &e->sched[i];
            if (s->tempo == S_TEMPO || s->beat >= b1 - TOL * bpf) { i++; continue; }
            double f = floor((s->beat - t->beat) / bpf + TOL);
            int fr = f < 0.0 ? 0 : f > (double)(n - 1) ? n - 1 : (int)f;
            if (s->tempo == S_MACRO) {
                start_macro(e, s->macro, s->value, s->seconds, fr);
            } else {
                s->ev.frame = fr;
                if (nev < MAX_EVENTS) e->ev[nev++] = s->ev; else BK_ADD_INT(&e->dropped, 1);
            }
            e->sched[i] = e->sched[--e->nsched];
        }
    }
    nev = run_macros(e, n, nev);
    for (int i = 0; i < e->nplayers; i++)
        nev += bk_sequence_player_render(e->players[i], t, n, e->ev + nev, MAX_EVENTS - nev);
    /* merge: stable by frame, offs then params then ons */
    bk_event *ev = e->ev;
    for (int i = 1; i < nev; i++) {
        bk_event x = ev[i];
        int j = i - 1;
        while (j >= 0 && (ev[j].frame > x.frame || (ev[j].frame == x.frame && prio(ev[j].type) > prio(x.type)))) {
            ev[j + 1] = ev[j];
            j--;
        }
        ev[j + 1] = x;
    }
    /* the harmony now: the harmony player's markers, else the manual one */
    const bk_harmony *h = e->harmony_player >= 0 && e->harmony_player < e->nplayers
        ? bk_sequence_player_harmony(e->players[e->harmony_player]) : NULL;
    if (!h && e->has_manual) h = &e->manual;
    e->has_harmony = h != NULL;
    if (h) e->harmony = *h;
    t->harmony = e->has_harmony ? &e->harmony : NULL;
    bk_unit_process_events(e->root, e->unit, in, out, n, ev, nev, t);
    t->harmony = NULL;
    bk_transport_advance(t, n, e->sample_rate);
    e->frames += n;
    e->blocks++;
    publish(e);
    return n;
}

void bk_engine_process(bk_engine *e, const float *const *in, float *const *out, int frames) {
    if (!e || !out || frames <= 0) return;
    const int ni = e->root->num_inputs, no = e->root->num_outputs;
    if (ni > BK_MAX_SPLIT_PORTS || no > BK_MAX_SPLIT_PORTS) return;
    const float *ip[BK_MAX_SPLIT_PORTS];
    float *op[BK_MAX_SPLIT_PORTS];
    static const float zeros[BLOCK];
    for (int pos = 0; pos < frames; ) {
        drain(e);
        int n = frames - pos < BLOCK ? frames - pos : BLOCK;
        for (int c = 0; c < ni; c++) ip[c] = in && in[c] ? in[c] + pos : zeros;
        for (int c = 0; c < no; c++) op[c] = out[c] + pos;
        pos += run_block(e, ip, op, n);
    }
}
