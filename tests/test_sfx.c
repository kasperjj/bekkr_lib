/*
 * Sound effect tests: placement, variation, limits, priorities,
 * cooldowns, musical tuning, and triggering through the engine.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include "test.h"

#define SR 48000.0f
#define SR_FRAMES 143360

/* A probe voice: 1.0 for 0.1 s after a note-on; remembers its pitch. */
typedef struct { float hz; int left; } probe;
static bk_status pv_init(const bk_unit_class *c, void *u, float sr, void *m, size_t s) {
    (void)c; (void)sr; (void)m; (void)s; memset(u, 0, sizeof(probe)); return BK_OK;
}
static void pv_reset(void *u) { memset(u, 0, sizeof(probe)); }
static void pv_set(void *u, int i, float v) { (void)u; (void)i; (void)v; }
static float pv_get(const void *u, int i) { (void)u; (void)i; return 0.0f; }
static void pv_process(void *u, const float *const *in, float *const *out, int n) {
    probe *p = (probe *)u;
    (void)in;
    for (int i = 0; i < n; i++) {
        out[0][i] = p->left > 0 ? 1.0f : 0.0f;
        if (p->left > 0) p->left--;
    }
}
static void pv_on(void *u, float hz, float v) { probe *p = (probe *)u; (void)v; p->hz = hz; p->left = 4800; }
static int pv_active(const void *u) { return ((const probe *)u)->left > 0; }
static const bk_param_info k_pv_params[1] = {
    { "x", "X", "", "Unused.", BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
};
static const bk_unit_class k_probe = {
    .id = "probe_voice", .name = "Probe Voice", .category = "voice", .description = "Test voice.",
    .num_inputs = 0, .num_outputs = 1, .num_params = 1, .params = k_pv_params,
    .state_size = sizeof(probe), .init = pv_init, .reset = pv_reset, .set_param = pv_set,
    .get_param = pv_get, .process = pv_process, .note_on = pv_on, .active = pv_active,
};

static const bk_unit_class *build(int voices) {
    bk_sfx_builder *b = bk_sfx_builder_new("test_sfx", "Test SFX", voices);
    bk_sfx_def d = BK_SFX_DEF_DEFAULT;
    d.voice = &k_probe;
    d.pitch_spread = 0.0f;
    d.level_spread = 0.0f;
    d.length = 0.0f;
    d.max_instances = 2;
    bk_sfx_add(b, "step", &d);            /* 0: spatial, priority 0 */
    d.spatial = 0;
    d.priority = 1;
    bk_sfx_add(b, "alarm", &d);           /* 1: centered, priority 1 */
    d.musical = 1;
    d.key = 61.0f;
    d.priority = 0;
    bk_sfx_add(b, "chime", &d);           /* 2: tuned to the chord */
    const bk_unit_class *c = bk_sfx_build(b);
    if (!c) bk_sfx_builder_free(b);
    return c;
}

static float L[4800], R[4800];

static void run(const bk_unit_class *c, void *u, int n) {
    c->process(u, NULL, (float *[]){ L, R }, n);
}

static void test_placement(void) {
    const bk_unit_class *c = build(8);
    CHECK(c && bk_sfx_effect(c, "alarm") == 1 && bk_sfx_effect(c, "nope") == -1, "built");
    if (!c) return;
    void *u = bk_unit_new(c, SR);
    bk_sfx_trigger(u, 0, 0.0f, 0.0f, 0.0f, 1.0f);
    run(c, u, 480);
    CHECK(fabsf(L[100] - 0.70710678f) < 1e-4f && fabsf(R[100] - L[100]) < 1e-6f, "at the listener: centered, full: %g %g",
          L[100], R[100]);
    c->reset(u);
    bk_sfx_trigger(u, 0, 30.0f, 0.0f, 0.0f, 1.0f);
    run(c, u, 4000);
    float pan = 30.0f / sqrtf(900.0f + 4.0f), a = (pan + 1.0f) * 0.78539816f;
    CHECK(fabsf(R[3999] - (2.0f / 30.0f) * sinf(a)) < 1e-3f && L[3999] < 0.05f * R[3999],
          "far right: 2/30 of the level, panned: %g %g", L[3999], R[3999]);
    CHECK(R[0] < 0.85f * R[3999], "far sounds are darker: the low-pass softens the onset (%g)", R[0] / R[3999]);
    c->reset(u);
    bk_sfx_trigger(u, 0, 0.0f, 70.0f, 0.0f, 1.0f);
    run(c, u, 480);
    CHECK(L[100] == 0.0f && bk_sfx_skipped(u) == 1, "past the max distance: not played");
    bk_unit_free(u);

    /* level params */
    u = bk_unit_new(c, SR);
    c->set_param(u, bk_sfx_level_param(c, 1), -6.0f);
    c->set_param(u, BK_SFX_LEVEL, -6.0f);
    bk_sfx_trigger(u, 1, 50.0f, 0.0f, 0.0f, 1.0f);   /* not spatial: position ignored */
    run(c, u, 480);
    CHECK(fabsf(L[100] - 0.70710678f * powf(10.0f, -12.0f / 20.0f)) < 1e-4f && fabsf(R[100] - L[100]) < 1e-6f,
          "effect and master levels; not spatial stays centered");
    bk_unit_free(u);
    bk_sfx_class_free(c);
}

static void test_limits(void) {
    const bk_unit_class *c = build(8);
    if (!c) return;
    void *u = bk_unit_new(c, SR);
    bk_sfx_trigger(u, 0, 0.0f, 0.0f, 0.0f, 1.0f);
    bk_sfx_trigger(u, 0, 0.0f, 0.0f, 0.0f, 1.0f);
    CHECK(bk_sfx_voices_sounding(u) == 1 && bk_sfx_skipped(u) == 1, "cooldown: the second is ignored");
    for (int i = 0; i < 3; i++) {
        run(c, u, 1600);   /* past the cooldown */
        bk_sfx_trigger(u, 0, 0.0f, 0.0f, 0.0f, 1.0f);
    }
    CHECK(bk_sfx_voices_sounding(u) == 2, "two instances at most: %d", bk_sfx_voices_sounding(u));
    /* the taken-over voice fades over 3 ms */
    c->reset(u);
    bk_sfx_trigger(u, 0, 0.0f, 0.0f, 0.0f, 1.0f);
    run(c, u, 1600);
    bk_sfx_trigger(u, 0, 0.0f, 0.0f, 0.0f, 1.0f);
    run(c, u, 1600);
    bk_sfx_trigger(u, 0, 0.0f, 0.0f, 0.0f, 1.0f);   /* takes over the first */
    run(c, u, 400);
    int smooth = 1;
    for (int i = 1; i < 144; i++) smooth &= L[i] <= L[i - 1] + 1e-6f && L[i - 1] - L[i] < 0.01f;
    CHECK(smooth && L[0] > 1.3f && fabsf(L[200] - 2.0f * 0.70710678f) < 1e-4f,
          "fades out, then the new one sounds: %g .. %g", L[0], L[200]);

    /* budget: 2 voices; a higher priority takes a lower one's place */
    c->reset(u);
    c->set_param(u, BK_SFX_VOICES, 2.0f);
    bk_sfx_trigger(u, 0, 0.0f, 0.0f, 0.0f, 1.0f);
    run(c, u, 1600);
    bk_sfx_trigger(u, 0, 0.0f, 0.0f, 0.0f, 1.0f);
    run(c, u, 16);
    bk_sfx_trigger(u, 1, 0.0f, 0.0f, 0.0f, 1.0f);
    CHECK(bk_sfx_voices_sounding(u) == 2, "budget held");
    run(c, u, 400);
    bk_sfx_trigger(u, 1, 0.0f, 0.0f, 0.0f, 1.0f);   /* cooldown passed: the other step yields */
    run(c, u, 400);
    int before = bk_sfx_skipped(u);
    bk_sfx_trigger(u, 0, 0.0f, 0.0f, 0.0f, 1.0f);   /* outranked by both alarms */
    CHECK(bk_sfx_skipped(u) == before + 1 && bk_sfx_voices_sounding(u) == 2, "outranked: not played");
    bk_unit_free(u);
    bk_sfx_class_free(c);
}

/* A pitch probe: outputs its frequency / 1000 while sounding. */
static void pp_process(void *u, const float *const *in, float *const *out, int n) {
    probe *p = (probe *)u;
    (void)in;
    for (int i = 0; i < n; i++) {
        out[0][i] = p->left > 0 ? p->hz / 1000.0f : 0.0f;
        if (p->left > 0) p->left--;
    }
}

static void test_musical(void) {
    bk_unit_class pitch_probe = k_probe;
    pitch_probe.id = "pitch_probe";
    pitch_probe.process = pp_process;
    bk_sfx_builder *b = bk_sfx_builder_new("tuned", "Tuned", 4);
    bk_sfx_def d = BK_SFX_DEF_DEFAULT;
    d.voice = &pitch_probe;
    d.pitch_spread = d.level_spread = d.cooldown = 0.0f;
    d.spatial = 0;
    d.musical = 1;
    d.key = 61.0f;
    bk_sfx_add(b, "chime", &d);
    const bk_unit_class *c = bk_sfx_build(b);
    CHECK(c != NULL, "built");
    if (!c) { bk_sfx_builder_free(b); return; }
    void *u = bk_unit_new(c, SR);
    const float k = 0.70710678f / 1000.0f;
    bk_sfx_trigger(u, 0, 0.0f, 0.0f, 0.0f, 1.0f);
    run(c, u, 64);
    CHECK(fabsf(L[10] - bk_note_to_hz(61.0f) * k) < 1e-5f, "no harmony: as asked (%g)", L[10] / k);
    c->reset(u);
    bk_harmony h = { 0, BK_SCALE_MAJOR, { 60, 64, 67 }, 3 };
    bk_transport t = { 120.0, 0.0, 1, 4, 4, &h };
    c->transport(u, &t);
    bk_sfx_trigger(u, 0, 0.0f, 0.0f, 5.0f, 1.0f);   /* 66: the nearest chord tone is G */
    run(c, u, 64);
    CHECK(fabsf(L[10] - bk_note_to_hz(67.0f) * k) < 1e-5f, "tuned to the chord: %g Hz", L[10] / k);
    c->reset(u);
    h = (bk_harmony){ 2, BK_SCALE_DORIAN, { 0 }, 0 };   /* only a key: D dorian */
    c->transport(u, &t);
    bk_sfx_trigger(u, 0, 0.0f, 0.0f, 2.0f, 1.0f);   /* 63 (D#): E or D; the lower wins a tie */
    run(c, u, 64);
    CHECK(fabsf(L[10] - bk_note_to_hz(62.0f) * k) < 1e-5f, "tuned to the scale: %g Hz", L[10] / k);
    bk_unit_free(u);
    bk_sfx_class_free(c);
}

static void test_engine_sfx(void) {
    const bk_unit_class *c = build(8);
    if (!c) return;
    bk_mixer_builder *m = bk_mixer_builder_new("game", "Game");
    int fx = bk_mixer_add_source(m, "sfx", c, BK_MIXER_MASTER);
    const bk_unit_class *mix = bk_mixer_build(m);
    CHECK(mix != NULL, "mixer with effects");
    if (!mix) { bk_mixer_builder_free(m); bk_sfx_class_free(c); return; }
    bk_engine *e = bk_engine_new(mix, SR);
    bk_engine_play(e, 1);
    static float ol[24000 * 2], orr[24000 * 2];
    bk_engine_process(e, NULL, (float *[]){ ol, orr }, 1000);
    bk_engine_sfx(e, fx, 1, 0.0f, 0.0f, 0.0f, 1.0f, BK_NEXT_BEAT);
    bk_engine_process(e, NULL, (float *[]){ ol, orr }, 30000);
    int onset = -1;
    for (int i = 0; i < 30000 && onset < 0; i++) if (ol[i] != 0.0f) onset = i;
    CHECK(onset + 1000 == 24000, "an effect on the next beat: frame %d", onset + 1000);
    bk_engine_free(e);
    bk_mixer_class_free(mix);
    bk_sfx_class_free(c);
}

/* zero crossings per second in [a, b) */
static float crossings(const float *x, int a, int b) {
    int n = 0;
    for (int i = a + 1; i < b; i++) n += (x[i - 1] < 0.0f) != (x[i] < 0.0f);
    return (float)n * SR / (float)(b - a) / 2.0f;
}

static void test_recipes(void) {
    static float buf[SR_FRAMES];
    for (int r = 0; r < BK_SFX_NUM_RECIPES; r++) {
        const bk_unit_class *v = bk_sfx_recipe_build((bk_sfx_recipe)r);
        const char *name = bk_sfx_recipe_name((bk_sfx_recipe)r);
        CHECK(v != NULL, "recipe %s builds", name);
        if (!v) continue;
        bk_test_unit_class(v);
        bk_sfx_def d = bk_sfx_recipe_def((bk_sfx_recipe)r, v);
        void *u = bk_unit_new(v, SR);
        v->note_on(u, bk_note_to_hz(d.key), 1.0f);
        int done = -1;
        float peak = 0.0f;
        for (int pos = 0; pos < SR_FRAMES; pos += 256) {
            v->process(u, NULL, (float *[]){ buf + pos }, 256);
            if (done < 0 && v->active && !v->active(u)) done = pos;
        }
        for (int i = 0; i < SR_FRAMES; i++) peak = fmaxf(peak, fabsf(buf[i]));
        CHECK(peak > 0.1f && peak < 2.5f, "%s: sounds (peak %g)", name, peak);
        CHECK(done > 0 && done < (int)(2.5f * SR), "%s: done on its own (%d)", name, done);
        if (r == BK_SFX_LASER) {
            float a = crossings(buf, 0, 2400), b = crossings(buf, 7200, 9600);
            CHECK(a > 1.5f * b, "laser falls: %g Hz then %g Hz", a, b);
        }
        if (r == BK_SFX_JUMP) {
            float a = crossings(buf, 0, 2400), b = crossings(buf, 7200, 9600);
            CHECK(b > 1.5f * a, "jump rises: %g Hz then %g Hz", a, b);
        }
        if (r == BK_SFX_COIN) {
            float a = crossings(buf, 200, 2600), b = crossings(buf, 4000, 6400);
            CHECK(fabsf(b / a - 1.3348f) < 0.03f, "coin: a fourth up after 65 ms (%g)", b / a);
        }
        bk_unit_free(u);
        bk_sfx_recipe_free(v);
    }
    CHECK(bk_sfx_recipe_build(BK_SFX_NUM_RECIPES) == NULL && bk_sfx_recipe_name(BK_SFX_NUM_RECIPES) == NULL,
          "unknown recipe");
}

static void test_harmony(void) {
    bk_sequence *s = bk_sequence_new(8.0);
    CHECK(bk_sequence_harmony_at(s, 0.0) == NULL, "no markers");
    int degrees[2] = { 0, 4 };   /* I then V in C major, 4 beats each */
    bk_seq_place pl = { 0.0, 8.0, 4.0, 1.0, 0.8f, 0 };
    bk_seq_progression(s, 0, BK_SCALE_MAJOR, degrees, 2, 3, 4, BK_VOICING_CLOSE, 0, &pl);
    CHECK(bk_sequence_num_harmonies(s) == 2, "a marker per chord: %d", bk_sequence_num_harmonies(s));
    const bk_harmony *h = bk_sequence_harmony_at(s, 5.0);
    CHECK(h && h->chord_size == 3 && h->chord[0] % 12 == 7 && h->chord[1] % 12 == 11 && h->chord[2] % 12 == 2,
          "beat 5: G major");
    h = bk_sequence_harmony_at(s, 3.99);
    CHECK(h && h->chord[0] % 12 == 0 && h->chord[1] % 12 == 4, "beat 3.99: C major");
    bk_harmony d = { 2, BK_SCALE_DORIAN, { 62, 65, 69 }, 3 };
    bk_sequence_add_harmony(s, 4.0, &d);
    CHECK(bk_sequence_num_harmonies(s) == 2 && bk_sequence_harmony_at(s, 4.0)->key == 2, "same beat replaces");
    bk_sequence *c = bk_sequence_clone(s);
    bk_sequence *m = bk_sequence_new(16.0);
    bk_sequence_merge(m, c, 8.0);
    CHECK(bk_sequence_num_harmonies(c) == 2 && bk_sequence_num_harmonies(m) == 2 &&
          bk_sequence_harmony_at(m, 12.5)->key == 2 && bk_sequence_harmony_at(m, 2.0)->key == 2,
          "clone and merge carry markers; before the first, the last (a loop)");
    bk_sequence_free(c);
    bk_sequence_free(m);

    /* the engine reports it and passes it to units */
    bk_engine *e = bk_engine_new(&k_probe, SR);
    int pl0 = bk_engine_add_player(e);
    static float o[4800];
    bk_music_time t;
    bk_engine_process(e, NULL, (float *[]){ o }, 256);
    bk_engine_time(e, &t);
    CHECK(!t.has_harmony, "nothing yet");
    bk_harmony man = { 9, BK_SCALE_MINOR, { 0 }, 0 };
    bk_engine_harmony(e, &man);
    bk_engine_process(e, NULL, (float *[]){ o }, 256);
    bk_engine_time(e, &t);
    CHECK(t.has_harmony && t.harmony.key == 9 && t.harmony.chord_size == 0, "manual harmony");
    bk_engine_queue(e, pl0, s, BK_NOW);
    bk_engine_play(e, 1);
    for (int i = 0; i < 10; i++) bk_engine_process(e, NULL, (float *[]){ o }, 4800);   /* 1 s: beat 2 */
    bk_engine_time(e, &t);
    CHECK(t.has_harmony && t.harmony.key == 0 && t.harmony.chord[0] % 12 == 0, "from the sequence: C");
    for (int i = 0; i < 12; i++) bk_engine_process(e, NULL, (float *[]){ o }, 4800);   /* beat 4.4 */
    bk_engine_time(e, &t);
    CHECK(t.has_harmony && t.harmony.key == 2, "follows the markers: D dorian");
    bk_engine_harmony_player(e, -1);
    bk_engine_process(e, NULL, (float *[]){ o }, 256);
    bk_engine_time(e, &t);
    CHECK(t.has_harmony && t.harmony.key == 9, "back to the manual one");
    bk_engine_harmony(e, NULL);
    bk_engine_process(e, NULL, (float *[]){ o }, 256);
    bk_engine_time(e, &t);
    CHECK(!t.has_harmony, "cleared");
    bk_engine_free(e);
}

void test_sfx(void) {
    test_harmony();
    test_recipes();
    const bk_unit_class *c = build(8);
    if (c) bk_test_unit_class(c);
    bk_sfx_class_free(c);
    test_placement();
    test_limits();
    test_musical();
    test_engine_sfx();
}
