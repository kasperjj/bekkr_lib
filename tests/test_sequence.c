/*
 * Sequence, player and composition tool tests.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include "test.h"

#define SR 48000.0f
#define BEAT 24000   /* frames per beat at 120 BPM */

typedef struct { long frame; bk_event e; } abs_ev;

/* Plays `frames` frames in blocks of `block`, collecting events with
 * absolute frames. A stop or jump can be injected at `at` (frame). */
static int run(bk_sequence_player *p, bk_transport *t, long frames, int block,
               abs_ev *out, int max) {
    bk_event ev[512];
    int n = 0;
    for (long pos = 0; pos < frames; pos += block) {
        int len = (int)(frames - pos < block ? frames - pos : block);
        int k = bk_sequence_player_render(p, t, len, ev, 512);
        for (int i = 0; i < k && n < max; i++) out[n++] = (abs_ev){ pos + ev[i].frame, ev[i] };
        bk_transport_advance(t, len, SR);
    }
    return n;
}

static void test_data(void) {
    bk_sequence *s = bk_sequence_new(4.0);
    CHECK(s && bk_sequence_new(0.0) == NULL, "new");
    bk_sequence_add_note(s, 2.0, 0.5f, 64.0f, 1.0f, 0);
    bk_sequence_add_note(s, 0.0, 0.5f, 60.0f, 1.0f, 0);
    bk_sequence_add_note(s, 2.0, 0.5f, 67.0f, 1.0f, 0);
    CHECK(bk_sequence_add_note(s, -1.0, 1.0, 60.0f, 1.0f, 0) != BK_OK &&
          bk_sequence_add_note(s, 1.0, 0.0, 60.0f, 1.0f, 0) != BK_OK, "bad notes refused");
    const bk_seq_note *n = bk_sequence_notes_const(s);
    CHECK(bk_sequence_num_notes(s) == 3 && n[0].key == 60.0f && n[1].key == 64.0f && n[2].key == 67.0f,
          "start order, stable");
    int l = bk_sequence_lane(s, 2, 5);
    CHECK(l == 0 && bk_sequence_lane(s, 2, 5) == 0 && bk_sequence_lane(s, 0, 5) == 1, "lanes found or made");
    bk_sequence_add_point(s, l, 1.0, 10.0f, BK_SEQ_LINEAR);
    bk_sequence_add_point(s, l, 3.0, 20.0f, BK_SEQ_STEP);
    bk_sequence_add_point(s, l, 2.0, 0.0f, BK_SEQ_SMOOTH);
    bk_sequence_add_point(s, l, 2.0, 30.0f, BK_SEQ_SMOOTH);   /* replaces */
    CHECK(bk_sequence_num_points(s, l) == 3, "point at the same beat replaced");
    CHECK(bk_sequence_lane_value(s, l, 0.0) == 10.0f && bk_sequence_lane_value(s, l, 1.5) == 20.0f &&
          bk_sequence_lane_value(s, l, 2.5) == 25.0f && bk_sequence_lane_value(s, l, 3.5) == 20.0f,
          "lane values: hold, linear, smooth midpoint, hold");
    CHECK(fabsf(bk_sequence_lane_value(s, l, 2.25) - (30.0f - 10.0f * (0.5f - 0.5f * cosf(0.785398f)))) < 1e-4f,
          "smooth curve is a cosine ease");

    bk_sequence *c = bk_sequence_clone(s);
    bk_sequence_notes(c)[0].key = 50.0f;
    CHECK(n[0].key == 60.0f && bk_sequence_num_points(c, 0) == 3, "clone is deep");
    bk_sequence_merge(c, s, 1.0);
    CHECK(bk_sequence_num_notes(c) == 6 && bk_sequence_num_lanes(c) == 2 && bk_sequence_num_points(c, 0) == 4,
          "merge with offset: %d notes, %d points", bk_sequence_num_notes(c), bk_sequence_num_points(c, 0));
    bk_sequence_free(c);
    bk_sequence_free(s);
}

static void test_playback(void) {
    bk_sequence *s = bk_sequence_new(4.0);
    bk_sequence_add_note(s, 0.0, 0.5, 60.0f, 0.8f, 3);
    bk_sequence_add_note(s, 1.5, 0.5, 64.0f, 1.0f, 3);
    static abs_ev a[256], b[256];
    int na = 0, nb = 0;
    for (int pass = 0; pass < 2; pass++) {
        bk_sequence_player *p = bk_sequence_player_new(SR);
        CHECK(bk_sequence_player_queue(p, bk_sequence_clone(s), BK_SEQ_SWITCH_NOW) == NULL, "queue");
        bk_transport t = { 120.0, 0.0, 1, 4, 4, NULL };
        if (pass == 0) na = run(p, &t, 10 * BEAT, 512, a, 256);
        else nb = run(p, &t, 10 * BEAT, 61, b, 256);
        bk_sequence_player_free(p);
    }
    CHECK(na == 11, "events in 10 beats: %d", na);
    CHECK(na >= 8 && a[0].frame == 0 && a[0].e.type == BK_EVENT_NOTE_ON && a[0].e.target == 3 &&
          fabsf(a[0].e.value - 261.6256f) < 0.01f && a[0].e.velocity == 0.8f, "first note on");
    CHECK(na >= 8 && a[1].frame == BEAT / 2 && a[1].e.type == BK_EVENT_NOTE_OFF, "its off half a beat later: %ld",
          a[1].frame);
    CHECK(na >= 8 && a[2].frame == 3 * BEAT / 2 && a[3].frame == 2 * BEAT, "second note");
    CHECK(na >= 8 && a[4].frame == 4 * BEAT && a[6].frame == 4 * BEAT + 3 * BEAT / 2, "loops");
    int same = na == nb;
    for (int i = 0; same && i < na; i++)
        same = a[i].frame == b[i].frame && a[i].e.type == b[i].e.type && a[i].e.value == b[i].e.value;
    CHECK(same, "block size doesn't matter (512 vs 61)");

    /* not looping: once */
    bk_sequence_player *p = bk_sequence_player_new(SR);
    bk_sequence_player_set_loop(p, 0);
    bk_sequence_player_set_origin(p, 1.0);
    bk_sequence_player_queue(p, bk_sequence_clone(s), BK_SEQ_SWITCH_NOW);
    bk_transport t = { 120.0, 0.0, 1, 4, 4, NULL };
    na = run(p, &t, 12 * BEAT, 256, a, 256);
    CHECK(na == 4 && a[0].frame == BEAT, "once, from the origin: %d events, first at %ld", na,
          na ? a[0].frame : -1L);
    bk_sequence_player_free(p);

    /* stop mid-note: the note is released at once; tempo changes keep beats */
    p = bk_sequence_player_new(SR);
    bk_sequence_player_queue(p, bk_sequence_clone(s), BK_SEQ_SWITCH_NOW);
    t = (bk_transport){ 120.0, 0.0, 1, 4, 4, NULL };
    bk_event ev[64];
    CHECK(bk_sequence_player_render(p, &t, 1000, ev, 64) == 1, "on");
    t.playing = 0;
    int k = bk_sequence_player_render(p, &t, 1000, ev, 64);
    CHECK(k == 1 && ev[0].type == BK_EVENT_NOTE_OFF && ev[0].frame == 0, "stop releases");
    CHECK(bk_sequence_player_render(p, &t, 1000, ev, 64) == 0, "stopped: quiet");
    t = (bk_transport){ 60.0, 1.5, 1, 4, 4, NULL };     /* restart at the second note, half tempo */
    k = bk_sequence_player_render(p, &t, 48000, ev, 64);
    CHECK(k == 2 && ev[0].type == BK_EVENT_NOTE_ON && ev[0].frame == 0 && ev[1].type == BK_EVENT_NOTE_OFF &&
          ev[1].frame == 24000, "half a beat at 60 BPM is 24000 frames: %d %d", k, k > 1 ? ev[1].frame : -1);
    /* jump: releases, then plays from the new place without chasing */
    t = (bk_transport){ 120.0, 0.25, 1, 4, 4, NULL };
    k = bk_sequence_player_render(p, &t, 100, ev, 64);
    CHECK(k == 0, "jump into the middle of a note: not chased");
    bk_sequence_player_free(p);
    bk_sequence_free(s);
}

static void test_edges(void) {
    /* re-struck key and a very short note */
    bk_sequence *s = bk_sequence_new(2.0);
    bk_sequence_add_note(s, 0.0, 1.5, 60.0f, 1.0f, 0);
    bk_sequence_add_note(s, 1.0, 1.0, 60.0f, 1.0f, 0);
    bk_sequence_add_note(s, 0.5, 1e-9, 72.0f, 1.0f, 0);
    bk_sequence_player *p = bk_sequence_player_new(SR);
    bk_sequence_player_set_loop(p, 0);
    bk_sequence_player_queue(p, s, BK_SEQ_SWITCH_NOW);
    bk_transport t = { 120.0, 0.0, 1, 4, 4, NULL };
    static abs_ev a[64];
    int n = run(p, &t, 3 * BEAT, 128, a, 64);
    CHECK(n == 6, "events: %d", n);
    int ok = n == 6 && a[3].frame == BEAT && a[3].e.type == BK_EVENT_NOTE_OFF &&
             a[4].frame == BEAT && a[4].e.type == BK_EVENT_NOTE_ON && a[5].frame == 2 * BEAT;
    CHECK(ok, "re-struck: off then on at the same frame, one off at the end");
    CHECK(n == 6 && a[1].e.type == BK_EVENT_NOTE_ON && a[2].e.type == BK_EVENT_NOTE_OFF && a[2].frame > a[1].frame,
          "a tiny note still ends after it starts");
    bk_sequence_player_free(p);

    /* full buffer: note-offs are kept */
    s = bk_sequence_new(1.0);
    for (int i = 0; i < 20; i++) bk_sequence_add_note(s, 0.0, 0.001, 40.0f + (float)i, 1.0f, 0);
    for (int i = 0; i < 20; i++) bk_sequence_add_note(s, 0.002, 0.1, 70.0f + (float)i, 1.0f, 0);
    p = bk_sequence_player_new(SR);
    bk_sequence_player_queue(p, s, BK_SEQ_SWITCH_NOW);
    t = (bk_transport){ 120.0, 0.0, 1, 4, 4, NULL };
    bk_event ev[64];
    int k = bk_sequence_player_render(p, &t, 512, ev, 30);
    int offs = 0;
    for (int i = 0; i < k; i++) offs += ev[i].type == BK_EVENT_NOTE_OFF;
    CHECK(k == 30 && offs == 20 && bk_sequence_player_dropped(p) == 30, "offs first: %d events, %d offs, %d dropped",
          k, offs, bk_sequence_player_dropped(p));
    int sorted = 1;
    for (int i = 1; i < k; i++) sorted &= ev[i].frame >= ev[i - 1].frame;
    CHECK(sorted, "still sorted");
    bk_sequence_player_free(p);
}

static void test_automation(void) {
    bk_sequence *s = bk_sequence_new(4.0);
    int step = bk_sequence_lane(s, 0, 7), ramp = bk_sequence_lane(s, 2, 1);
    bk_sequence_add_point(s, step, 0.0, 1.0f, BK_SEQ_STEP);
    bk_sequence_add_point(s, step, 1.0, 2.0f, BK_SEQ_STEP);
    bk_seq_ramp(s, ramp, 2.0, 3.0, 0.0f, 100.0f, BK_SEQ_LINEAR);
    bk_sequence_player *p = bk_sequence_player_new(SR);
    bk_sequence_player_set_resolution(p, 1000);
    bk_sequence_player_queue(p, s, BK_SEQ_SWITCH_NOW);
    bk_transport t = { 120.0, 0.0, 1, 4, 4, NULL };
    static abs_ev a[512];
    int n = run(p, &t, 4 * BEAT, 300, a, 512);
    int steps = 0, ramps = 0, mono = 1, exact = 0;
    float last = -1.0f;
    for (int i = 0; i < n; i++) {
        if (a[i].e.param == 7 && a[i].e.target == 0) {
            steps++;
            if (a[i].e.value == 2.0f && a[i].frame == BEAT) exact = 1;
        } else if (a[i].e.param == 1 && a[i].e.target == 2) {
            ramps++;
            mono &= a[i].e.value >= last;
            last = a[i].e.value;
        }
    }
    CHECK(steps == 2 && exact, "step lane: 2 events, the jump on its frame (%d)", steps);
    CHECK(ramps == 25 && mono && last == 100.0f, "ramp: every 1000 frames over a beat, rising to 100: %d, %g",
          ramps, last);
    bk_sequence_player_free(p);
}

static void test_switching(void) {
    bk_sequence *a = bk_sequence_new(4.0), *b = bk_sequence_new(4.0), *c = bk_sequence_new(4.0);
    bk_sequence_add_note(a, 0.0, 0.25, 60.0f, 1.0f, 0);
    bk_sequence_add_note(a, 2.0, 0.25, 60.0f, 1.0f, 0);
    bk_sequence_add_note(b, 0.0, 0.25, 70.0f, 1.0f, 0);
    bk_sequence_add_note(c, 0.0, 0.25, 80.0f, 1.0f, 0);
    bk_sequence_player *p = bk_sequence_player_new(SR);
    bk_sequence_player_queue(p, a, BK_SEQ_SWITCH_NOW);
    bk_transport t = { 120.0, 0.0, 1, 4, 4, NULL };
    static abs_ev e[64];
    int n = run(p, &t, BEAT, 500, e, 64);
    CHECK(bk_sequence_player_queue(p, c, BK_SEQ_SWITCH_AT_LOOP) == NULL, "queued c");
    CHECK(bk_sequence_player_queue(p, b, BK_SEQ_SWITCH_AT_LOOP) == c, "b displaces c, which never played");
    bk_sequence_free(c);
    CHECK(bk_sequence_player_retired(p) == NULL, "nothing retired yet");
    n = run(p, &t, 7 * BEAT, 500, e, 64);   /* beats 1 .. 8 */
    int on2 = -1, on4 = -1;
    for (int i = 0; i < n; i++) {
        if (e[i].e.type != BK_EVENT_NOTE_ON) continue;
        long f = e[i].frame + BEAT;
        if (f == 2 * BEAT) on2 = fabsf(e[i].e.value - 261.6f) < 0.1f;
        if (f == 4 * BEAT) on4 = fabsf(e[i].e.value - bk_note_to_hz(70.0f)) < 0.01f;
    }
    CHECK(on2 == 1 && on4 == 1, "a plays to its loop end, b starts exactly on beat 4 (%d %d)", on2, on4);
    bk_sequence *r = bk_sequence_player_retired(p);
    CHECK(r == a && bk_sequence_player_retired(p) == NULL, "a retired");
    bk_sequence_free(r);
    bk_sequence_player_free(p);
}

static void test_compose(void) {
    int h[8];
    bk_euclid(h, 8, 3, 0);
    CHECK(h[0] && !h[1] && !h[2] && h[3] && !h[4] && !h[5] && h[6] && !h[7], "E(3,8) = x..x..x.");
    bk_euclid(h, 8, 3, 1);
    CHECK(!h[0] && h[1] && h[4] && h[7], "rotated a step later");
    CHECK(bk_euclid(h, 0, 1, 0) < 0 && bk_euclid(h, 4, 9, 0) == 4, "bounds");

    bk_sequence *s = bk_sequence_new(4.0);
    bk_seq_place pl = { 0.0, 0.0, 0.25, 0.5, 0.9f, 1 };
    bk_seq_euclid(s, 5, 2, 0, &pl, 36.0f);   /* 5 steps over 16: a polymeter */
    CHECK(bk_sequence_num_notes(s) == 7 && bk_sequence_notes(s)[2].start == 1.25, "rhythm repeats to the end: %d",
          bk_sequence_num_notes(s));
    bk_sequence_clear(s);

    int chord[3] = { 64, 60, 67 };
    pl.end = 2.0;
    bk_seq_arpeggio(s, chord, 3, BK_ARP_UP_DOWN, 2, &pl, 0);
    static const float want[8] = { 60, 64, 67, 72, 76, 79, 76, 72 };
    int ok = bk_sequence_num_notes(s) == 8;
    for (int i = 0; ok && i < 8; i++) ok = bk_sequence_notes(s)[i].key == want[i];
    CHECK(ok, "up-down over two octaves");
    bk_sequence_clear(s);

    int degrees[3] = { 0, 3, 4 };
    pl = (bk_seq_place){ 0.0, 3.0, 1.0, 1.0, 0.7f, 2 };
    bk_seq_progression(s, 0, BK_SCALE_MAJOR, degrees, 3, 3, 4, BK_VOICING_CLOSE, 1, &pl);
    const bk_seq_note *n = bk_sequence_notes(s);
    CHECK(bk_sequence_num_notes(s) == 9 && n[0].key == 60 && n[1].key == 64 && n[2].key == 67, "I in C");
    float iv[3] = { n[3].key, n[4].key, n[5].key };
    CHECK(iv[0] + iv[1] + iv[2] == 60 + 65 + 69, "IV voice-led to C F A: %g %g %g", iv[0], iv[1], iv[2]);
    bk_sequence_clear(s);

    pl = (bk_seq_place){ 0.0, 0.0, 0.25, 1.0, 0.8f, 0 };
    bk_seq_walk(s, 0, BK_SCALE_MINOR, 3, -2, 5, 2, NULL, 0, &pl, 7);
    ok = bk_sequence_num_notes(s) == 16;
    for (int i = 0; ok && i < 16; i++) {
        float k = bk_sequence_notes(s)[i].key;
        ok = k >= (float)bk_scale_note(0, BK_SCALE_MINOR, -2, 3) && k <= (float)bk_scale_note(0, BK_SCALE_MINOR, 5, 3) &&
             bk_scale_contains(0, BK_SCALE_MINOR, (int)k);
    }
    CHECK(ok, "walk stays in scale and range");
    bk_sequence *s2 = bk_sequence_new(4.0);
    bk_seq_walk(s2, 0, BK_SCALE_MINOR, 3, -2, 5, 2, NULL, 0, &pl, 7);
    ok = 1;
    for (int i = 0; i < 16; i++) ok &= bk_sequence_notes(s)[i].key == bk_sequence_notes(s2)[i].key;
    CHECK(ok, "same seed, same walk");
    bk_sequence_free(s2);
    bk_sequence_clear(s);

    bk_sequence_add_note(s, 0.0, 0.1, 60.0f, 0.5f, 0);   /* C */
    bk_sequence_add_note(s, 0.5, 0.1, 64.0f, 0.5f, 0);   /* E */
    bk_sequence_add_note(s, 1.1, 0.1, 61.0f, 0.5f, 0);   /* C#: off the scale */
    bk_seq_transpose_scale(s, 0, BK_SCALE_MAJOR, 1);
    n = bk_sequence_notes(s);
    CHECK(n[0].key == 62 && n[1].key == 65 && n[2].key == 62, "a scale step up: %g %g %g", n[0].key, n[1].key,
          n[2].key);
    bk_seq_swing(s, 0.5, 1.0f);
    CHECK(fabs(n[1].start - (0.5 + 1.0 / 6.0)) < 1e-9 && n[0].start == 0.0, "swing delays the off-beat");
    bk_seq_quantize(s, 0.5, 1.0f);
    CHECK(n[0].start == 0.0 && n[1].start == 0.5 && n[2].start == 1.0, "quantize snaps");
    bk_seq_humanize(s, 0.05, 0.2f, 3);
    ok = 1;
    for (int i = 0; i < 3; i++) {
        int near = n[i].start > 3.95 - 1e-9;
        for (int k = 0; k < 3; k++) near |= fabs(n[i].start - (double)k * 0.5) < 0.05 + 1e-9;
        ok &= near;
    }
    CHECK(ok, "humanize stays within its range (or wraps)");
    bk_seq_thin(s, 1.0f, 1);
    CHECK(bk_sequence_num_notes(s) == 3, "keep 1: all");
    bk_seq_thin(s, 0.0f, 1);
    CHECK(bk_sequence_num_notes(s) == 0, "keep 0: none");

    int l = bk_sequence_lane(s, 0, 0);
    bk_seq_lane_wave(s, l, BK_SEQ_WAVE_SINE, 0.0, 4.0, 2.0, -1.0f, 1.0f, 0);
    CHECK(fabsf(bk_sequence_lane_value(s, l, 0.5)) < 1e-6f && bk_sequence_lane_value(s, l, 1.0) == 1.0f &&
          fabsf(bk_sequence_lane_value(s, l, 0.25) - (float)(-cos(0.7853981633974483))) < 1e-5f, "sine wave");
    bk_sequence_clear_lane(s, l);
    bk_seq_lane_wave(s, l, BK_SEQ_WAVE_SAW, 0.0, 4.0, 1.0, 0.0f, 1.0f, 0);
    CHECK(fabsf(bk_sequence_lane_value(s, l, 0.5) - 0.5f) < 1e-5f && bk_sequence_lane_value(s, l, 1.0) == 0.0f,
          "saw: rises, then falls back");
    bk_sequence_free(s);
}

void test_sequence(void) {
    test_data();
    test_playback();
    test_edges();
    test_automation();
    test_switching();
    test_compose();
}
