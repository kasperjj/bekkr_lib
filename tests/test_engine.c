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

static void test_macro_maps(void) {
    bk_macro_map lin = { BK_MACRO_PARAM, 0, 0, 0.25f, 0.75f, 10.0f, 20.0f, BK_MACRO_LINEAR };
    CHECK(bk_macro_map_value(&lin, 0.0f) == 10.0f && bk_macro_map_value(&lin, 1.0f) == 20.0f &&
          fabsf(bk_macro_map_value(&lin, 0.5f) - 15.0f) < 1e-5f, "linear over its window");
    bk_macro_map ex = { BK_MACRO_PARAM, 0, 0, 0.0f, 1.0f, 200.0f, 3200.0f, BK_MACRO_EXP };
    CHECK(fabsf(bk_macro_map_value(&ex, 0.5f) - 800.0f) < 0.1f, "exponential: the midpoint is the geometric mean");
    bk_macro_map in = { BK_MACRO_PARAM, 0, 0, 0.2f, 0.6f, -80.0f, 0.0f, BK_MACRO_FADE };
    bk_macro_map out = { BK_MACRO_PARAM, 0, 0, 0.2f, 0.6f, 0.0f, -80.0f, BK_MACRO_FADE };
    int ok = 1;
    for (float v = 0.0f; v <= 1.0f; v += 0.05f) {
        float a = powf(10.0f, bk_macro_map_value(&in, v) / 20.0f), b = powf(10.0f, bk_macro_map_value(&out, v) / 20.0f);
        if (bk_macro_map_value(&in, v) <= -80.0f) a = 0.0f;
        if (bk_macro_map_value(&out, v) <= -80.0f) b = 0.0f;
        ok &= fabsf(a * a + b * b - 1.0f) < 1e-4f;
    }
    CHECK(ok && fabsf(bk_macro_map_value(&in, 0.4f) + 3.0103f) < 0.01f, "mirrored fades crossfade at equal power");
    CHECK(bk_macro_map_value(&in, 0.0f) == -80.0f && bk_macro_map_value(&in, 0.9f) == 0.0f, "held outside the window");
}

static void test_macros(void) {
    bk_engine *e = bk_engine_new(&k_logger, SR);
    int m = bk_engine_add_macro(e, 0.0f);
    bk_macro_map map = { BK_MACRO_PARAM, 3, 7, 0.0f, 1.0f, 0.0f, 10.0f, BK_MACRO_LINEAR };
    CHECK(m == 0 && bk_engine_macro_map(e, m, &map) == BK_OK, "macro set up");
    bk_macro_map bad = map;
    bad.from = 0.8f; bad.to = 0.2f;
    CHECK(bk_engine_macro_map(e, m, &bad) == BK_ERR_ARGUMENT && bk_engine_macro_map(e, 5, &map) == BK_ERR_ARGUMENT,
          "bad mappings refused");
    run(e, 512, 512);
    logger *l = log_of(e);
    CHECK(l->n == 1 && l->log[0].frame == 0 && l->log[0].target == 3 && l->log[0].param == 7 && l->log[0].value == 0.0f,
          "the starting value is sent once");
    run(e, 4096, 256);
    CHECK(l->n == 1, "nothing while still");
    /* a glide over 0.25 s */
    l->n = 0;
    long t0 = l->pos;
    bk_engine_macro(e, m, 1.0f, 0.25, BK_NOW);
    run(e, 24000, 100);
    int mono = 1, steps_ok = 1;
    for (int i = 1; i < l->n; i++) {
        mono &= l->log[i].value > l->log[i - 1].value;
        steps_ok &= l->log[i].frame - l->log[i - 1].frame <= 64;
    }
    long end = l->n ? l->log[l->n - 1].frame - t0 : -1;
    CHECK(l->n > 150 && mono && steps_ok && l->log[l->n - 1].value == 10.0f && labs(end - 12000) <= 64,
          "glides up every 64 frames, arriving after 0.25 s (%d events, at %ld)", l->n, end);
    bk_music_time t;
    bk_engine_time(e, &t);
    CHECK(t.num_macros == 1 && t.macro[0] == 1.0f, "readout");
    /* quantized: jumps on the next beat exactly */
    bk_engine_tempo(e, 120.0, BK_NOW);
    bk_engine_seek(e, 0.0);
    bk_engine_play(e, 1);
    run(e, 1000, 1000);
    l->n = 0;
    long base = l->pos - 1000;
    bk_engine_macro(e, m, 0.5f, 0.0, BK_NEXT_BEAT);
    run(e, 30000, 300);
    CHECK(l->n == 1 && l->log[0].frame - base == BEAT && l->log[0].value == 5.0f,
          "a jump lands on the beat: frame %ld", l->n ? l->log[0].frame - base : -1L);
    bk_engine_free(e);
}

/* note-ons per bar of a 16-step sequence at each density */
static int count_at_off(float density, double off);
static int count_at(float density) { return count_at_off(density, 0.0); }
static int count_at_off(float density, double off) {
    bk_engine *e = bk_engine_new(&k_logger, SR);
    int pl = bk_engine_add_player(e);
    int m = bk_engine_add_macro(e, density);
    bk_macro_map dm = { BK_MACRO_DENSITY, pl, 1, 0.0f, 1.0f, 0.0f, 1.0f, BK_MACRO_LINEAR };
    bk_engine_macro_map(e, m, &dm);
    bk_sequence *s = bk_sequence_new(4.0);
    for (int i = 0; i < 16; i++)
        bk_sequence_add_note(s, 0.25 * i + (i % 2 ? off : -off) + off, 0.1, 60.0f + (float)i, 0.8f, 1);
    bk_sequence_add_note(s, 0.5, 0.1, 40.0f, 0.8f, 2);   /* another target: never thinned */
    bk_engine_queue(e, pl, s, BK_NOW);
    bk_engine_play(e, 1);
    run(e, 4 * BEAT, 256);
    logger *l = log_of(e);
    int n = 0, other = 0;
    for (int i = 0; i < l->n; i++)
        if (l->log[i].type == BK_EVENT_NOTE_ON) { if (l->log[i].target == 1) n++; else other++; }
    bk_engine_free(e);
    return other == 1 ? n : -1;
}

static void test_density(void) {
    CHECK(count_at(1.0f) == 16 && count_at(0.75f) == 8 && count_at(0.5f) == 4 && count_at(0.25f) == 1 &&
          count_at(0.0f) == 0, "density keeps eighths, then beats, then the downbeat: %d %d %d %d %d",
          count_at(1.0f), count_at(0.75f), count_at(0.5f), count_at(0.25f), count_at(0.0f));
    CHECK(count_at_off(0.5f, 0.012) == 4, "humanized timing keeps the beat notes: %d", count_at_off(0.5f, 0.012));
    /* nested: the notes at a lower density are among those at a higher one */
    bk_sequence_player *p = bk_sequence_player_new(SR);
    bk_sequence *s = bk_sequence_new(4.0);
    for (int i = 0; i < 16; i++) bk_sequence_add_note(s, 0.25 * i, 0.1, 60.0f + (float)i, 0.8f, 0);
    bk_sequence_player_queue(p, s, BK_SEQ_SWITCH_NOW);
    int prev[16] = { 0 }, nested = 1, total_prev = 0;
    for (int k = 0; k <= 10; k++) {
        bk_sequence_player_reset(p);
        bk_sequence_player_set_density(p, -1, 0.1f * (float)k);
        bk_transport t = { 120.0, 0.0, 1, 4, 4, NULL };
        bk_event ev[64];
        int on[16] = { 0 }, total = 0;
        int n = bk_sequence_player_render(p, &t, 4 * BEAT - 10, ev, 64);
        for (int i = 0; i < n; i++)
            if (ev[i].type == BK_EVENT_NOTE_ON) {
                int key = (int)lrintf(12.0f * log2f(ev[i].value / 440.0f) + 69.0f) - 60;
                if (key >= 0 && key < 16) { on[key] = 1; total++; }
            }
        for (int i = 0; i < 16; i++) nested &= !prev[i] || on[i];
        nested &= total >= total_prev;
        memcpy(prev, on, sizeof(on));
        total_prev = total;
    }
    CHECK(nested && total_prev == 16, "rising density only adds notes");
    CHECK(bk_sequence_player_density(p, 3) == 1.0f, "default density follows target -1");
    bk_sequence_player_free(p);
}

void test_engine(void) {
    test_macro_maps();
    test_macros();
    test_density();
    test_commands();
    test_time();
    test_players();
    test_queue_limits();
}
