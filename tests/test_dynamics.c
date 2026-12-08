/*
 * Behaviour tests for the dynamics batch: compressors, limiter, gates,
 * tempo-locked gain units, transient shaper, swell echo, VCA and trim.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include "test.h"

#include "bekkr/compressor.h"
#include "bekkr/ducker.h"
#include "bekkr/dynamic_eq.h"
#include "bekkr/glue_compressor.h"
#include "bekkr/maximizer.h"
#include "bekkr/multiband_compressor.h"
#include "bekkr/step_gate.h"
#include "bekkr/swell_echo.h"
#include "bekkr/transient_shaper.h"
#include "bekkr/trim.h"
#include "bekkr/vca.h"

#define SR 48000.0f
#define TWO_PI_F 6.2831853f

static float sine(float hz, int i, float amp) {
    return amp * sinf(TWO_PI_F * hz * (float)i / SR);
}

static float peak_of(const float *x, int n) {
    float p = 0.0f;
    for (int i = 0; i < n; i++) p = fmaxf(p, fabsf(x[i]));
    return p;
}

static double rms_of(const float *x, int n) {
    double s = 0.0;
    for (int i = 0; i < n; i++) s += (double)x[i] * x[i];
    return sqrt(s / n);
}

static float db(double g) { return (float)(20.0 * log10(g)); }

/* ── compressor ───────────────────────────────────────────────────── */

static void test_compressor(void) {
    static float buf[48000];
    bk_compressor c;
    CHECK(bk_compressor_init(&c, SR) == BK_OK, "compressor init");
    bk_compressor_set_param(&c, BK_COMPRESSOR_THRESHOLD, -20.0f);
    bk_compressor_set_param(&c, BK_COMPRESSOR_RATIO, 4.0f);

    /* Full-scale sine: env ≈ 0 dB, 20 dB over → 15 dB reduction, +6 dB
     * makeup → about -9 dB. */
    for (int i = 0; i < 48000; i++) buf[i] = sine(1000.0f, i, 1.0f);
    bk_compressor_process(&c, buf, buf, 48000);
    float out_db = db(peak_of(buf + 24000, 24000));
    CHECK(fabsf(out_db + 9.0f) < 0.6f, "compressor loud sine at %.2f dB, want ~-9", out_db);

    /* Well below threshold only the makeup applies: +6 dB. */
    bk_compressor_reset(&c);
    for (int i = 0; i < 48000; i++) buf[i] = sine(1000.0f, i, 0.01f);
    bk_compressor_process(&c, buf, buf, 48000);
    out_db = db(peak_of(buf + 24000, 24000) / 0.01);
    CHECK(fabsf(out_db - 6.0f) < 0.1f, "compressor quiet sine gain %.2f dB, want +6", out_db);

    /* Attack: a slow attack lets the onset through louder. */
    bk_compressor_set_param(&c, BK_COMPRESSOR_ATTACK, 0.05f);
    bk_compressor_reset(&c);
    for (int i = 0; i < 480; i++) buf[i] = sine(1000.0f, i, 1.0f);
    bk_compressor_process(&c, buf, buf, 480);
    float slow = peak_of(buf, 480);
    bk_compressor_set_param(&c, BK_COMPRESSOR_ATTACK, 0.0001f);
    bk_compressor_reset(&c);
    for (int i = 0; i < 480; i++) buf[i] = sine(1000.0f, i, 1.0f);
    bk_compressor_process(&c, buf, buf, 480);
    float fast = peak_of(buf, 480);
    CHECK(slow > fast * 1.5f, "compressor attack: slow onset %g vs fast %g", slow, fast);
}

/* ── ducker ───────────────────────────────────────────────────────── */

static void test_ducker(void) {
    static float in[48000], out[48000];
    bk_ducker d;
    CHECK(bk_ducker_init(&d, SR) == BK_OK, "ducker init");
    for (int i = 0; i < 48000; i++) in[i] = 1.0f;
    /* Defaults: 1/4 at 120 BPM → one dip every 0.5 s = 24000 samples. */
    bk_ducker_process(&d, in, out, 48000);
    CHECK(fabsf(out[0] - 0.2f) < 1e-4f, "ducker deepest dip %g, want 0.2", out[0]);
    CHECK(fabsf(out[24000] - 0.2f) < 1e-3f, "ducker second dip %g", out[24000]);
    CHECK(out[23999] > 0.99f, "ducker recovered %g before next beat", out[23999]);
    float want = 1.0f - 0.8f * expf(-2.5f);
    CHECK(fabsf(out[12000] - want) < 1e-3f, "ducker pluck mid-cycle %g want %g", out[12000], want);

    /* Linear shape at half a cycle: 1 - 0.8 · 0.5. */
    bk_ducker_set_param(&d, BK_DUCKER_SHAPE, BK_DUCKER_SHAPE_LINEAR);
    bk_ducker_reset(&d);
    bk_ducker_process(&d, in, out, 12001);
    CHECK(fabsf(out[12000] - 0.6f) < 1e-3f, "ducker linear mid %g", out[12000]);

    /* Sync jumps the beat clock; tempo changes the period. */
    bk_ducker_sync(&d, 0.5);
    bk_ducker_process(&d, in, out, 1);
    CHECK(fabsf(out[0] - 0.6f) < 1e-3f, "ducker sync to half a beat %g", out[0]);
    bk_ducker_set_param(&d, BK_DUCKER_TEMPO, 60.0f);
    bk_ducker_reset(&d);
    bk_ducker_process(&d, in, out, 48000);
    CHECK(out[24000] > 0.55f && out[24000] < 0.65f, "ducker at 60 BPM half-way %g", out[24000]);
}

/* ── step gate ────────────────────────────────────────────────────── */

static void test_step_gate(void) {
    static float in[48000], out[48000];
    bk_step_gate g;
    CHECK(bk_step_gate_init(&g, SR) == BK_OK, "step_gate init");
    for (int i = 0; i < 48000; i++) in[i] = 1.0f;
    /* Defaults: 1/8 at 120 BPM → 0.25 s = 12000 samples per step,
     * pattern on/off/on/off. */
    bk_step_gate_process(&g, in, out, 48000);
    CHECK(out[6000] > 0.999f, "step 1 open: %g", out[6000]);
    CHECK(out[18000] < 0.001f, "step 2 closed: %g", out[18000]);
    CHECK(out[30000] > 0.999f, "step 3 open: %g", out[30000]);
    /* Hard chop: the edge is crossed within ~2 ms. */
    CHECK(out[12000 + 96] < 0.05f, "step edge fast: %g", out[12096]);

    /* Length 1 repeats step 1 forever. */
    bk_step_gate_set_param(&g, BK_STEP_GATE_LENGTH, 1.0f);
    bk_step_gate_reset(&g);
    bk_step_gate_process(&g, in, out, 48000);
    CHECK(out[18000] > 0.999f, "length 1 stays open: %g", out[18000]);

    /* Long fade softens the edge. */
    bk_step_gate_set_param(&g, BK_STEP_GATE_LENGTH, 8.0f);
    bk_step_gate_set_param(&g, BK_STEP_GATE_FADE, 0.08f);
    bk_step_gate_reset(&g);
    bk_step_gate_process(&g, in, out, 48000);
    CHECK(out[12000 + 96] > 0.9f, "soft fade edge: %g", out[12096]);
}

/* ── transient shaper ─────────────────────────────────────────────── */

/* Decaying noise hit, 0.3 s. */
static void drum_hit(float *x, int n) {
    for (int i = 0; i < n; i++) x[i] = bk_test_noise() * expf(-(float)i / (0.05f * SR));
}

static void shaped(float attack, float sustain, float crackle, float *out, int n) {
    bk_transient_shaper t;
    bk_transient_shaper_init(&t, SR);
    bk_transient_shaper_set_param(&t, BK_TRANSIENT_SHAPER_ATTACK, attack);
    bk_transient_shaper_set_param(&t, BK_TRANSIENT_SHAPER_SUSTAIN, sustain);
    bk_transient_shaper_set_param(&t, BK_TRANSIENT_SHAPER_CRACKLE, crackle);
    bk_transient_shaper_process(&t, out, out, n);
}

static void test_transient_shaper(void) {
    enum { N = 14400 };
    static float hit[N], a[N], b[N];
    drum_hit(hit, N);
    const int head = (int)(0.005f * SR);        /* first 5 ms */
    const int tail0 = (int)(0.1f * SR);         /* body after 100 ms */

    memcpy(a, hit, sizeof(hit)); shaped(0.0f, 0.0f, 0.0f, a, N);
    double neutral_head = rms_of(a, head), neutral_tail = rms_of(a + tail0, N - tail0);
    memcpy(b, hit, sizeof(hit)); shaped(1.0f, 0.0f, 0.0f, b, N);
    CHECK(rms_of(b, head) > neutral_head * 1.1, "transient attack+ hardens the hit");
    memcpy(b, hit, sizeof(hit)); shaped(-1.0f, 0.0f, 0.0f, b, N);
    CHECK(rms_of(b, head) < neutral_head * 0.9, "transient attack- softens the hit");
    memcpy(b, hit, sizeof(hit)); shaped(0.0f, 1.0f, 0.0f, b, N);
    CHECK(rms_of(b + tail0, N - tail0) > neutral_tail * 1.01, "transient sustain+ lifts body");
    memcpy(b, hit, sizeof(hit)); shaped(0.0f, -1.0f, 0.0f, b, N);
    CHECK(rms_of(b + tail0, N - tail0) < neutral_tail * 0.99, "transient sustain- tightens body");

    /* Crackle adds pops during the sound, nothing in silence. */
    static float tone[48000], ta[48000], tb[48000];
    for (int i = 0; i < 48000; i++) tone[i] = i < 9600 ? sine(200.0f, i, 0.5f) : 0.0f;
    memcpy(ta, tone, sizeof(ta)); shaped(0.0f, 0.0f, 0.0f, ta, 48000);
    memcpy(tb, tone, sizeof(tb)); shaped(0.0f, 0.0f, 1.0f, tb, 48000);
    int diffs = 0;
    for (int i = 0; i < 9600; i++) if (fabsf(ta[i] - tb[i]) > 0.05f) diffs++;
    CHECK(diffs > 5, "crackle adds pops (%d)", diffs);
    /* ~0.7 s into the silence the body envelope (150 ms release) is gone. */
    CHECK(peak_of(tb + 44000, 4000) == 0.0f, "crackle silent in silence");

    /* Seeding: same seed same pops, another seed other pops. */
    static float s1[9600], s2[9600];
    const uint32_t seeds[3] = { 5u, 5u, 6u };
    int same = 1, differ = 0;
    for (int k = 0; k < 3; k++) {
        bk_transient_shaper t;
        bk_transient_shaper_init(&t, SR);
        bk_transient_shaper_set_param(&t, BK_TRANSIENT_SHAPER_CRACKLE, 1.0f);
        bk_transient_shaper_seed(&t, seeds[k]);
        float *dst = k == 0 ? s1 : s2;
        bk_transient_shaper_process(&t, tone, dst, 9600);
        if (k == 1) same = memcmp(s1, s2, sizeof(s1)) == 0;
        if (k == 2) differ = memcmp(s1, s2, sizeof(s1)) != 0;
    }
    CHECK(same, "transient seed repeatable");
    CHECK(differ, "transient seed changes the pops");
}

/* ── glue compressor ──────────────────────────────────────────────── */

static float glue_gr(float hz) {
    static float l[48000], r[48000];
    bk_glue_compressor g;
    bk_glue_compressor_init(&g, SR);
    bk_glue_compressor_set_param(&g, BK_GLUE_COMPRESSOR_THRESHOLD, -20.0f);
    bk_glue_compressor_set_param(&g, BK_GLUE_COMPRESSOR_RATIO, 4.0f);
    for (int i = 0; i < 48000; i++) l[i] = r[i] = sine(hz, i, 0.9f);
    bk_glue_compressor_process(&g, l, r, l, r, 48000);
    return bk_glue_compressor_get_gain_reduction_db(&g);
}

static void test_glue_compressor(void) {
    float gr_mid = glue_gr(1000.0f);
    float gr_low = glue_gr(30.0f);
    /* 0.9 ≈ -0.9 dB, 19 dB over → ~14 dB reduction at 4:1. */
    CHECK(gr_mid > 12.0f && gr_mid < 16.0f, "glue GR at 1 kHz %g dB", gr_mid);
    CHECK(gr_low < gr_mid - 4.0f, "glue bass kept out of detector: 30 Hz GR %g", gr_low);

    /* Mix 0 is a clean bypass. */
    bk_glue_compressor g;
    bk_glue_compressor_init(&g, SR);
    bk_glue_compressor_set_param(&g, BK_GLUE_COMPRESSOR_MIX, 0.0f);
    float l = 0.7f, r = -0.3f;
    bk_glue_compressor_tick(&g, &l, &r);
    CHECK(l == 0.7f && r == -0.3f, "glue mix 0 bypass");
}

/* ── maximizer ────────────────────────────────────────────────────── */

static void test_maximizer(void) {
    const float sr = 44100.0f;
    enum { N = 44100 * 12 };
    float *l = (float *)calloc(N, sizeof(float));
    float *r = (float *)calloc(N, sizeof(float));
    size_t size = bk_maximizer_memory_size(sr);
    void *mem = malloc(size);
    bk_maximizer m;
    CHECK(bk_maximizer_init(&m, sr, mem, size) == BK_OK, "maximizer init");
    CHECK(bk_maximizer_get_latency(&m) == 256, "maximizer latency %d", bk_maximizer_get_latency(&m));

    /* Latency: an impulse below the ceiling comes out 256 samples late. */
    l[10] = r[10] = 0.5f;
    bk_maximizer_process(&m, l, r, l, r, 1000);
    CHECK(fabsf(l[266] - 0.5f) < 1e-6f && fabsf(r[266] - 0.5f) < 1e-6f,
          "maximizer delayed impulse %g", l[266]);

    /* Drive 12 dB into a -1 dB ceiling: peaks held, level up. */
    bk_maximizer_reset(&m);
    bk_maximizer_set_param(&m, BK_MAXIMIZER_DRIVE, 12.0f);
    bk_maximizer_set_param(&m, BK_MAXIMIZER_CEILING, -1.0f);
    for (int i = 0; i < 44100; i++) {
        float env = (i / 4410) % 2 ? 0.1f : 0.5f;   /* loud/quiet bursts */
        l[i] = env * bk_test_noise();
        r[i] = env * bk_test_noise();
    }
    float in_rms = (float)rms_of(l, 44100);
    bk_maximizer_process(&m, l, r, l, r, 44100);
    float ceiling = powf(10.0f, -1.0f / 20.0f);
    float pk = fmaxf(peak_of(l, 44100), peak_of(r, 44100));
    CHECK(pk <= ceiling + 1e-6f, "maximizer peak %g over ceiling %g", pk, ceiling);
    CHECK(rms_of(l, 44100) > in_rms * 1.4, "maximizer louder: rms %g vs %g",
          rms_of(l, 44100), in_rms);
    CHECK(bk_maximizer_get_gain_reduction_db(&m) > 0.0f, "maximizer gain reduction");

    /* Loudness meter: a 1 kHz sine at -20 dBFS in both channels reads
     * about -20 LUFS (K-weighting is ~+0.7 dB at 1 kHz). */
    bk_maximizer_set_param(&m, BK_MAXIMIZER_DRIVE, 0.0f);
    bk_maximizer_reset(&m);
    for (int i = 0; i < N; i++)
        l[i] = r[i] = 0.1f * sinf(TWO_PI_F * 1000.0f * (float)i / sr);
    bk_maximizer_process(&m, l, r, l, r, N);
    float lufs = bk_maximizer_get_loudness(&m);
    CHECK(fabsf(lufs + 20.0f) < 0.5f, "maximizer loudness %g LUFS, want ~-20", lufs);

    free(mem);
    free(l);
    free(r);
}

/* ── multiband compressor ─────────────────────────────────────────── */

static void test_multiband_compressor(void) {
    static float l[48000], r[48000], dry[48000];
    bk_multiband_compressor c;
    CHECK(bk_multiband_compressor_init(&c, SR) == BK_OK, "mbc init");

    /* Below every threshold the crossovers sum to an allpass: level kept. */
    for (int i = 0; i < 48000; i++) dry[i] = l[i] = r[i] = 0.02f * bk_test_noise();
    bk_multiband_compressor_process(&c, l, r, l, r, 48000);
    float diff = db(rms_of(l + 4800, 43200) / rms_of(dry + 4800, 43200));
    CHECK(fabsf(diff) < 0.3f, "mbc flat sum: %g dB", diff);

    /* A loud 60 Hz tone works the low band only. */
    bk_multiband_compressor_reset(&c);
    for (int i = 0; i < 48000; i++) l[i] = r[i] = sine(60.0f, i, 0.9f);
    bk_multiband_compressor_process(&c, l, r, l, r, 48000);
    float lo = bk_multiband_compressor_get_gain_reduction_db(&c, BK_MULTIBAND_COMPRESSOR_LOW);
    float hi = bk_multiband_compressor_get_gain_reduction_db(&c, BK_MULTIBAND_COMPRESSOR_HIGH);
    CHECK(lo > 3.0f, "mbc low band GR %g", lo);
    CHECK(hi < 0.01f, "mbc high band GR %g", hi);
}

/* ── dynamic EQ ───────────────────────────────────────────────────── */

static float dyneq_gain_db(float hz, float amp) {
    static float l[48000], r[48000];
    bk_dynamic_eq e;
    bk_dynamic_eq_init(&e, SR);
    bk_dynamic_eq_set_param(&e, BK_DYNAMIC_EQ_FREQUENCY, 6000.0f);
    bk_dynamic_eq_set_param(&e, BK_DYNAMIC_EQ_Q, 3.0f);
    bk_dynamic_eq_set_param(&e, BK_DYNAMIC_EQ_THRESHOLD, -20.0f);
    for (int i = 0; i < 48000; i++) l[i] = r[i] = sine(hz, i, amp);
    bk_dynamic_eq_process(&e, l, r, l, r, 48000);
    return db(rms_of(l + 24000, 24000) / (amp / sqrtf(2.0f)));
}

static void test_dynamic_eq(void) {
    float loud_at = dyneq_gain_db(6000.0f, 0.8f);
    float quiet_at = dyneq_gain_db(6000.0f, 0.02f);
    float loud_off = dyneq_gain_db(200.0f, 0.8f);
    CHECK(loud_at < -6.0f, "dyneq cuts loud band: %g dB", loud_at);
    CHECK(fabsf(quiet_at) < 0.1f, "dyneq leaves quiet band: %g dB", quiet_at);
    CHECK(fabsf(loud_off) < 0.3f, "dyneq leaves other frequencies: %g dB", loud_off);
}

/* ── swell echo ───────────────────────────────────────────────────── */

static float first_echo_peak(float swell, int *onset) {
    static float buf[24000];
    size_t size = bk_swell_echo_memory_size(SR);
    void *mem = malloc(size);
    bk_swell_echo s;
    bk_swell_echo_init(&s, SR, mem, size);
    bk_swell_echo_set_param(&s, BK_SWELL_ECHO_TIME, 0.25f);
    bk_swell_echo_set_param(&s, BK_SWELL_ECHO_MIX, 1.0f);
    bk_swell_echo_set_param(&s, BK_SWELL_ECHO_SWELL, swell);
    memset(buf, 0, sizeof(buf));
    for (int i = 0; i < 480; i++) buf[i] = 0.8f * bk_test_noise();
    bk_swell_echo_process(&s, buf, buf, 24000);
    *onset = -1;
    for (int i = 0; i < 24000; i++)
        if (buf[i] != 0.0f) { *onset = i; break; }
    free(mem);
    return peak_of(buf, 24000);
}

static void test_swell_echo(void) {
    int onset0, onset1;
    float p0 = first_echo_peak(0.0f, &onset0);
    float p1 = first_echo_peak(1.0f, &onset1);
    /* Fully wet: nothing until the delay time (0.25 s = 12000 samples)
     * has passed. */
    CHECK(onset0 >= 12000 && onset0 < 12100, "swell echo onset %d, want ~12000", onset0);
    CHECK(p0 > 0.0f, "swell echo audible");
    CHECK(p1 < p0 * 0.8f, "swell holds transients back: %g vs %g", p1, p0);
}

/* ── vca ──────────────────────────────────────────────────────────── */

static void test_vca(void) {
    static float in[4800], out[4800];
    bk_vca v;
    CHECK(bk_vca_init(&v, SR) == BK_OK, "vca init");
    for (int i = 0; i < 4800; i++) in[i] = 1.0f;

    /* Squared response plus bleed: 0.5 → 0.25 + 0.001·0.75. */
    bk_vca_set_param(&v, BK_VCA_GAIN, 0.5f);
    bk_vca_process(&v, in, out, 4800);
    CHECK(fabsf(out[4799] - 0.25075f) < 1e-4f, "vca gain 0.5 → %g", out[4799]);
    /* Opens in about a millisecond (0.5 ms time constant). */
    CHECK(out[0] < 0.05f && out[96] > 0.24f, "vca opening %g .. %g", out[0], out[96]);

    /* Closes more slowly (5 ms) and leaves the bleed. */
    bk_vca_set_param(&v, BK_VCA_GAIN, 0.0f);
    bk_vca_process(&v, in, out, 4800);
    CHECK(out[96] > 0.1f, "vca closes slower: %g after 2 ms", out[96]);
    CHECK(fabsf(out[4799] - 0.001f) < 1e-4f, "vca bleed %g", out[4799]);

    /* Drive saturates: 5× → tanh(5·x)/5. */
    bk_vca_set_param(&v, BK_VCA_GAIN, 1.0f);
    bk_vca_set_param(&v, BK_VCA_DRIVE, 13.9794f);
    bk_vca_process(&v, in, out, 4800);
    CHECK(fabsf(out[4799] - tanhf(5.0f) / 5.0f) < 1e-3f, "vca drive %g", out[4799]);
}

/* ── trim ─────────────────────────────────────────────────────────── */

static void test_trim(void) {
    bk_trim t;
    CHECK(bk_trim_init(&t, SR) == BK_OK, "trim init");
    float l = 0.5f, r = 0.5f;
    bk_trim_tick(&t, &l, &r);
    CHECK(l == 0.5f && r == 0.5f, "trim default passthrough");
    bk_trim_set_param(&t, BK_TRIM_GAIN, 6.0f);
    l = r = 0.25f;
    bk_trim_tick(&t, &l, &r);
    CHECK(fabsf(l - 0.25f * powf(10.0f, 0.3f)) < 1e-5f, "trim +6 dB: %g", l);
    bk_trim_set_param(&t, BK_TRIM_GAIN, 0.0f);
    bk_trim_set_param(&t, BK_TRIM_BALANCE, -0.5f);
    l = r = 1.0f;
    bk_trim_tick(&t, &l, &r);
    CHECK(l == 1.0f && fabsf(r - 0.5f) < 1e-6f, "trim balance left: %g %g", l, r);
    bk_trim_set_param(&t, BK_TRIM_BALANCE, 1.0f);
    l = r = 1.0f;
    bk_trim_tick(&t, &l, &r);
    CHECK(l == 0.0f && r == 1.0f, "trim balance hard right: %g %g", l, r);
}

void test_dynamics(void) {
    bk_test_unit_class(&bk_compressor_class);
    bk_test_unit_class(&bk_ducker_class);
    bk_test_unit_class(&bk_step_gate_class);
    bk_test_unit_class(&bk_transient_shaper_class);
    bk_test_unit_class(&bk_glue_compressor_class);
    bk_test_unit_class(&bk_maximizer_class);
    bk_test_unit_class(&bk_multiband_compressor_class);
    bk_test_unit_class(&bk_dynamic_eq_class);
    bk_test_unit_class(&bk_swell_echo_class);
    bk_test_unit_class(&bk_vca_class);
    bk_test_unit_class(&bk_trim_class);

    test_compressor();
    test_ducker();
    test_step_gate();
    test_transient_shaper();
    test_glue_compressor();
    test_maximizer();
    test_multiband_compressor();
    test_dynamic_eq();
    test_swell_echo();
    test_vca();
    test_trim();
}
