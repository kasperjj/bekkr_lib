/*
 * Tests for bk_poly. Allocation is checked exactly with a probe voice
 * that outputs frequency × 0.001 while sounding and logs its note calls;
 * a real voice patch then runs through the generic unit contract.
 */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "test.h"
#include "bekkr/bekkr.h"

#define SR 48000.0f
#define RELEASE_SAMPLES 100

/* ── Probe voice ──────────────────────────────────────────────────── */

typedef struct { float freq; int held, release_left; } probe;

typedef struct { char op; const void *who; float f; } probe_event;
static probe_event g_log[256];
static int g_nlog;

static void log_event(char op, const void *who, float f) {
    if (g_nlog < 256) { g_log[g_nlog].op = op; g_log[g_nlog].who = who; g_log[g_nlog].f = f; g_nlog++; }
}

static const bk_param_info k_probe_params[1] = {
    { "level", "Level", "", "Unused.", BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 1.0f, 0, NULL },
};
static float g_probe_level;

static bk_status pr_init(const bk_unit_class *c, void *u, float sr, void *m, size_t s) {
    (void)c; (void)sr; (void)m; (void)s;
    memset(u, 0, sizeof(probe));
    return BK_OK;
}
static void pr_reset(void *u) { memset(u, 0, sizeof(probe)); }
static void pr_set(void *u, int p, float v) { (void)u; (void)p; g_probe_level = v; }
static float pr_get(const void *u, int p) { (void)u; (void)p; return g_probe_level; }
static void pr_process(void *u, const float *const *in, float *const *out, int n) {
    probe *p = (probe *)u;
    (void)in;
    for (int i = 0; i < n; i++) {
        out[0][i] = (p->held || p->release_left > 0) ? p->freq * 0.001f : 0.0f;
        if (!p->held && p->release_left > 0) p->release_left--;
    }
}
static void pr_on(void *u, float f, float v) {
    probe *p = (probe *)u;
    (void)v;
    log_event('+', u, f);
    p->freq = f;
    p->held = 1;
}
static void pr_off(void *u, float f) {
    probe *p = (probe *)u;
    log_event('-', u, f);
    if (p->held && fabsf(f / p->freq - 1.0f) < 1e-4f) {
        p->held = 0;
        p->release_left = RELEASE_SAMPLES;
    }
}
static int pr_active(const void *u) {
    const probe *p = (const probe *)u;
    return p->held || p->release_left > 0;
}

static const bk_unit_class k_probe = {
    .id = "probe", .name = "Probe", .category = "voice", .description = "Test voice.",
    .num_inputs = 0, .num_outputs = 1, .num_params = 1, .params = k_probe_params,
    .state_size = sizeof(probe), .init = pr_init, .reset = pr_reset,
    .set_param = pr_set, .get_param = pr_get, .process = pr_process,
    .note_on = pr_on, .note_off = pr_off, .active = pr_active,
};

typedef struct { const bk_unit_class *cls; void *u; float l[64], r[64]; } rig;

static rig make(int voices) {
    rig g;
    g.cls = bk_poly_build(&k_probe, voices, "probe_poly", "Probe Poly");
    g.u = g.cls ? bk_unit_new(g.cls, SR) : NULL;
    CHECK(g.u != NULL, "probe poly build");
    return g;
}
static void drop(rig *g) { bk_unit_free(g->u); bk_poly_class_free(g->cls); }
static void setp(rig *g, bk_poly_param p, float v) { g->cls->set_param(g->u, bk_poly_param_index(g->cls, p), v); }

/* Render n samples; return the last left sample. */
static float run(rig *g, int n) {
    float last = 0.0f;
    while (n > 0) {
        int k = n < 64 ? n : 64;
        float *o[2] = { g->l, g->r };
        g->cls->process(g->u, NULL, o, k);
        last = g->l[k - 1];
        n -= k;
    }
    return last;
}

static int near(float a, float b) { return fabsf(a - b) < 1e-5f; }
/* A centred mono voice is -3 dB on each side (constant-power pan). */
static float CP(float x) { return x * 0.70710678f; }

/* ── Tests ────────────────────────────────────────────────────────── */

static void test_build(void) {
    CHECK(bk_poly_build(NULL, 4, NULL, NULL) == NULL, "null voice");
    CHECK(bk_poly_build(&k_probe, 0, NULL, NULL) == NULL, "zero voices");
    CHECK(bk_poly_build(&k_probe, BK_POLY_MAX_VOICES + 1, NULL, NULL) == NULL, "too many voices");
    CHECK(bk_poly_build(&bk_plate_class, 4, NULL, NULL) == NULL, "voice without notes");
    const bk_unit_class *c = bk_poly_build(&k_probe, 6, NULL, NULL);
    CHECK(c && c->num_params == 1 + BK_POLY_NUM_PARAMS && c->num_outputs == 2, "poly shape");
    CHECK(c && strcmp(c->params[0].id, "level") == 0, "voice params first");
    CHECK(c && bk_poly_param_index(c, BK_POLY_VOICES) == 1 && c->params[1].max == 6.0f &&
          c->params[1].def == 6.0f, "voices param sized to the build");
    CHECK(bk_poly_param_index(&bk_osc_class, BK_POLY_MODE) == -1, "not a poly");
    bk_poly_class_free(c);
}

static void test_allocation(void) {
    rig g = make(4);
    if (!g.u) return;
    g.cls->note_on(g.u, 100.0f, 1.0f);
    g.cls->note_on(g.u, 200.0f, 1.0f);
    g.cls->note_on(g.u, 300.0f, 1.0f);
    CHECK(near(run(&g, 10), CP(0.6f)), "three notes sum");
    CHECK(near(g.r[9], CP(0.6f)), "centred voices on both sides");
    CHECK(bk_poly_voices_sounding(g.u) == 3, "three voices");
    g.cls->note_off(g.u, 200.0f);
    CHECK(near(run(&g, 10), CP(0.6f)), "released note rings on");
    CHECK(near(run(&g, RELEASE_SAMPLES + 64), CP(0.4f)), "released note ends");
    CHECK(bk_poly_voices_sounding(g.u) == 2, "voice freed");
    g.cls->note_on(g.u, 100.0f, 1.0f);
    CHECK(near(run(&g, 10), CP(0.4f)) && bk_poly_voices_sounding(g.u) == 2, "same note reuses its voice");
    bk_poly_all_notes_off(g.u);
    run(&g, RELEASE_SAMPLES + 64);
    CHECK(bk_poly_voices_sounding(g.u) == 0 && !g.cls->active(g.u), "all notes off");
    drop(&g);
}

static void test_stealing(void) {
    /* released first */
    rig g = make(2);
    if (!g.u) return;
    g.cls->note_on(g.u, 100.0f, 1.0f);
    g.cls->note_on(g.u, 200.0f, 1.0f);
    g.cls->note_off(g.u, 100.0f);
    g.cls->note_on(g.u, 300.0f, 1.0f);
    CHECK(near(run(&g, 10), CP(0.5f)), "steal released first: %g", g.l[9]);
    drop(&g);

    /* oldest, both held */
    g = make(2);
    if (!g.u) return;
    setp(&g, BK_POLY_STEAL, BK_POLY_STEAL_OLDEST);
    g.cls->note_on(g.u, 200.0f, 1.0f);
    g.cls->note_on(g.u, 100.0f, 1.0f);
    g.cls->note_on(g.u, 300.0f, 1.0f);
    CHECK(near(run(&g, 10), CP(0.4f)), "steal oldest: %g", g.l[9]);
    drop(&g);

    /* quietest */
    g = make(2);
    if (!g.u) return;
    setp(&g, BK_POLY_STEAL, BK_POLY_STEAL_QUIETEST);
    g.cls->note_on(g.u, 200.0f, 1.0f);
    g.cls->note_on(g.u, 100.0f, 1.0f);
    run(&g, 64);
    g.cls->note_on(g.u, 300.0f, 1.0f);
    CHECK(near(run(&g, 10), CP(0.5f)), "steal quietest: %g", g.l[9]);
    drop(&g);

    /* none */
    g = make(2);
    if (!g.u) return;
    setp(&g, BK_POLY_STEAL, BK_POLY_STEAL_NONE);
    g.cls->note_on(g.u, 100.0f, 1.0f);
    g.cls->note_on(g.u, 200.0f, 1.0f);
    g.cls->note_on(g.u, 300.0f, 1.0f);
    CHECK(near(run(&g, 10), CP(0.3f)), "no stealing drops the note: %g", g.l[9]);
    drop(&g);

    /* voices param limits polyphony */
    g = make(8);
    if (!g.u) return;
    setp(&g, BK_POLY_VOICES, 2);
    for (int i = 1; i <= 4; i++) g.cls->note_on(g.u, 100.0f * (float)i, 1.0f);
    CHECK(bk_poly_voices_sounding(g.u) == 2, "voices param caps polyphony");
    drop(&g);
}

static void test_mono(void) {
    rig g = make(4);
    if (!g.u) return;
    setp(&g, BK_POLY_MODE, BK_POLY_MODE_MONO);
    g.cls->note_on(g.u, 100.0f, 1.0f);
    g.cls->note_on(g.u, 200.0f, 1.0f);
    CHECK(near(run(&g, 10), CP(0.2f)) && bk_poly_voices_sounding(g.u) == 1, "mono plays last");
    g_nlog = 0;
    g.cls->note_off(g.u, 200.0f);
    CHECK(near(run(&g, 10), CP(0.1f)), "mono falls back to held note");
    CHECK(g_nlog == 2 && g_log[0].op == '-' && g_log[1].op == '+' && g_log[1].f == 100.0f,
          "mono retriggers: off then on");
    g.cls->note_off(g.u, 100.0f);
    CHECK(near(run(&g, RELEASE_SAMPLES + 64), CP(0.0f)), "mono releases");

    setp(&g, BK_POLY_PRIORITY, BK_POLY_PRIORITY_LOW);
    g.cls->note_on(g.u, 200.0f, 1.0f);
    g.cls->note_on(g.u, 100.0f, 1.0f);
    g.cls->note_on(g.u, 300.0f, 1.0f);
    CHECK(near(run(&g, 10), CP(0.1f)), "low priority");
    setp(&g, BK_POLY_PRIORITY, BK_POLY_PRIORITY_HIGH);
    CHECK(near(run(&g, 10), CP(0.3f)), "high priority");
    drop(&g);

    g = make(4);
    if (!g.u) return;
    setp(&g, BK_POLY_MODE, BK_POLY_MODE_LEGATO);
    g.cls->note_on(g.u, 100.0f, 1.0f);
    g_nlog = 0;
    g.cls->note_on(g.u, 200.0f, 1.0f);
    CHECK(g_nlog == 2 && g_log[0].op == '+' && g_log[0].f == 200.0f && g_log[1].op == '-' &&
          g_log[1].f == 100.0f, "legato: new note on before old note off");
    CHECK(near(run(&g, 10), CP(0.2f)), "legato sounds new note");
    drop(&g);
}

static void test_unison(void) {
    rig g = make(6);
    if (!g.u) return;
    setp(&g, BK_POLY_UNISON, 3);
    setp(&g, BK_POLY_UNISON_DETUNE, 100.0f);
    setp(&g, BK_POLY_UNISON_SPREAD, 1.0f);
    g.cls->note_on(g.u, 200.0f, 1.0f);
    run(&g, 10);
    float lo = 200.0f * powf(2.0f, -50.0f / 1200.0f), hi = 200.0f * powf(2.0f, 50.0f / 1200.0f);
    float norm = 1.0f / sqrtf(3.0f);
    CHECK(near(g.l[9], (lo + CP(200.0f)) * 0.001f * norm), "unison left: %g", g.l[9]);
    CHECK(near(g.r[9], (hi + CP(200.0f)) * 0.001f * norm), "unison right: %g", g.r[9]);
    CHECK(bk_poly_voices_sounding(g.u) == 3, "three unison voices");
    g.cls->note_on(g.u, 300.0f, 1.0f);
    g.cls->note_on(g.u, 400.0f, 1.0f);   /* 6 voices / 3 = 2 notes: steals */
    CHECK(bk_poly_voices_sounding(g.u) == 6, "two unison notes fill six voices");
    g.cls->note_off(g.u, 400.0f);
    run(&g, RELEASE_SAMPLES + 64);
    CHECK(bk_poly_voices_sounding(g.u) == 3, "unison note releases all its voices");
    drop(&g);
}

static void test_chords(void) {
    rig g = make(8);
    if (!g.u) return;
    const float c1[3] = { 100.0f, 125.0f, 150.0f };
    const float c2[3] = { 100.0f, 133.0f, 167.0f };
    const float c3[2] = { 90.0f, 120.0f };
    bk_poly_set_chord(g.u, c1, 3, 1.0f);
    CHECK(near(run(&g, 10), CP(0.375f)), "first chord");
    g_nlog = 0;
    bk_poly_set_chord(g.u, c2, 3, 1.0f);
    CHECK(near(run(&g, 10), CP(0.4f)), "second chord: %g", g.l[9]);
    int touched_100 = 0, ok_order = 1;
    for (int i = 0; i < g_nlog; i++) {
        if (g_log[i].f == 100.0f) touched_100 = 1;
        if (g_log[i].op == '-' && (i == 0 || g_log[i - 1].op != '+' || g_log[i - 1].who != g_log[i].who))
            ok_order = 0;
    }
    CHECK(!touched_100, "common tone stays");
    CHECK(g_nlog == 4 && ok_order, "moving voices slide (on before off): %d events", g_nlog);
    CHECK(bk_poly_voices_sounding(g.u) == 3, "chord keeps its voices");
    bk_poly_set_chord(g.u, c3, 2, 1.0f);
    run(&g, RELEASE_SAMPLES + 64);
    CHECK(near(g.l[63], CP(0.21f)) && bk_poly_voices_sounding(g.u) == 2, "smaller chord releases one");
    bk_poly_set_chord(g.u, NULL, 0, 1.0f);
    run(&g, RELEASE_SAMPLES + 64);
    CHECK(bk_poly_voices_sounding(g.u) == 0, "empty chord releases all");
    drop(&g);
}

/* A real voice: oscillator through an ADSR-driven VCA, made polyphonic,
 * then followed by a reverb in an outer patch. */
static void test_real_voice(void) {
    bk_patch_builder *b = bk_patch_builder_new("simple_voice", "Simple Voice");
    int osc = bk_patch_add(b, &bk_osc_class, "osc");
    int env = bk_patch_add(b, &bk_env_adsr_class, "env");
    int vca = bk_patch_add(b, &bk_vca_class, "vca");
    bk_patch_set(b, osc, BK_OSC_WAVEFORM, BK_OSC_SAW);
    bk_patch_set(b, env, BK_ENV_ADSR_RELEASE, 0.1f);
    bk_patch_set(b, vca, BK_VCA_GAIN, 0.0f);
    bk_patch_connect(b, osc, 0, vca, 0);
    bk_patch_connect(b, vca, 0, BK_PATCH_IO, bk_patch_add_output(b, "out", "Out"));
    bk_patch_modulate(b, env, 0, vca, BK_VCA_GAIN, 1.0f);
    bk_patch_expose(b, "release", "Release", env, BK_ENV_ADSR_RELEASE);
    const bk_unit_class *voice = bk_patch_build(b);
    CHECK(voice != NULL, "voice build");
    if (!voice) { bk_patch_builder_free(b); return; }

    const bk_unit_class *poly = bk_poly_build(voice, 8, "simple_poly", "Simple Poly");
    CHECK(poly != NULL, "poly of a patch");
    CHECK(bk_poly_voice(poly) == voice && bk_poly_voice(voice) == NULL, "voice getter");
    if (!poly) { bk_patch_class_free(voice); return; }
    bk_test_unit_class(poly);

    void *s = bk_unit_new(poly, SR);
    static float l[4800], r[4800];
    float *o[2] = { l, r };
    poly->note_on(s, 220.0f, 1.0f);
    poly->note_on(s, 277.2f, 1.0f);
    poly->note_on(s, 329.6f, 1.0f);
    poly->process(s, NULL, o, 4800);
    float peak = 0.0f;
    for (int i = 0; i < 4800; i++) peak = fmaxf(peak, fabsf(l[i]));
    CHECK(peak > 0.1f && peak < 4.0f, "chord sounds: %g", peak);
    CHECK(bk_poly_voices_sounding(s) == 3, "three voices running");
    poly->note_off(s, 220.0f);
    poly->note_off(s, 277.2f);
    poly->note_off(s, 329.6f);
    for (int k = 0; k < 10; k++) poly->process(s, NULL, o, 4800);
    CHECK(bk_poly_voices_sounding(s) == 0 && !poly->active(s), "voices stop after release");
    bk_unit_free(s);

    /* poly → plate inside a patch: effects after the poly */
    b = bk_patch_builder_new("synth", "Synth");
    int pn = bk_patch_add(b, poly, "voices");
    int pl = bk_patch_add(b, &bk_plate_class, "plate");
    bk_patch_connect(b, pn, 0, pl, 0);
    bk_patch_connect(b, pn, 1, pl, 1);
    bk_patch_connect(b, pl, 0, BK_PATCH_IO, bk_patch_add_output(b, "out_left", "Out L"));
    bk_patch_connect(b, pl, 1, BK_PATCH_IO, bk_patch_add_output(b, "out_right", "Out R"));
    const bk_unit_class *synth = bk_patch_build(b);
    CHECK(synth != NULL, "synth build");
    if (synth) {
        CHECK(synth->note_on != NULL, "notes reach the poly through the patch");
        bk_test_unit_class(synth);
        /* reach the poly behind the reverb to set a chord */
        void *si = bk_unit_new(synth, SR);
        void *pi = bk_patch_node(synth, si, pn);
        CHECK(pi != NULL && bk_patch_node_class(synth, pn) == poly, "node access");
        CHECK(bk_patch_node(synth, si, 99) == NULL && bk_patch_node(poly, si, 0) == NULL,
              "node access guards");
        const float chord[3] = { 220.0f, 277.2f, 329.6f };
        bk_poly_set_chord(pi, chord, 3, 1.0f);
        synth->process(si, NULL, o, 4800);
        CHECK(bk_poly_voices_sounding(pi) == 3, "chord set through the patch");
        float pk = 0.0f;
        for (int i = 0; i < 4800; i++) pk = fmaxf(pk, fabsf(l[i]));
        CHECK(pk > 0.01f, "chord heard after the reverb: %g", pk);
        bk_unit_free(si);
        bk_patch_class_free(synth);
    } else {
        bk_patch_builder_free(b);
    }
    bk_poly_class_free(poly);
    bk_patch_class_free(voice);
}

/* ── Stereo placement ─────────────────────────────────────────────── */

static void test_pan_modes(void) {
    rig g = make(4);
    if (!g.u) return;
    setp(&g, BK_POLY_PAN_MODE, BK_POLY_PAN_ALTERNATE);
    setp(&g, BK_POLY_PAN_AMOUNT, 1.0f);
    g.cls->note_on(g.u, 100.0f, 1.0f);
    run(&g, 10);
    CHECK(near(g.l[9], 0.1f) && near(g.r[9], 0.0f), "alternate: first note hard left");
    g.cls->note_on(g.u, 200.0f, 1.0f);
    run(&g, 10);
    CHECK(near(g.l[9], 0.1f) && near(g.r[9], 0.2f), "alternate: second note hard right");
    drop(&g);

    g = make(3);
    if (!g.u) return;
    setp(&g, BK_POLY_PAN_MODE, BK_POLY_PAN_SPREAD);
    setp(&g, BK_POLY_PAN_AMOUNT, 1.0f);
    g.cls->note_on(g.u, 100.0f, 1.0f);
    g.cls->note_on(g.u, 200.0f, 1.0f);
    g.cls->note_on(g.u, 300.0f, 1.0f);
    run(&g, 10);
    CHECK(near(g.l[9], 0.1f + CP(0.2f)) && near(g.r[9], CP(0.2f) + 0.3f), "spread: fixed places");
    drop(&g);

    g = make(2);
    if (!g.u) return;
    setp(&g, BK_POLY_PAN_MODE, BK_POLY_PAN_PITCH);
    setp(&g, BK_POLY_PAN_AMOUNT, 1.0f);
    g.cls->note_on(g.u, 261.6255653f * 8.0f, 1.0f);   /* three octaves above C4 */
    run(&g, 10);
    CHECK(near(g.l[9], 0.0f) && g.r[9] > 2.0f, "pitch: high note right");
    drop(&g);

    /* random: notes differ, and a re-seed repeats the placement */
    float first[2][2];
    for (int t = 0; t < 2; t++) {
        g = make(2);
        if (!g.u) return;
        setp(&g, BK_POLY_PAN_MODE, BK_POLY_PAN_RANDOM);
        setp(&g, BK_POLY_PAN_AMOUNT, 1.0f);
        g.cls->seed(g.u, 1234u);
        g.cls->reset(g.u);
        g.cls->note_on(g.u, 100.0f, 1.0f);
        run(&g, 10);
        first[t][0] = g.l[9];
        first[t][1] = g.r[9];
        drop(&g);
    }
    CHECK(first[0][0] == first[1][0] && first[0][1] == first[1][1], "random pan repeats per seed");
    CHECK(!near(first[0][0], first[0][1]), "random pan is off centre");

    /* a chord move keeps each voice's place */
    g = make(4);
    if (!g.u) return;
    setp(&g, BK_POLY_PAN_MODE, BK_POLY_PAN_ALTERNATE);
    setp(&g, BK_POLY_PAN_AMOUNT, 1.0f);
    const float c1[2] = { 100.0f, 200.0f }, c2[2] = { 110.0f, 220.0f };
    bk_poly_set_chord(g.u, c1, 2, 1.0f);
    bk_poly_set_chord(g.u, c2, 2, 1.0f);
    run(&g, 10);
    CHECK(near(g.l[9], 0.11f) && near(g.r[9], 0.22f), "moved notes keep their place");
    drop(&g);
}

/* ── Per-voice signals ────────────────────────────────────────────── */

/* out = in·1000 + pitch + 10·velocity + 100·gate (+ pan on a 2nd output). */
static const bk_port_info k_sig_in[4] = {
    { "in", "In", "", "Audio in.", BK_PORT_AUDIO, -1.0f, 1.0f },
    { "voice_pitch", "P", "oct", "p", BK_PORT_CONTROL, -5.0f, 5.0f },
    { "voice_velocity", "V", "", "v", BK_PORT_CONTROL, 0.0f, 1.0f },
    { "voice_gate", "G", "", "g", BK_PORT_CONTROL, 0.0f, 1.0f },
};
static void sg_process(void *u, const float *const *in, float *const *out, int n) {
    probe *p = (probe *)u;
    for (int i = 0; i < n; i++)
        out[0][i] = (p->held || p->release_left > 0)
                  ? in[0][i] * 1000.0f + in[1][i] + 10.0f * in[2][i] + 100.0f * in[3][i] : 0.0f;
    for (int i = 0; i < n; i++) if (!p->held && p->release_left > 0) p->release_left--;
}
static const bk_unit_class k_sig_probe = {
    .id = "sig_probe", .name = "Signal Probe", .category = "voice", .description = "Test voice.",
    .num_inputs = 4, .num_outputs = 1, .inputs = k_sig_in, .num_params = 1, .params = k_probe_params,
    .state_size = sizeof(probe), .init = pr_init, .reset = pr_reset,
    .set_param = pr_set, .get_param = pr_get, .process = sg_process,
    .note_on = pr_on, .note_off = pr_off, .active = pr_active,
};

static const bk_port_info k_pan_in[1] = {
    { "voice_pan", "Pan", "", "p", BK_PORT_CONTROL, -1.0f, 1.0f },
};
static void sp_process(void *u, const float *const *in, float *const *out, int n) {
    probe *p = (probe *)u;
    for (int i = 0; i < n; i++) {
        int on = p->held || p->release_left > 0;
        out[0][i] = on ? 1.0f - in[0][i] : 0.0f;
        out[1][i] = on ? 1.0f + in[0][i] : 0.0f;
    }
}
static const bk_unit_class k_pan_probe = {
    .id = "pan_probe", .name = "Pan Probe", .category = "voice", .description = "Test voice.",
    .num_inputs = 1, .num_outputs = 2, .inputs = k_pan_in, .num_params = 1, .params = k_probe_params,
    .state_size = sizeof(probe), .init = pr_init, .reset = pr_reset,
    .set_param = pr_set, .get_param = pr_get, .process = sp_process,
    .note_on = pr_on, .note_off = pr_off, .active = pr_active,
};

static void test_signals(void) {
    const bk_unit_class *c = bk_poly_build(&k_sig_probe, 2, NULL, NULL);
    CHECK(c && c->num_inputs == 1 && strcmp(bk_unit_input(c, 0)->id, "in") == 0,
          "signal inputs are not poly inputs");
    if (!c) return;
    void *u = bk_unit_new(c, SR);
    float x[64], l[64], r[64];
    for (int i = 0; i < 64; i++) x[i] = 0.001f;
    const float *in[1] = { x };
    float *o[2] = { l, r };
    c->note_on(u, 261.6255653f * 2.0f, 0.5f);   /* C5: one octave */
    c->process(u, in, o, 64);
    CHECK(near(l[63], CP(1.0f + 1.0f + 5.0f + 100.0f)), "pitch, velocity, gate, input: %g", l[63]);
    c->note_off(u, 261.6255653f * 2.0f);
    c->process(u, in, o, 64);
    CHECK(near(l[63], CP(1.0f + 1.0f + 5.0f)), "gate falls on note_off: %g", l[63]);
    bk_unit_free(u);
    bk_poly_class_free(c);

    c = bk_poly_build(&k_pan_probe, 2, NULL, NULL);
    if (!c) { CHECK(0, "pan probe build"); return; }
    CHECK(c->num_inputs == 0, "voice_pan is not a poly input");
    u = bk_unit_new(c, SR);
    c->set_param(u, bk_poly_param_index(c, BK_POLY_PAN_MODE), BK_POLY_PAN_ALTERNATE);
    c->set_param(u, bk_poly_param_index(c, BK_POLY_PAN_AMOUNT), 1.0f);
    c->note_on(u, 100.0f, 1.0f);
    c->process(u, NULL, o, 64);
    CHECK(near(l[63], 2.0f) && near(r[63], 0.0f), "self-panning voice gets its place, mixed unpanned");
    bk_unit_free(u);
    bk_poly_class_free(c);

    float d = bk_voice_pitch_depth(&bk_ladder_class.params[BK_LADDER_CUTOFF], 1.0f);
    CHECK(fabsf(d - 5.0f / log2f(1000.0f)) < 1e-5f, "key tracking depth: %g", d);
}

/* ── Explicit voice assignment ────────────────────────────────────── */

static void test_set_voices(void) {
    rig g = make(4);
    if (!g.u) return;
    const float a[3] = { 100.0f, 100.0f, 150.0f };
    bk_poly_set_voices(g.u, a, 3, 1.0f);
    CHECK(near(run(&g, 10), CP(0.35f)) && bk_poly_voices_sounding(g.u) == 3, "doubled note stays doubled");
    g_nlog = 0;
    const float b[3] = { 150.0f, 100.0f, 100.0f };
    bk_poly_set_voices(g.u, b, 3, 1.0f);
    CHECK(near(run(&g, 10), CP(0.35f)), "roles swap");
    CHECK(g_nlog == 4 && g_log[0].op == '+' && g_log[0].f == 150.0f && g_log[1].op == '-' &&
          g_log[1].f == 100.0f, "voice 0 slides to its own new note: %d events", g_nlog);
    const float c[2] = { 0.0f, 100.0f };
    bk_poly_set_voices(g.u, c, 2, 1.0f);
    run(&g, RELEASE_SAMPLES + 64);
    CHECK(bk_poly_voices_sounding(g.u) == 1, "zero and missing entries release");
    drop(&g);
}

/* Voices without an active hook stop on release. */
static const bk_unit_class k_probe_noactive = {
    .id = "probe_na", .name = "Probe", .category = "voice", .description = "Test voice.",
    .num_inputs = 0, .num_outputs = 1, .num_params = 1, .params = k_probe_params,
    .state_size = sizeof(probe), .init = pr_init, .reset = pr_reset,
    .set_param = pr_set, .get_param = pr_get, .process = pr_process,
    .note_on = pr_on, .note_off = pr_off,
};

static void test_no_active(void) {
    const bk_unit_class *c = bk_poly_build(&k_probe_noactive, 2, NULL, NULL);
    if (!c) { CHECK(0, "build"); return; }
    void *u = bk_unit_new(c, SR);
    c->note_on(u, 100.0f, 1.0f);
    CHECK(bk_poly_voices_sounding(u) == 1, "running while held");
    c->note_off(u, 100.0f);
    CHECK(bk_poly_voices_sounding(u) == 0, "stopped at release");
    bk_unit_free(u);
    bk_poly_class_free(c);
}

/* ── Creative stealing ────────────────────────────────────────────── */

/* Hold 100, 300, 200 on two voices... then play `next`; return the sum. */
static float steal_case(bk_poly_steal mode, float next) {
    rig g = make(3);
    if (!g.u) return -1.0f;
    setp(&g, BK_POLY_STEAL, (float)mode);
    g.cls->note_on(g.u, 100.0f, 1.0f);
    g.cls->note_on(g.u, 300.0f, 1.0f);
    g.cls->note_on(g.u, 200.0f, 1.0f);
    g.cls->note_on(g.u, next, 1.0f);
    float v = run(&g, 10);
    drop(&g);
    return v;
}

static void test_creative_stealing(void) {
    CHECK(near(steal_case(BK_POLY_STEAL_NEWEST, 400.0f), CP(0.8f)), "newest: 200 gives way");
    CHECK(near(steal_case(BK_POLY_STEAL_HIGHEST, 400.0f), CP(0.7f)), "highest: 300 gives way");
    CHECK(near(steal_case(BK_POLY_STEAL_LOWEST, 400.0f), CP(0.9f)), "lowest: 100 gives way");

    /* newest: a held drone stays while the last voice keeps changing */
    rig g = make(2);
    if (!g.u) return;
    setp(&g, BK_POLY_STEAL, BK_POLY_STEAL_NEWEST);
    g.cls->note_on(g.u, 100.0f, 1.0f);
    for (int i = 2; i <= 5; i++) g.cls->note_on(g.u, 100.0f * (float)i, 1.0f);
    CHECK(near(run(&g, 10), CP(0.6f)), "newest keeps the first note: %g", g.l[9]);
    drop(&g);

    /* steal glide: the stolen held voice slides (new on before old off) */
    g = make(2);
    if (!g.u) return;
    setp(&g, BK_POLY_STEAL_GLIDE, 1.0f);
    g.cls->note_on(g.u, 100.0f, 1.0f);
    g.cls->note_on(g.u, 200.0f, 1.0f);
    g_nlog = 0;
    g.cls->note_on(g.u, 300.0f, 1.0f);
    CHECK(g_nlog == 2 && g_log[0].op == '+' && g_log[0].f == 300.0f && g_log[1].op == '-' &&
          g_log[1].f == 100.0f && g_log[0].who == g_log[1].who, "steal glide is a legato move");
    CHECK(near(run(&g, 10), CP(0.5f)), "steal glide sounds the new note");
    setp(&g, BK_POLY_STEAL_GLIDE, 0.0f);
    g_nlog = 0;
    g.cls->note_on(g.u, 400.0f, 1.0f);
    CHECK(g_nlog == 2 && g_log[0].op == '-' && g_log[1].op == '+', "plain steal retriggers");
    drop(&g);
}

static void test_live_voice_count(void) {
    rig g = make(6);
    if (!g.u) return;
    setp(&g, BK_POLY_STEAL, BK_POLY_STEAL_HIGHEST);
    for (int i = 1; i <= 4; i++) g.cls->note_on(g.u, 100.0f * (float)i, 1.0f);
    CHECK(near(run(&g, 10), CP(1.0f)), "four notes");
    setp(&g, BK_POLY_VOICES, 2);
    CHECK(near(run(&g, 10), CP(1.0f)), "lowering lets the released notes ring");
    CHECK(near(run(&g, RELEASE_SAMPLES + 64), CP(0.3f)), "lowering released the two highest: %g", g.l[63]);
    g.cls->note_on(g.u, 500.0f, 1.0f);
    CHECK(near(run(&g, 10), CP(0.6f)), "at the limit a new note steals (highest: 200): %g", g.l[9]);
    setp(&g, BK_POLY_VOICES, 4);
    g.cls->note_on(g.u, 600.0f, 1.0f);
    g.cls->note_on(g.u, 700.0f, 1.0f);
    CHECK(near(run(&g, 10), CP(1.9f)) && bk_poly_voices_sounding(g.u) == 4,
          "raising frees voices without touching held notes: %g", g.l[9]);
    drop(&g);
}

void test_poly(void) {
    test_build();
    test_allocation();
    test_stealing();
    test_mono();
    test_unison();
    test_chords();
    test_pan_modes();
    test_signals();
    test_set_voices();
    test_no_active();
    test_creative_stealing();
    test_live_voice_count();
    test_real_voice();
}
