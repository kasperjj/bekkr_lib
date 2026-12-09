/*
 * Engine tests: commands, quantization, players, readout.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include "test.h"

#define SR 48000.0f
#define BEAT 24000L   /* frames per beat at 120 BPM */

/* A root that logs every event with the absolute frame it arrived at. */
typedef struct { long frame; int type, target, param; float value; } logged;
typedef struct {
    long pos;
    logged log[512];
    int n;
    double tempo;
} logger;

static bk_status lg_init(const bk_unit_class *c, void *u, float sr, void *m, size_t s) {
    (void)c; (void)sr; (void)m; (void)s; memset(u, 0, sizeof(logger)); return BK_OK;
}
static void lg_reset(void *u) { memset(u, 0, sizeof(logger)); }
static void lg_set(void *u, int i, float v) { (void)u; (void)i; (void)v; }
static float lg_get(const void *u, int i) { (void)u; (void)i; return 0.0f; }
static void lg_process(void *u, const float *const *in, float *const *out, int n) {
    (void)in;
    for (int i = 0; i < n; i++) out[0][i] = 0.0f;
    ((logger *)u)->pos += n;
}
static void lg_event(void *u, const bk_event *e) {
    logger *l = (logger *)u;
    if (l->n < 512) l->log[l->n++] = (logged){ l->pos, e->type, e->target, e->param, e->value };
}
static void lg_transport(void *u, const bk_transport *t) { ((logger *)u)->tempo = t->tempo; }
static const bk_param_info k_lg_params[1] = {
    { "x", "X", "", "Unused.", BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
};
static const bk_unit_class k_logger = {
    .id = "logger", .name = "Logger", .category = "utility", .description = "Test root.",
    .num_inputs = 0, .num_outputs = 1, .num_params = 1, .params = k_lg_params,
    .state_size = sizeof(logger), .init = lg_init, .reset = lg_reset, .set_param = lg_set,
    .get_param = lg_get, .process = lg_process, .event = lg_event, .transport = lg_transport,
};

static void run(bk_engine *e, long frames, int block) {
    static float buf[4096];
    float *out[1] = { buf };
    for (long pos = 0; pos < frames; pos += block) {
        int n = (int)(frames - pos < block ? frames - pos : block);
        bk_engine_process(e, NULL, out, n);
    }
}

static logger *log_of(bk_engine *e) { return (logger *)bk_engine_unit(e); }

/* The frame of the first logged event matching type and value. */
static long when(bk_engine *e, int type, float value) {
    logger *l = log_of(e);
    for (int i = 0; i < l->n; i++)
        if (l->log[i].type == type && fabsf(l->log[i].value - value) < 1e-3f) return l->log[i].frame;
    return -1;
}

static void test_commands(void) {
    for (int pass = 0; pass < 2; pass++) {
        const int block = pass ? 37 : 512;
        bk_engine *e = bk_engine_new(&k_logger, SR);
        CHECK(e != NULL, "engine");
        bk_engine_param(e, 2, 0, 5.0f, BK_NEXT_BAR);   /* stopped: lands now */
        run(e, 100, block);
        CHECK(when(e, BK_EVENT_PARAM, 5.0f) == 0, "stopped: quantized lands now");
        bk_engine_play(e, 1);
        bk_engine_seek(e, 0.0);
        run(e, (long)(0.3 * BEAT), block);
        long base = log_of(e)->pos - (long)(0.3 * BEAT);   /* frame of beat 0 */
        bk_engine_note_on(e, 1, 60.0f, 1.0f, BK_NEXT_BEAT);
        bk_engine_param(e, 0, 3, 7.0f, BK_NEXT_BAR);
        bk_engine_param(e, 0, 3, 8.0f, BK_NEXT_SIXTEENTH);
        bk_engine_param(e, 0, 3, 9.0f, BK_NOW);
        run(e, 5 * BEAT, block);
        CHECK(when(e, BK_EVENT_PARAM, 9.0f) - base == (long)(0.3 * BEAT), "now: the next block (%ld)",
              when(e, BK_EVENT_PARAM, 9.0f) - base);
        CHECK(when(e, BK_EVENT_PARAM, 8.0f) - base == BEAT / 2, "next sixteenth: beat 0.5 (%ld)",
              when(e, BK_EVENT_PARAM, 8.0f) - base);
        CHECK(when(e, BK_EVENT_NOTE_ON, bk_note_to_hz(60.0f)) - base == BEAT, "next beat (%ld) [block %d]",
              when(e, BK_EVENT_NOTE_ON, bk_note_to_hz(60.0f)) - base, block);
        CHECK(when(e, BK_EVENT_PARAM, 7.0f) - base == 4 * BEAT, "next bar (%ld)", when(e, BK_EVENT_PARAM, 7.0f) - base);
        bk_engine_free(e);
    }
}

static void test_time(void) {
    bk_engine *e = bk_engine_new(&k_logger, SR);
    bk_engine_time_signature(e, 3, 4);
    bk_engine_play(e, 1);
    run(e, BEAT / 2, 256);
    bk_engine_param(e, 0, 0, 1.0f, BK_NEXT_BAR);    /* 3/4: beat 3 */
    bk_engine_tempo(e, 60.0, BK_NEXT_BAR);
    bk_engine_param(e, 0, 0, 2.0f, BK_NEXT_BAR);
    run(e, BEAT * 3, 256);                          /* to beat 3.5 at 120 ... */
    bk_engine_param(e, 0, 0, 3.0f, BK_NEXT_BEAT);   /* beat 4: half a second at 60 later */
    run(e, BEAT * 4, 256);
    long b3 = when(e, BK_EVENT_PARAM, 1.0f);
    CHECK(b3 == 3 * BEAT, "3/4 bar: beat 3 (%ld)", b3);
    CHECK(when(e, BK_EVENT_PARAM, 2.0f) == b3, "same bar, same frame");
    CHECK(when(e, BK_EVENT_PARAM, 3.0f) == b3 + 2 * BEAT, "after the tempo change, a beat is 48000 frames (%ld)",
          when(e, BK_EVENT_PARAM, 3.0f) - b3);
    CHECK(log_of(e)->tempo == 60.0, "the root follows the tempo");
    bk_music_time m;
    bk_engine_time(e, &m);
    /* 3.5 * BEAT + 4 * BEAT frames: beat 3 at frame 72000, then 108000 frames at 60 = 2.25 beats */
    CHECK(m.playing && m.tempo == 60.0 && fabs(m.beat - 5.25) < 1e-6, "readout: beat %g", m.beat);
    CHECK(m.bar == 1 && fabs(m.beat_in_bar - 2.25) < 1e-6 && m.beats_per_bar == 3, "bar %d, beat in bar %g",
          m.bar, m.beat_in_bar);
    CHECK(m.frames == (int64_t)(BEAT / 2 + 7 * BEAT), "frames counted");
    bk_engine_play(e, 0);
    run(e, 256, 256);
    bk_engine_time(e, &m);
    CHECK(!m.playing && fabs(m.beat - 5.25) < 1e-6, "stopped: position kept");
    bk_engine_free(e);
}

static bk_sequence *one_note(double len, float key) {
    bk_sequence *s = bk_sequence_new(len);
    bk_sequence_add_note(s, 0.0, 0.5, key, 1.0f, 0);
    return s;
}

static void test_players(void) {
    bk_engine *e = bk_engine_new(&k_logger, SR);
    int a = bk_engine_add_player(e), b = bk_engine_add_player(e), st = bk_engine_add_player(e);
    CHECK(a == 0 && b == 1 && st == 2, "players");
    bk_engine_queue(e, a, one_note(2.0, 60.0f), BK_NOW);
    bk_engine_queue(e, b, one_note(2.0, 48.0f), BK_NOW);
    bk_engine_play(e, 1);
    run(e, BEAT + BEAT / 3, 512);
    int players[2] = { a, b };
    bk_sequence *group[2] = { one_note(2.0, 62.0f), one_note(2.0, 50.0f) };
    CHECK(bk_engine_queue_group(e, players, group, 2, BK_NEXT_BAR), "group queued");
    bk_engine_play_once(e, st, one_note(8.0, 84.0f), BK_NEXT_BEAT);
    run(e, 10 * BEAT, 512);
    long base = 0;
    CHECK(when(e, BK_EVENT_NOTE_ON, bk_note_to_hz(60.0f)) == base, "a from the start");
    long a2 = when(e, BK_EVENT_NOTE_ON, bk_note_to_hz(62.0f)), b2 = when(e, BK_EVENT_NOTE_ON, bk_note_to_hz(50.0f));
    CHECK(a2 == 4 * BEAT && b2 == 4 * BEAT, "the group switches together on the bar (%ld %ld)", a2, b2);
    CHECK(when(e, BK_EVENT_NOTE_ON, bk_note_to_hz(84.0f)) == 2 * BEAT, "stinger on the next beat (%ld)",
          when(e, BK_EVENT_NOTE_ON, bk_note_to_hz(84.0f)));
    int stings = 0;
    logger *l = log_of(e);
    for (int i = 0; i < l->n; i++) stings += l->log[i].type == BK_EVENT_NOTE_ON && fabsf(l->log[i].value - bk_note_to_hz(84.0f)) < 1e-3f;
    CHECK(stings == 1, "the stinger plays once: %d", stings);
    bk_engine_collect(e);
    bk_engine_free(e);
}

static void test_queue_limits(void) {
    bk_engine *e = bk_engine_new(&k_logger, SR);
    int sent = 0;
    for (int i = 0; i < BK_ENGINE_QUEUE + 10; i++) sent += bk_engine_param(e, 0, 0, (float)i, BK_NOW);
    CHECK(sent == BK_ENGINE_QUEUE && bk_engine_dropped(e) == 10, "full queue refuses: %d sent", sent);
    run(e, 256, 256);
    CHECK(bk_engine_param(e, 0, 0, 1.0f, BK_NOW) == 1, "room again after a block");
    /* a sequence in an unread command is freed with the engine */
    int p = bk_engine_add_player(e);
    bk_engine_queue(e, p, one_note(1.0, 60.0f), BK_NOW);
    bk_engine_free(e);
}

void test_engine(void) {
    test_commands();
    test_time();
    test_players();
    test_queue_limits();
}
