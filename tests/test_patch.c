/*
 * Tests for bk_patch: the built class meets the unit contract, and a
 * patch computes exactly what the same units wired by hand compute.
 */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "test.h"
#include "bekkr/bekkr.h"

#define SR 48000.0f

/* Oscillator → ladder → VCA, with an ADSR on the cutoff and another on
 * the VCA, cutoff exposed. */
static const bk_unit_class *build_acid(void) {
    bk_patch_builder *b = bk_patch_builder_new("acid", "Acid Voice");
    int osc  = bk_patch_add(b, &bk_saw_stack_class, "osc");
    int fenv = bk_patch_add(b, &bk_env_adsr_class, "filter_env");
    int aenv = bk_patch_add(b, &bk_env_adsr_class, "amp_env");
    int filt = bk_patch_add(b, &bk_ladder_class, "filter");
    int vca  = bk_patch_add(b, &bk_vca_class, "vca");
    int out  = bk_patch_add_output(b, "out", "Out");
    bk_patch_describe(b, "voice", "Saw stack through an enveloped ladder filter.");
    bk_patch_set(b, fenv, BK_ENV_ADSR_ATTACK, 0.002f);
    bk_patch_set(b, fenv, BK_ENV_ADSR_DECAY, 0.15f);
    bk_patch_set(b, fenv, BK_ENV_ADSR_SUSTAIN, 0.0f);
    bk_patch_set(b, aenv, BK_ENV_ADSR_ATTACK, 0.002f);
    bk_patch_set(b, aenv, BK_ENV_ADSR_RELEASE, 0.2f);
    bk_patch_set(b, filt, BK_LADDER_CUTOFF, 200.0f);
    bk_patch_set(b, vca, BK_VCA_GAIN, 0.0f);
    bk_patch_connect(b, osc, 0, filt, 0);
    bk_patch_connect(b, filt, 0, vca, 0);
    bk_patch_connect(b, vca, 0, BK_PATCH_IO, out);
    bk_patch_modulate(b, fenv, 0, filt, BK_LADDER_CUTOFF, 0.5f);
    bk_patch_modulate(b, aenv, 0, vca, BK_VCA_GAIN, 1.0f);
    int e = bk_patch_expose(b, "cutoff", "Cutoff", filt, BK_LADDER_CUTOFF);
    CHECK(e == 0, "expose index %d", e);
    const bk_unit_class *cls = bk_patch_build(b);
    CHECK(cls != NULL, "acid build: %s", cls ? "" : bk_patch_error(b));
    if (!cls) bk_patch_builder_free(b);
    return cls;
}

/* Mean |first difference| relative to mean |x|: a brightness proxy. */
static double brightness(const float *x, int n) {
    double d = 0.0, a = 1e-12;
    for (int i = 1; i < n; i++) { d += fabs(x[i] - x[i - 1]); a += fabs(x[i]); }
    return d / a;
}

static void test_acid(void) {
    const bk_unit_class *cls = build_acid();
    if (!cls) return;
    CHECK(strcmp(cls->id, "acid") == 0 && cls->num_params == 1 && cls->num_outputs == 1 &&
          cls->num_inputs == 0, "acid shape");
    CHECK(strcmp(cls->params[0].unit, "Hz") == 0 && cls->params[0].def == 200.0f,
          "exposed param mirrors target");
    CHECK(cls->note_on && cls->note_off && cls->active, "acid hooks");
    bk_test_unit_class(cls);

    void *v = bk_unit_new(cls, SR);
    CHECK(v != NULL, "acid instance");
    if (!v) { bk_patch_class_free(cls); return; }
    int n = (int)SR;
    float *buf = (float *)calloc((size_t)n, sizeof(float));
    float *outs[1] = { buf };
    cls->process(v, NULL, outs, 4800);
    float silent = 0.0f;
    for (int i = 0; i < 4800; i++) silent = fmaxf(silent, fabsf(buf[i]));
    CHECK(silent < 1e-3f, "acid silent before note: %g", silent);
    CHECK(!cls->active(v), "acid idle before note");

    cls->note_on(v, bk_note_to_hz(45.0f), 1.0f);
    cls->process(v, NULL, outs, n / 2);
    CHECK(cls->active(v), "acid active while held");
    float peak = 0.0f;
    for (int i = 0; i < n / 2; i++) peak = fmaxf(peak, fabsf(buf[i]));
    CHECK(peak > 0.05f, "acid sounds: %g", peak);
    double early = brightness(buf + 480, 2400);        /* 10..60 ms */
    double late = brightness(buf + 19200, 4800);       /* 400..500 ms */
    CHECK(early > 2.0 * late, "filter envelope closes: %g vs %g", early, late);

    /* Opening the exposed cutoff brightens the held note. */
    cls->set_param(v, 0, 3000.0f);
    CHECK(cls->get_param(v, 0) == 3000.0f, "exposed get");
    cls->process(v, NULL, outs, 4800);
    double opened = brightness(buf + 2400, 2400);
    CHECK(opened > 1.5 * late, "exposed cutoff: %g vs %g", opened, late);

    cls->note_off(v, bk_note_to_hz(45.0f));
    for (int s = 0; s < 3; s++) cls->process(v, NULL, outs, n);
    CHECK(!cls->active(v), "acid idle after release");
    bk_unit_free(v);
    free(buf);
    bk_patch_class_free(cls);
}

/* A one-node patch equals the node itself, sample for sample. */
static void test_identity(void) {
    bk_patch_builder *b = bk_patch_builder_new("solo", "Solo");
    int o = bk_patch_add(b, &bk_osc_class, "osc");
    bk_patch_set(b, o, BK_OSC_WAVEFORM, BK_OSC_SAW);
    bk_patch_connect(b, o, 0, BK_PATCH_IO, bk_patch_add_output(b, "out", "Out"));
    const bk_unit_class *cls = bk_patch_build(b);
    CHECK(cls != NULL, "solo build");
    if (!cls) { bk_patch_builder_free(b); return; }

    enum { N = 4096 };
    static float a[N], r[N];
    void *p = bk_unit_new(cls, SR);
    bk_osc ref;
    bk_osc_init(&ref, SR);
    bk_osc_set_param(&ref, BK_OSC_WAVEFORM, BK_OSC_SAW);
    cls->note_on(p, 330.0f, 1.0f);
    bk_osc_class.note_on(&ref, 330.0f, 1.0f);
    float *pa[1] = { a };
    cls->process(p, NULL, pa, N);
    for (int i = 0; i < N; i++) r[i] = bk_osc_tick(&ref);
    CHECK(memcmp(a, r, sizeof(a)) == 0, "one-node patch equals the unit");
    bk_unit_free(p);
    bk_patch_class_free(cls);
}

/* Audio-rate modulation matches doing it by hand with bk_param_modulate. */
static void test_modulation(void) {
    const float depth = 0.3f, base = 500.0f;
    bk_patch_builder *b = bk_patch_builder_new("vib", "Vibrato");
    int l = bk_patch_add(b, &bk_lfo_class, "lfo");
    int o = bk_patch_add(b, &bk_osc_class, "osc");
    bk_patch_set(b, l, BK_LFO_RATE, 37.0f);
    bk_patch_set(b, o, BK_OSC_FREQUENCY, base);
    bk_patch_route_notes(b, o, 0);
    bk_patch_route_notes(b, l, 0);
    bk_patch_modulate(b, l, 0, o, BK_OSC_FREQUENCY, depth);
    bk_patch_connect(b, o, 0, BK_PATCH_IO, bk_patch_add_output(b, "out", "Out"));
    int lo = bk_patch_add_port(b, 1, &(bk_port_info){ "lfo", "LFO", "", "The LFO.",
                                                      BK_PORT_CONTROL, -1.0f, 1.0f });
    bk_patch_connect(b, l, 0, BK_PATCH_IO, lo);
    const bk_unit_class *cls = bk_patch_build(b);
    CHECK(cls != NULL, "vib build");
    if (!cls) { bk_patch_builder_free(b); return; }
    CHECK(cls->note_on == NULL, "no note routing when disabled");
    CHECK(bk_unit_output(cls, 1)->kind == BK_PORT_CONTROL, "declared control output");

    enum { N = 4096 };
    static float a[N], ctl[N], r[N];
    void *p = bk_unit_new(cls, SR);
    float *pa[2] = { a, ctl };
    cls->process(p, NULL, pa, N);

    void *rl = bk_unit_new(&bk_lfo_class, SR);
    void *ro = bk_unit_new(&bk_osc_class, SR);
    bk_lfo_class.set_param(rl, BK_LFO_RATE, 37.0f);
    bk_osc_class.set_param(ro, BK_OSC_FREQUENCY, base);
    float lv, ov, *lp[3] = { &lv, NULL, NULL }, *op[1] = { &ov };
    float spare;
    lp[1] = &spare;
    for (int i = 0; i < N; i++) {
        bk_lfo_class.process(rl, NULL, lp, 1);
        float f = bk_param_modulate(&bk_osc_class.params[BK_OSC_FREQUENCY], base, depth * lv);
        bk_osc_class.set_param(ro, BK_OSC_FREQUENCY, f);
        bk_osc_class.process(ro, NULL, op, 1);
        r[i] = ov;
        CHECK(ctl[i] == lv, "control output passes through at %d", i);
        if (ctl[i] != lv) break;
    }
    CHECK(memcmp(a, r, sizeof(a)) == 0, "patch modulation equals manual modulation");
    bk_unit_free(rl);
    bk_unit_free(ro);
    bk_unit_free(p);
    bk_patch_class_free(cls);
}

/* A loop between two nodes is delayed by exactly one sample. */
static void test_feedback(void) {
    bk_patch_builder *b = bk_patch_builder_new("loop", "Loop");
    int in = bk_patch_add_input(b, "in", "In");
    int out = bk_patch_add_output(b, "out", "Out");
    int ta = bk_patch_add(b, &bk_trim_class, "a");
    int tb = bk_patch_add(b, &bk_trim_class, "b");
    bk_patch_set(b, ta, BK_TRIM_GAIN, -6.0f);
    bk_patch_set(b, tb, BK_TRIM_GAIN, -6.0f);
    bk_patch_connect(b, BK_PATCH_IO, in, ta, 0);
    bk_patch_connect(b, ta, 0, tb, 0);
    bk_patch_connect(b, tb, 0, ta, 0);     /* closes the loop */
    bk_patch_connect(b, ta, 0, BK_PATCH_IO, out);
    const bk_unit_class *cls = bk_patch_build(b);
    CHECK(cls != NULL, "loop build");
    if (!cls) { bk_patch_builder_free(b); return; }

    /* The trim's own gain for one sample. */
    void *t = bk_unit_new(&bk_trim_class, SR);
    bk_trim_class.set_param(t, BK_TRIM_GAIN, -6.0f);
    float one = 1.0f, zero = 0.0f, kl, kr;
    const float *ti[2] = { &one, &zero };
    float *to[2] = { &kl, &kr };
    bk_trim_class.process(t, ti, to, 1);
    bk_unit_free(t);

    enum { N = 8 };
    float x[N] = { 1.0f }, y[N];
    const float *pi[1] = { x };
    float *po[1] = { y };
    void *p = bk_unit_new(cls, SR);
    cls->process(p, pi, po, N);
    double expect = kl;
    for (int i = 0; i < N; i++) {
        CHECK(fabs(y[i] - expect) <= 1e-6 * fabs(expect), "loop sample %d: %g vs %g", i, y[i], expect);
        expect *= (double)kl * kl;
    }
    bk_test_unit_class(cls);
    bk_unit_free(p);
    bk_patch_class_free(cls);
}

/* A patch inside a patch behaves exactly like the inner patch. */
static void test_nesting(void) {
    const bk_unit_class *inner = build_acid();
    if (!inner) return;
    bk_patch_builder *b = bk_patch_builder_new("outer", "Outer");
    int v = bk_patch_add(b, inner, "voice");
    bk_patch_connect(b, v, 0, BK_PATCH_IO, bk_patch_add_output(b, "out", "Out"));
    bk_patch_expose(b, "cutoff", "Cutoff", v, 0);
    const bk_unit_class *outer = bk_patch_build(b);
    CHECK(outer != NULL, "outer build");
    if (!outer) { bk_patch_builder_free(b); bk_patch_class_free(inner); return; }

    enum { N = 12000 };
    static float a[N], r[N];
    void *po = bk_unit_new(outer, SR), *pi = bk_unit_new(inner, SR);
    float *oa[1] = { a }, *or_[1] = { r };
    outer->note_on(po, 110.0f, 0.9f);
    inner->note_on(pi, 110.0f, 0.9f);
    outer->set_param(po, 0, 900.0f);
    inner->set_param(pi, 0, 900.0f);
    outer->process(po, NULL, oa, N);
    inner->process(pi, NULL, or_, N);
    CHECK(memcmp(a, r, sizeof(a)) == 0, "nested patch equals inner patch");
    bk_test_unit_class(outer);
    bk_unit_free(po);
    bk_unit_free(pi);
    bk_patch_class_free(outer);
    bk_patch_class_free(inner);
}

/* Two copies of a random source in one patch do not run in lockstep. */
static void test_seeds(void) {
    bk_patch_builder *b = bk_patch_builder_new("twins", "Twins");
    int n1 = bk_patch_add(b, &bk_noise_class, "n1");
    int n2 = bk_patch_add(b, &bk_noise_class, "n2");
    bk_patch_connect(b, n1, 0, BK_PATCH_IO, bk_patch_add_output(b, "a", "A"));
    bk_patch_connect(b, n2, 0, BK_PATCH_IO, bk_patch_add_output(b, "b", "B"));
    const bk_unit_class *cls = bk_patch_build(b);
    CHECK(cls != NULL && cls->seed, "twins build");
    if (!cls) { bk_patch_builder_free(b); return; }
    enum { N = 256 };
    static float x[N], y[N];
    void *p = bk_unit_new(cls, SR);
    float *o[2] = { x, y };
    cls->process(p, NULL, o, N);
    CHECK(memcmp(x, y, sizeof(x)) != 0, "twin noise sources differ");
    bk_unit_free(p);
    bk_patch_class_free(cls);
}

static void test_errors(void) {
    bk_patch_builder *b = bk_patch_builder_new("bad", "Bad");
    int o = bk_patch_add(b, &bk_osc_class, "osc");
    CHECK(bk_patch_connect(b, o, 3, BK_PATCH_IO, 0) == BK_ERR_ARGUMENT, "bad source rejected");
    CHECK(bk_patch_error(b)[0] != 0, "error message set");
    CHECK(bk_patch_add(b, &bk_vca_class, "vca") == -1, "builder stays failed");
    CHECK(bk_patch_build(b) == NULL, "failed builder does not build");
    bk_patch_builder_free(b);

    b = bk_patch_builder_new("mute", "Mute");
    bk_patch_add(b, &bk_osc_class, "osc");
    CHECK(bk_patch_build(b) == NULL, "patch without outputs rejected");
    bk_patch_builder_free(b);

    b = bk_patch_builder_new("dup", "Dup");
    o = bk_patch_add(b, &bk_osc_class, "osc");
    CHECK(bk_patch_expose(b, "f", "F", o, BK_OSC_FREQUENCY) == 0, "first expose");
    CHECK(bk_patch_expose(b, "f", "F2", o, BK_OSC_DETUNE) == -1, "duplicate id rejected");
    bk_patch_builder_free(b);

    CHECK(bk_patch_builder_new(NULL, "x") == NULL, "id required");
}

/* One exposed param drives two nodes, the second inverted. */
static void test_expose_also(void) {
    bk_patch_builder *b = bk_patch_builder_new("xf", "Crossfade");
    int a = bk_patch_add(b, &bk_osc_class, "a");
    int c = bk_patch_add(b, &bk_osc_class, "b");
    bk_patch_connect(b, a, 0, BK_PATCH_IO, bk_patch_add_output(b, "out", "Out"));
    bk_patch_connect(b, c, 0, BK_PATCH_IO, 0);
    int e = bk_patch_expose(b, "freq", "Frequency", a, BK_OSC_FREQUENCY);
    CHECK(bk_patch_expose_also(b, e, c, BK_OSC_FREQUENCY, 1.0f, 0.0f) == BK_OK, "expose_also");
    CHECK(bk_patch_expose_also(b, e, c, BK_OSC_FREQUENCY, 0.0f, 1.0f) == BK_ERR_ARGUMENT,
          "a param is driven by one exposed param only");
    bk_patch_builder_free(b);

    b = bk_patch_builder_new("xf", "Crossfade");
    a = bk_patch_add(b, &bk_osc_class, "a");
    c = bk_patch_add(b, &bk_osc_class, "b");
    bk_patch_connect(b, a, 0, BK_PATCH_IO, bk_patch_add_output(b, "out", "Out"));
    e = bk_patch_expose(b, "freq", "Frequency", a, BK_OSC_FREQUENCY);
    bk_patch_expose_also(b, e, c, BK_OSC_FREQUENCY, 1.0f, 0.0f);
    const bk_unit_class *cls = bk_patch_build(b);
    CHECK(cls != NULL, "build");
    if (!cls) { bk_patch_builder_free(b); return; }
    void *p = bk_unit_new(cls, SR);
    const bk_param_info *fi = &bk_osc_class.params[BK_OSC_FREQUENCY];
    float n0 = bk_param_to_normalized(fi, fi->def);
    float b0 = bk_osc_class.get_param(bk_patch_node(cls, p, c), BK_OSC_FREQUENCY);
    CHECK(fabsf(b0 - bk_param_from_normalized(fi, 1.0f - n0)) < 1e-2f, "mirrored at build: %g", b0);
    cls->set_param(p, 0, fi->max);
    CHECK(bk_osc_class.get_param(bk_patch_node(cls, p, c), BK_OSC_FREQUENCY) == fi->min,
          "opposite end");
    CHECK(bk_osc_class.get_param(bk_patch_node(cls, p, a), BK_OSC_FREQUENCY) == fi->max, "primary");
    bk_test_unit_class(cls);
    bk_unit_free(p);
    bk_patch_class_free(cls);
}

/* ── Note zones ───────────────────────────────────────────────────── */

/* A probe voice: outputs frequency × velocity × 0.001 while held,
 * counts its process calls. */
typedef struct { float f, v; int held; } zprobe;
static long g_zcalls;
static const bk_param_info k_zp_params[1] = {
    { "x", "X", "", "Unused.", BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
};
static bk_status zp_init(const bk_unit_class *c, void *u, float sr, void *m, size_t s) {
    (void)c; (void)sr; (void)m; (void)s; memset(u, 0, sizeof(zprobe)); return BK_OK;
}
static void zp_reset(void *u) { memset(u, 0, sizeof(zprobe)); }
static void zp_set(void *u, int i, float v) { (void)u; (void)i; (void)v; }
static float zp_get(const void *u, int i) { (void)u; (void)i; return 0.0f; }
static void zp_process(void *u, const float *const *in, float *const *out, int n) {
    zprobe *z = (zprobe *)u;
    (void)in;
    g_zcalls++;
    for (int i = 0; i < n; i++) out[0][i] = z->held ? z->f * z->v * 0.001f : 0.0f;
}
static void zp_on(void *u, float f, float v) { zprobe *z = (zprobe *)u; z->f = f; z->v = v; z->held = 1; }
static void zp_off(void *u, float f) { zprobe *z = (zprobe *)u; if (z->held && fabsf(f / z->f - 1.0f) < 1e-4f) z->held = 0; }
static int zp_active(const void *u) { return ((const zprobe *)u)->held; }
static const bk_unit_class k_zprobe = {
    .id = "zprobe", .name = "Zone Probe", .category = "voice", .description = "Test voice.",
    .num_inputs = 0, .num_outputs = 1, .num_params = 1, .params = k_zp_params,
    .state_size = sizeof(zprobe), .init = zp_init, .reset = zp_reset, .set_param = zp_set,
    .get_param = zp_get, .process = zp_process, .note_on = zp_on, .note_off = zp_off,
    .active = zp_active,
};

static float render1(const bk_unit_class *cls, void *u, int n) {
    float buf[512];
    float *o[1] = { buf };
    float last = 0.0f;
    while (n > 0) {
        int k = n < 512 ? n : 512;
        cls->process(u, NULL, o, k);
        last = buf[k - 1];
        n -= k;
    }
    return last;
}

static int close_to(float a, float b) { return fabsf(a - b) < 1e-4f * (fabsf(b) + 1.0f); }

static void test_zones(void) {
    bk_patch_builder *b = bk_patch_builder_new("layers", "Layers");
    int lo = bk_patch_add(b, &k_zprobe, "low");
    int hi = bk_patch_add(b, &k_zprobe, "high");
    int up = bk_patch_add(b, &k_zprobe, "octave");
    int sw = bk_patch_add(b, &k_zprobe, "swell");
    int out = bk_patch_add_output(b, "out", "Out");
    for (int k = 0; k < 4; k++) bk_patch_connect(b, k, 0, BK_PATCH_IO, out);
    bk_note_zone z = BK_NOTE_ZONE_ALL;
    z.key_hi = 59.0f; z.vel_hi = 0.6f; z.vel_fade = 0.2f;
    bk_patch_note_zone(b, lo, &z);
    z = (bk_note_zone)BK_NOTE_ZONE_ALL;
    z.key_lo = 60.0f; z.vel_lo = 0.4f; z.vel_fade = 0.2f;
    bk_patch_note_zone(b, hi, &z);
    z = (bk_note_zone)BK_NOTE_ZONE_ALL;
    z.key_lo = 200.0f; z.key_hi = 200.0f;              /* reached by nothing ... */
    bk_patch_note_zone(b, sw, &z);
    z = (bk_note_zone)BK_NOTE_ZONE_ALL;
    z.transpose = 12.0f; z.detune = 0.0f; z.delay = 0.01f;
    bk_patch_note_zone(b, up, &z);
    z.key_lo = 50.0f; z.key_hi = 40.0f;
    CHECK(bk_patch_note_zone(b, up, &z) == BK_ERR_ARGUMENT, "invalid zone rejected");
    const bk_unit_class *cls = bk_patch_build(b);
    CHECK(cls == NULL, "failed builder does not build");
    bk_patch_builder_free(b);

    /* again, valid */
    b = bk_patch_builder_new("layers", "Layers");
    lo = bk_patch_add(b, &k_zprobe, "low");
    hi = bk_patch_add(b, &k_zprobe, "high");
    up = bk_patch_add(b, &k_zprobe, "octave");
    out = bk_patch_add_output(b, "out", "Out");
    for (int k = 0; k < 3; k++) bk_patch_connect(b, k, 0, BK_PATCH_IO, out);
    z = (bk_note_zone)BK_NOTE_ZONE_ALL;
    z.key_hi = 59.0f; z.vel_hi = 0.6f; z.vel_fade = 0.2f;
    bk_patch_note_zone(b, lo, &z);
    z = (bk_note_zone)BK_NOTE_ZONE_ALL;
    z.key_lo = 60.0f; z.vel_lo = 0.4f; z.vel_fade = 0.2f;
    bk_patch_note_zone(b, hi, &z);
    z = (bk_note_zone)BK_NOTE_ZONE_ALL;
    z.transpose = 12.0f; z.delay = 0.01f;
    bk_patch_note_zone(b, up, &z);
    cls = bk_patch_build(b);
    CHECK(cls != NULL, "zone build");
    if (!cls) { bk_patch_builder_free(b); return; }
    void *u = bk_unit_new(cls, SR);

    g_zcalls = 0;
    render1(cls, u, 4800);
    CHECK(g_zcalls == 0, "idle layers are skipped: %ld calls", g_zcalls);
    CHECK(!cls->active(u), "idle");

    /* low key, soft: only the low layer (full gain at v 0.3), no octave yet */
    float f48 = bk_note_to_hz(48.0f);
    cls->note_on(u, f48, 0.3f);
    CHECK(cls->active(u), "delayed note pending counts as active");
    CHECK(close_to(render1(cls, u, 100), f48 * 0.3f * 0.001f), "key split: low layer");
    /* after the 10 ms delay the octave layer joins, an octave up */
    CHECK(close_to(render1(cls, u, 480), f48 * 0.3f * 0.001f + 2.0f * f48 * 0.3f * 0.001f),
          "delayed, transposed layer");
    cls->note_off(u, f48);
    CHECK(close_to(render1(cls, u, 10), 0.0f), "released");

    /* high key, middle velocity: high layer at fade 0.5 */
    float f72 = bk_note_to_hz(72.0f);
    cls->note_on(u, f72, 0.5f);
    cls->note_off(u, f72);   /* before the delay: the octave layer never starts */
    cls->note_on(u, f72, 0.5f);
    float v = render1(cls, u, 100);
    CHECK(close_to(v, 0.5f * f72 * 0.5f * 0.001f), "velocity crossfade: %g", v);
    cls->note_off(u, f72);
    render1(cls, u, 600);
    cls->note_on(u, f72, 1.0f);   /* top of the scale: the high layer is at full level */
    v = render1(cls, u, 100);
    CHECK(close_to(v, f72 * 1.0f * 0.001f), "no fade at the end of the scale: %g", v);
    cls->note_off(u, f72);
    render1(cls, u, 600);
    CHECK(!cls->active(u), "note released before its delayed start never sounds");
    bk_unit_free(u);
    bk_patch_class_free(cls);

    /* a polyphonic node: the fade scales velocity per note */
    const bk_unit_class *poly = bk_poly_build(&k_zprobe, 4, "zpoly", "Zone Poly");
    b = bk_patch_builder_new("split", "Split");
    int pn = bk_patch_add(b, poly, "upper");
    bk_patch_connect(b, pn, 0, BK_PATCH_IO, bk_patch_add_output(b, "out", "Out"));
    z = (bk_note_zone)BK_NOTE_ZONE_ALL;
    z.key_lo = 60.0f; z.key_fade = 12.0f;
    bk_patch_note_zone(b, pn, &z);
    cls = bk_patch_build(b);
    CHECK(cls != NULL, "split build");
    if (cls) {
        u = bk_unit_new(cls, SR);
        cls->note_on(u, bk_note_to_hz(66.0f), 1.0f);   /* half way into the fade */
        cls->note_on(u, bk_note_to_hz(84.0f), 1.0f);   /* past it */
        float want = (0.5f * bk_note_to_hz(66.0f) + bk_note_to_hz(84.0f)) * 0.001f * 0.70710678f;
        CHECK(close_to(render1(cls, u, 64), want), "per-note fade on a poly node");
        cls->note_on(u, bk_note_to_hz(40.0f), 1.0f);   /* outside */
        CHECK(close_to(render1(cls, u, 64), want), "split excludes low notes");
        bk_test_unit_class(cls);
        bk_unit_free(u);
        bk_patch_class_free(cls);
    } else {
        bk_patch_builder_free(b);
    }
    bk_poly_class_free(poly);
}

void test_patch(void) {
    test_identity();
    test_modulation();
    test_feedback();
    test_seeds();
    test_errors();
    test_expose_also();
    test_zones();
    test_acid();
    test_nesting();
}
