/*
 * Events and transport tests.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include "test.h"

#define SR 48000.0f

/* A probe voice: outputs 1 per held note (it counts them). */
typedef struct { float notes[8]; int n; } eprobe;
static bk_status ep_init(const bk_unit_class *c, void *u, float sr, void *m, size_t s) {
    (void)c; (void)sr; (void)m; (void)s; memset(u, 0, sizeof(eprobe)); return BK_OK;
}
static void ep_reset(void *u) { memset(u, 0, sizeof(eprobe)); }
static void ep_set(void *u, int i, float v) { (void)u; (void)i; (void)v; }
static float ep_get(const void *u, int i) { (void)u; (void)i; return 0.0f; }
static void ep_process(void *u, const float *const *in, float *const *out, int n) {
    (void)in;
    for (int i = 0; i < n; i++) out[0][i] = (float)((eprobe *)u)->n;
}
static void ep_on(void *u, float f, float v) {
    eprobe *p = (eprobe *)u;
    (void)v;
    for (int i = 0; i < p->n; i++) if (fabsf(p->notes[i] / f - 1.0f) < 1e-4f) return;
    if (p->n < 8) p->notes[p->n++] = f;
}
static void ep_off(void *u, float f) {
    eprobe *p = (eprobe *)u;
    for (int i = 0; i < p->n; i++)
        if (fabsf(p->notes[i] / f - 1.0f) < 1e-4f) { p->notes[i] = p->notes[--p->n]; return; }
}
static int ep_active(const void *u) { return ((const eprobe *)u)->n > 0; }
static const bk_param_info k_ep_params[1] = {
    { "x", "X", "", "Unused.", BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
};
static const bk_unit_class k_eprobe = {
    .id = "eprobe", .name = "Event Probe", .category = "voice", .description = "Test voice.",
    .num_inputs = 0, .num_outputs = 1, .num_params = 1, .params = k_ep_params,
    .state_size = sizeof(eprobe), .init = ep_init, .reset = ep_reset, .set_param = ep_set,
    .get_param = ep_get, .process = ep_process, .note_on = ep_on, .note_off = ep_off,
    .active = ep_active,
};

static bk_event on(int frame, float hz) { bk_event e = { frame, BK_EVENT_NOTE_ON, 0, 0, hz, 1.0f, 0.0f, 0.0f }; return e; }
static bk_event off(int frame, float hz) { bk_event e = { frame, BK_EVENT_NOTE_OFF, 0, 0, hz, 0.0f, 0.0f, 0.0f }; return e; }
static bk_event param(int frame, int p, float v) { bk_event e = { frame, BK_EVENT_PARAM, 0, p, v, 0.0f, 0.0f, 0.0f }; return e; }
static bk_event all_off(int frame) { bk_event e = { frame, BK_EVENT_ALL_NOTES_OFF, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f }; return e; }

static void test_sample_accuracy(void) {
    static float out[512];
    float *o[1] = { out };
    void *u = bk_unit_new(&k_eprobe, SR);
    bk_event ev[3] = { on(100, 440.0f), off(300, 440.0f), on(1000, 220.0f) };
    bk_unit_process_events(&k_eprobe, u, NULL, o, 512, ev, 3, NULL);
    CHECK(out[99] == 0.0f && out[100] == 1.0f && out[299] == 1.0f && out[300] == 0.0f,
          "notes land on their sample: %g %g %g %g", out[99], out[100], out[299], out[300]);
    CHECK(out[510] == 0.0f && out[511] == 1.0f, "a frame past the block is clamped to its last sample");
    bk_unit_free(u);

    /* params at a sample */
    static float in[256], g[256];
    for (int i = 0; i < 256; i++) in[i] = 1.0f;
    u = bk_unit_new(&bk_gain_class, SR);
    bk_event pe[2] = { param(64, BK_GAIN_GAIN, 0.5f), param(64, BK_GAIN_GAIN, 0.25f) };
    bk_unit_process_events(&bk_gain_class, u, (const float *const[]){ in }, (float *[]){ g }, 256, pe, 2, NULL);
    CHECK(g[63] == 1.0f && g[64] == 0.25f && g[255] == 0.25f, "param events in order at one frame");
    bk_unit_process_events(&bk_gain_class, u, (const float *const[]){ in }, (float *[]){ g }, 256, NULL, 0, NULL);
    CHECK(g[0] == 0.25f, "no events: plain processing");
    bk_unit_free(u);
}

static void test_containers(void) {
    static float l[512], r[512];
    /* poly: all notes off */
    const bk_unit_class *poly = bk_poly_build(&k_eprobe, 4, "eprobe_poly", "Probe Poly");
    void *u = bk_unit_new(poly, SR);
    bk_event ev[3] = { on(10, 440.0f), on(20, 550.0f), all_off(200) };
    bk_unit_process_events(poly, u, NULL, (float *[]){ l, r }, 512, ev, 3, NULL);
    CHECK(l[15] > 0.0f && l[25] > l[15] && l[199] > 0.0f && l[200] == 0.0f, "poly: notes then all off");
    bk_unit_free(u);

    /* patch: all notes off reaches a plain unit through its note_off */
    bk_patch_builder *b = bk_patch_builder_new("ep_patch", "Probe Patch");
    int n = bk_patch_add(b, &k_eprobe, "probe");
    bk_patch_connect(b, n, 0, BK_PATCH_IO, bk_patch_add_output(b, "out", "Out"));
    const bk_unit_class *patch = bk_patch_build(b);
    CHECK(patch && patch->event, "patch build");
    if (patch) {
        u = bk_unit_new(patch, SR);
        bk_event pv[4] = { on(0, 440.0f), on(5, 660.0f), off(50, 440.0f), all_off(100) };
        bk_unit_process_events(patch, u, NULL, (float *[]){ l }, 512, pv, 4, NULL);
        CHECK(l[10] == 2.0f && l[60] == 1.0f && l[100] == 0.0f, "patch: %g %g %g", l[10], l[60], l[100]);
        bk_unit_free(u);
    }

    /* mixer: events address source channels by strip */
    bk_mixer_builder *m = bk_mixer_builder_new("ev_mix", "Event Mix");
    int a = bk_mixer_add_source(m, "a", &k_eprobe, BK_MIXER_MASTER);
    int c = bk_mixer_add_source(m, "c", poly, BK_MIXER_MASTER);
    bk_mixer_set(m, a, BK_MIXER_PAN, -1.0f);
    bk_mixer_set(m, c, BK_MIXER_PAN, 1.0f);
    const bk_unit_class *mix = bk_mixer_build(m);
    CHECK(mix != NULL, "mixer: %s", mix ? "" : bk_mixer_error(m));
    if (mix) {
        u = bk_unit_new(mix, SR);
        bk_event me[5] = { on(10, 440.0f), on(20, 330.0f), on(20, 440.0f), param(0, 0, 0.0f), all_off(300) };
        me[0].target = (int16_t)a;
        me[1].target = (int16_t)c;
        me[2].target = (int16_t)c;
        me[3].param = bk_mixer_param_index(mix, BK_MIXER_MASTER, BK_MIXER_LEVEL);
        me[3].value = 0.0f;
        bk_unit_process_events(mix, u, NULL, (float *[]){ l, r }, 512, me, 5, NULL);
        CHECK(l[9] == 0.0f && fabsf(l[15] - 1.0f) < 1e-4f && r[15] == 0.0f, "strip a only: %g %g", l[15], r[15]);
        CHECK(r[25] > 0.5f && fabsf(l[25] - 1.0f) < 1e-4f, "strip c's poly: %g", r[25]);
        CHECK(l[300] == 0.0f && r[300] == 0.0f, "all notes off reaches every source");
        bk_unit_free(u);
        bk_mixer_class_free(mix);
    } else {
        bk_mixer_builder_free(m);
    }
    bk_patch_class_free(patch);
    bk_poly_class_free(poly);
}

static void test_transport(void) {
    bk_transport t = { 120.0, 0.0, 1, 4, 4, NULL };
    bk_transport_advance(&t, 24000, SR);
    CHECK(fabs(t.beat - 1.0) < 1e-12, "advance: half a second at 120 is one beat");
    t.playing = 0;
    bk_transport_advance(&t, 24000, SR);
    CHECK(fabs(t.beat - 1.0) < 1e-12, "stopped: no movement");

    /* a synced step sequencer follows the host's beat and tempo */
    static float out[4][480];
    float *o[4] = { out[0], out[1], out[2], out[3] };
    void *u = bk_unit_new(&bk_step_sequencer_class, SR);
    bk_step_sequencer_class.set_param(u, BK_STEP_SEQUENCER_SYNC, 10.0f);   /* a step per beat */
    t = (bk_transport){ 90.0, 2.5, 1, 4, 4, NULL };
    bk_unit_process_events(&bk_step_sequencer_class, u, NULL, o, 480, NULL, 0, &t);
    CHECK(bk_step_sequencer_current_step((bk_step_sequencer *)u) == 2, "step at beat 2.5: %d",
          bk_step_sequencer_current_step((bk_step_sequencer *)u));
    CHECK(bk_step_sequencer_class.get_param(u, BK_STEP_SEQUENCER_TEMPO) == 90.0f, "tempo followed");
    /* playing on, block by block, stays on the host's grid */
    for (int k = 0; k < 100; k++) {
        bk_transport_advance(&t, 480, SR);
        bk_unit_process_events(&bk_step_sequencer_class, u, NULL, o, 480, NULL, 0, &t);
    }
    double own = ((bk_step_sequencer *)u)->beat;
    bk_transport_advance(&t, 480, SR);
    CHECK(fabs(own - t.beat) < 1e-6, "own clock matches the host: %g vs %g", own, t.beat);
    /* stopped: tempo still followed, position left alone */
    t.playing = 0;
    t.tempo = 140.0;
    t.beat = 0.0;
    bk_unit_process_events(&bk_step_sequencer_class, u, NULL, o, 480, NULL, 0, &t);
    CHECK(bk_step_sequencer_class.get_param(u, BK_STEP_SEQUENCER_TEMPO) == 140.0f &&
          ((bk_step_sequencer *)u)->beat > 3.0, "stopped: tempo yes, position no");
    bk_unit_free(u);

    /* through a mixer: an insert and a source in a patch hear the transport */
    bk_mixer_builder *m = bk_mixer_builder_new("tx", "Transport Mix");
    int in = bk_mixer_add_input(m, "in", 1, BK_MIXER_MASTER);
    int md = bk_mixer_insert(m, in, &bk_mod_delay_class, "mod");
    int seq = bk_mixer_add_source(m, "seq", &bk_lfo_class, BK_MIXER_MASTER);
    const bk_unit_class *mix = bk_mixer_build(m);
    CHECK(mix && mix->transport, "mixer passes the transport");
    if (mix) {
        u = bk_unit_new(mix, SR);
        static float i0[256], l[256], r[256];
        t = (bk_transport){ 100.0, 7.25, 1, 4, 4, NULL };
        bk_unit_process_events(mix, u, (const float *const[]){ i0 }, (float *[]){ l, r }, 256, NULL, 0, &t);
        CHECK(bk_mod_delay_class.get_param(bk_mixer_insert_unit(mix, u, md, 0), BK_MOD_DELAY_TEMPO) == 100.0f,
              "insert follows the tempo");
        bk_lfo *lfo = (bk_lfo *)bk_mixer_source(mix, u, seq);
        CHECK(lfo->params[BK_LFO_TEMPO] == 100.0f && fabs(lfo->beat - 7.25) < 0.01, "source locked to the beat: %g",
              lfo->beat);
        bk_unit_free(u);
        bk_mixer_class_free(mix);
    } else {
        bk_mixer_builder_free(m);
    }
}

void test_events(void) {
    test_sample_accuracy();
    test_containers();
    test_transport();
}
