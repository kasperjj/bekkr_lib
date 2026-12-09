/*
 * Channel strip and mixer tests.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include "test.h"

#define SR 48000.0f
#define RT 0.70710678f

static int near(float a, float b) { return fabsf(a - b) < 1e-4f; }

/* ── Channel strip ────────────────────────────────────────────────── */

static void ch_run(bk_channel *c, float l, float r, float out[4], int n) {
    static float il[4800], ir[4800], o[4][4800];
    for (int i = 0; i < n; i++) { il[i] = l; ir[i] = r; }
    bk_channel_process(c, il, ir, o[0], o[1], o[2], o[3], n);
    for (int k = 0; k < 4; k++) out[k] = o[k][n - 1];
}

static void test_channel(void) {
    bk_channel c;
    float o[4];
    CHECK(bk_channel_init(&c, SR) == BK_OK, "init");
    bk_channel_set_param(&c, BK_CHANNEL_SOURCE, BK_CHANNEL_MONO);
    bk_channel_reset(&c);
    ch_run(&c, 1.0f, 9.0f, o, 10);
    CHECK(near(o[0], RT) && near(o[1], RT), "mono centre: -3 dB per side");
    bk_channel_set_param(&c, BK_CHANNEL_PAN, -1.0f);
    ch_run(&c, 1.0f, 9.0f, o, 4800);
    CHECK(near(o[0], 1.0f) && near(o[1], 0.0f), "mono hard left");

    bk_channel_set_param(&c, BK_CHANNEL_SOURCE, BK_CHANNEL_STEREO);
    bk_channel_set_param(&c, BK_CHANNEL_PAN, 0.5f);
    ch_run(&c, 1.0f, 1.0f, o, 4800);
    CHECK(near(o[0], 0.5f) && near(o[1], 1.0f), "stereo balance");
    bk_channel_set_param(&c, BK_CHANNEL_PAN, 0.0f);

    bk_channel_set_param(&c, BK_CHANNEL_LEVEL, -6.0206f);
    ch_run(&c, 1.0f, 1.0f, o, 4800);
    CHECK(near(o[0], 0.5f) && near(o[2], 1.0f), "fader moves post, not pre: %g %g", o[0], o[2]);
    bk_channel_set_param(&c, BK_CHANNEL_TRIM, 6.0206f);
    bk_channel_set_param(&c, BK_CHANNEL_POLARITY, 1.0f);
    ch_run(&c, 1.0f, 1.0f, o, 4800);
    CHECK(near(o[0], -1.0f) && near(o[2], -2.0f), "trim and polarity before the fader");
    bk_channel_set_param(&c, BK_CHANNEL_TRIM, 0.0f);
    bk_channel_set_param(&c, BK_CHANNEL_POLARITY, 0.0f);
    bk_channel_set_param(&c, BK_CHANNEL_LEVEL, 0.0f);
    ch_run(&c, 1.0f, 1.0f, o, 4800);

    /* mute fades out, never steps */
    static float il[4800], ir[4800], ol[4800], orr[4800];
    for (int i = 0; i < 4800; i++) il[i] = ir[i] = 1.0f;
    bk_channel_set_param(&c, BK_CHANNEL_MUTE, 1.0f);
    bk_channel_process(&c, il, ir, ol, orr, NULL, NULL, 4800);
    float step = 1.0f - ol[0];
    for (int i = 1; i < 4800; i++) step = fmaxf(step, ol[i - 1] - ol[i]);
    CHECK(step < 0.01f && ol[4799] == 0.0f, "mute is smoothed: step %g, end %g", step, ol[4799]);
    bk_channel_set_param(&c, BK_CHANNEL_MUTE, 0.0f);
    bk_channel_set_param(&c, BK_CHANNEL_SOLO_MUTE, 1.0f);
    ch_run(&c, 1.0f, 1.0f, o, 4800);
    CHECK(o[0] == 0.0f && o[2] == 0.0f, "solo mute silences pre and post");
    bk_channel_set_param(&c, BK_CHANNEL_SOLO_MUTE, 0.0f);
    bk_channel_set_param(&c, BK_CHANNEL_LEVEL, -80.0f);
    ch_run(&c, 1.0f, 1.0f, o, 4800);
    CHECK(o[0] == 0.0f && near(o[2], 1.0f), "fader bottom is silence");
}

/* ── Mixer ────────────────────────────────────────────────────────── */

typedef struct { int a, b, drums, verb, cls_ok; } layout;

/* a: mono input → drums bus → master
 * b: stereo input → master, pre-fader send to verb at -6 dB
 * a sends post-fader to verb at 0 dB
 * verb: a gain insert at 0.5 (mono on a stereo bus: a pair) → master */
static const bk_unit_class *build_test_mixer(layout *L) {
    bk_mixer_builder *m = bk_mixer_builder_new("test_mix", "Test Mix");
    L->drums = bk_mixer_add_bus(m, "drums", BK_MIXER_MASTER);
    L->verb = bk_mixer_add_bus(m, "verb", BK_MIXER_MASTER);
    L->a = bk_mixer_add_input(m, "a", 1, L->drums);
    L->b = bk_mixer_add_input(m, "b", 2, BK_MIXER_MASTER);
    int g = bk_mixer_insert(m, L->verb, &bk_gain_class, "gain");
    bk_mixer_insert_set(m, g, BK_GAIN_GAIN, 0.5f);
    bk_mixer_expose_insert(m, g, BK_GAIN_GAIN);
    bk_mixer_send(m, L->a, L->verb, 0.0f, 0);
    bk_mixer_send(m, L->b, L->verb, -6.0206f, 1);
    CHECK(bk_mixer_send(m, L->verb, L->drums, -6.0f, 0) == BK_OK, "bus to bus send");
    const bk_unit_class *cls = bk_mixer_build(m);
    CHECK(cls != NULL, "mixer build: %s", cls ? "" : bk_mixer_error(m));
    if (!cls) bk_mixer_builder_free(m);
    return cls;
}

static void mix_run(const bk_unit_class *cls, void *u, float a, float bl, float br, float out[2], int n) {
    static float i0[4800], i1[4800], i2[4800], o0[4800], o1[4800];
    for (int i = 0; i < n; i++) { i0[i] = a; i1[i] = bl; i2[i] = br; }
    cls->process(u, (const float *const[]){ i0, i1, i2 }, (float *[]){ o0, o1 }, n);
    out[0] = o0[n - 1];
    out[1] = o1[n - 1];
}

static int find_param(const bk_unit_class *cls, const char *id) {
    for (int i = 0; i < cls->num_params; i++)
        if (strcmp(cls->params[i].id, id) == 0) return i;
    return -1;
}

static void test_mixer_routing(void) {
    layout L;
    const bk_unit_class *cls = build_test_mixer(&L);
    if (!cls) return;
    CHECK(cls->num_inputs == 3 && cls->num_outputs == 2, "ports: %d in %d out", cls->num_inputs, cls->num_outputs);
    CHECK(cls->note_on == NULL, "mixer takes no notes");
    CHECK(find_param(cls, "a.level") >= 0 && find_param(cls, "b.send.verb") >= 0 &&
          find_param(cls, "verb.gain.gain") >= 0 && find_param(cls, "drums.solo") >= 0 &&
          find_param(cls, "master.solo") < 0 && find_param(cls, "a.solo_mute") < 0,
          "param ids");
    CHECK(bk_mixer_send_param_index(cls, L.b, L.verb) == find_param(cls, "b.send.verb"), "send index");
    void *u = bk_unit_new(cls, SR);
    float o[2];

    /* verb is fed by a (0.707), b pre (0.5 × 0.2 / 0.4), and returns
     * via 0.5 gain; verb also sends to drums at -6 dB (0.501), which ends
     * in master too. */
    const float g6 = powf(10.0f, -6.0f / 20.0f);
    float vl = 0.5f * (RT + 0.5f * 0.2f), vr = 0.5f * (RT + 0.5f * 0.4f);
    mix_run(cls, u, 1.0f, 0.2f, 0.4f, o, 64);
    float want_l = RT + 0.2f + vl + g6 * vl, want_r = RT + 0.4f + vr + g6 * vr;
    CHECK(near(o[0], want_l) && near(o[1], want_r), "mix: %g %g, want %g %g", o[0], o[1], want_l, want_r);

    /* b's fader down: its pre-fader send still feeds verb */
    cls->set_param(u, bk_mixer_param_index(cls, L.b, BK_MIXER_LEVEL), -80.0f);
    mix_run(cls, u, 1.0f, 0.2f, 0.4f, o, 4800);
    CHECK(near(o[0], want_l - 0.2f) && near(o[1], want_r - 0.4f), "pre-fader send ignores the fader");
    cls->set_param(u, bk_mixer_param_index(cls, L.b, BK_MIXER_LEVEL), 0.0f);

    /* the exposed insert param drives both halves of the pair */
    cls->set_param(u, find_param(cls, "verb.gain.gain"), 0.0f);
    mix_run(cls, u, 1.0f, 0.2f, 0.4f, o, 4800);
    CHECK(near(o[0], RT + 0.2f) && near(o[1], RT + 0.4f), "insert param on both sides");
    cls->set_param(u, find_param(cls, "verb.gain.gain"), 0.5f);

    /* solo b: a falls silent (and stops feeding verb); verb keeps
     * returning b's send */
    int solo_b = bk_mixer_param_index(cls, L.b, BK_MIXER_SOLO);
    cls->set_param(u, solo_b, 1.0f);
    mix_run(cls, u, 1.0f, 0.2f, 0.4f, o, 4800);
    float sl = 0.5f * 0.5f * 0.2f, sr_ = 0.5f * 0.5f * 0.4f;
    CHECK(near(o[0], 0.2f + sl * (1.0f + g6)) && near(o[1], 0.4f + sr_ * (1.0f + g6)),
          "solo a channel: %g %g", o[0], o[1]);
    CHECK(cls->get_param(u, solo_b) == 1.0f, "solo value kept");
    cls->set_param(u, solo_b, 0.0f);

    /* solo the drums bus: a (inside it) plays, b does not */
    cls->set_param(u, bk_mixer_param_index(cls, L.drums, BK_MIXER_SOLO), 1.0f);
    mix_run(cls, u, 1.0f, 0.2f, 0.4f, o, 4800);
    float al = RT + 0.5f * RT * (1.0f + g6);
    CHECK(near(o[0], al) && near(o[1], al), "solo a bus: %g %g", o[0], o[1]);
    cls->set_param(u, bk_mixer_param_index(cls, L.drums, BK_MIXER_SOLO), 0.0f);
    mix_run(cls, u, 1.0f, 0.2f, 0.4f, o, 4800);
    CHECK(near(o[0], want_l), "solo off restores the mix");

    /* master fader */
    cls->set_param(u, bk_mixer_param_index(cls, BK_MIXER_MASTER, BK_MIXER_LEVEL), -6.0206f);
    mix_run(cls, u, 1.0f, 0.2f, 0.4f, o, 4800);
    CHECK(near(o[0], 0.5f * want_l), "master fader");
    bk_unit_free(u);

    bk_test_unit_class(cls);
    bk_mixer_class_free(cls);
}

static void test_mixer_sources(void) {
    bk_mixer_builder *m = bk_mixer_builder_new("src_mix", "Source Mix");
    int keys = bk_mixer_add_source(m, "keys", &bk_morph_osc_class, BK_MIXER_MASTER);
    int pad = bk_mixer_add_source(m, "pad", &bk_morph_osc_class, BK_MIXER_MASTER);
    bk_mixer_source_set(m, keys, BK_MORPH_OSC_SHAPE, 0.0f);
    bk_mixer_expose_source(m, keys, BK_MORPH_OSC_SHAPE);
    bk_mixer_set(m, pad, BK_MIXER_MUTE, 1.0f);
    bk_mixer_insert(m, BK_MIXER_MASTER, &bk_glue_compressor_class, "glue");
    const bk_unit_class *cls = bk_mixer_build(m);
    CHECK(cls != NULL, "source mixer: %s", cls ? "" : bk_mixer_error(m));
    if (!cls) { bk_mixer_builder_free(m); return; }
    CHECK(cls->num_inputs == 0, "no inputs");
    int shape = find_param(cls, "keys.source.shape");
    CHECK(shape >= 0 && cls->params[shape].def == 0.0f, "exposed source param");
    void *u = bk_unit_new(cls, SR);
    const bk_unit_class *kc = bk_mixer_source_class(cls, keys);
    void *k = bk_mixer_source(cls, u, keys);
    CHECK(kc == &bk_morph_osc_class && k != NULL, "source access");
    CHECK(bk_mixer_source(cls, u, BK_MIXER_MASTER) == NULL, "no source on a bus");
    static float l[4800], r[4800];
    kc->note_on(k, 440.0f, 1.0f);
    bk_morph_osc_class.note_on(bk_mixer_source(cls, u, pad), 220.0f, 1.0f);
    cls->process(u, NULL, (float *[]){ l, r }, 4800);
    float peak = 0.0f;
    for (int i = 2400; i < 4800; i++) peak = fmaxf(peak, fabsf(l[i]));
    CHECK(peak > 0.3f && peak < 1.0f, "a played source is heard: %g", peak);
    bk_unit_free(u);
    bk_test_unit_class(cls);
    bk_mixer_class_free(cls);
}

static void test_mixer_errors(void) {
    bk_mixer_builder *m = bk_mixer_builder_new("e", "E");
    int a = bk_mixer_add_bus(m, "a", BK_MIXER_MASTER);
    int bb = bk_mixer_add_bus(m, "b", a);
    CHECK(bk_mixer_send(m, a, bb, 0.0f, 0) == BK_ERR_ARGUMENT, "send into a child loops");
    bk_mixer_builder_free(m);

    m = bk_mixer_builder_new("e", "E");
    a = bk_mixer_add_bus(m, "a", BK_MIXER_MASTER);
    bb = bk_mixer_add_bus(m, "b", BK_MIXER_MASTER);
    CHECK(bk_mixer_send(m, a, bb, 0.0f, 0) == BK_OK, "a to b");
    CHECK(bk_mixer_send(m, bb, a, 0.0f, 0) == BK_ERR_ARGUMENT, "b back to a loops");
    CHECK(bk_mixer_build(m) == NULL && bk_mixer_error(m)[0], "failed builder does not build");
    bk_mixer_builder_free(m);

    m = bk_mixer_builder_new("e", "E");
    CHECK(bk_mixer_add_bus(m, "x.y", BK_MIXER_MASTER) < 0, "dots rejected");
    bk_mixer_builder_free(m);
    m = bk_mixer_builder_new("e", "E");
    bk_mixer_add_bus(m, "x", BK_MIXER_MASTER);
    CHECK(bk_mixer_add_bus(m, "x", BK_MIXER_MASTER) < 0, "duplicate rejected");
    bk_mixer_builder_free(m);
    m = bk_mixer_builder_new("e", "E");
    int in = bk_mixer_add_input(m, "in", 1, BK_MIXER_MASTER);
    CHECK(bk_mixer_add_input(m, "in2", 1, in) < 0, "channels do not take members");
    bk_mixer_builder_free(m);
    m = bk_mixer_builder_new("e", "E");
    CHECK(bk_mixer_insert(m, BK_MIXER_MASTER, &bk_morph_osc_class, "osc") < 0, "a generator is no insert");
    bk_mixer_builder_free(m);
    bk_mixer_class_free(&bk_gain_class);   /* ignored */
}

void test_mixer(void) {
    test_channel();
    test_mixer_routing();
    test_mixer_sources();
    test_mixer_errors();
}
