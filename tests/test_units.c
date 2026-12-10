/*
 * bekkr test runner: core helpers, the generic contract for every
 * registered unit, and the per-unit behaviour tests.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include "test.h"

int g_failures = 0;
int g_checks = 0;

static void test_registry(void) {
    CHECK(bk_unit_count() > 0, "registry empty");
    CHECK(bk_unit_find("no-such-unit") == NULL, "unknown id");
    for (int k = 0; k < bk_unit_count(); k++) {
        const bk_unit_class *cls = bk_unit_at(k);
        CHECK(bk_unit_find(cls->id) == cls, "%s: registry lookup", cls->id);
        bk_test_unit_class(cls);
    }
}

/* ── Unit-specific checks ─────────────────────────────────────────── */

static void test_helpers(void) {
    CHECK(fabsf(bk_note_to_hz(69.0f) - 440.0f) < 1e-3f, "A4");
    CHECK(fabsf(bk_note_to_hz(57.0f) - 220.0f) < 1e-3f, "A3");
    CHECK(fabsf(bk_beats_to_seconds(0.5f, 120.0f) - 0.25f) < 1e-6f, "eighth @ 120");
    CHECK(fabsf(bk_db_to_gain(-6.0206f) - 0.5f) < 1e-4f, "-6 dB");
    CHECK(fabsf(bk_gain_to_db(2.0f) - 6.0206f) < 1e-3f, "x2");
}

static int rising_zero_crossings(const float *x, int n) {
    int count = 0;
    for (int i = 1; i < n; i++)
        if (x[i - 1] < 0.0f && x[i] >= 0.0f) count++;
    return count;
}

static void test_osc(void) {
    const float sr = 48000.0f;
    static float buf[48000];
    bk_osc o;
    CHECK(bk_osc_init(&o, sr) == BK_OK, "osc init");
    for (int w = 0; w < 4; w++) {
        bk_osc_set_param(&o, BK_OSC_WAVEFORM, (float)w);
        bk_osc_set_param(&o, BK_OSC_FREQUENCY, 1000.0f);
        bk_osc_reset(&o);
        bk_osc_process(&o, buf, 48000);
        int zc = rising_zero_crossings(buf, 48000);
        CHECK(abs(zc - 1000) <= 1, "osc waveform %d: %d cycles, want 1000", w, zc);
        float peak = 0.0f;
        for (int i = 0; i < 48000; i++) peak = fmaxf(peak, fabsf(buf[i]));
        CHECK(peak > 0.9f && peak < 1.2f, "osc waveform %d peak %g", w, peak);
    }
    /* Detune +100 cents and bend +12 st: 1000 Hz → 2000 · 2^(1/12) */
    bk_osc_set_param(&o, BK_OSC_WAVEFORM, BK_OSC_SINE);
    bk_osc_set_param(&o, BK_OSC_DETUNE, 100.0f);
    bk_osc_set_param(&o, BK_OSC_BEND, 12.0f);
    bk_osc_process(&o, buf, 48000);
    int zc = rising_zero_crossings(buf, 48000);
    CHECK(abs(zc - 2119) <= 2, "osc detune+bend: %d", zc);

    /* Glide: right after a jump the pitch is still near the old one. */
    bk_osc_set_param(&o, BK_OSC_DETUNE, 0.0f);
    bk_osc_set_param(&o, BK_OSC_BEND, 0.0f);
    bk_osc_set_param(&o, BK_OSC_FREQUENCY, 100.0f);
    bk_osc_reset(&o);
    bk_osc_set_param(&o, BK_OSC_GLIDE, 0.5f);
    bk_osc_set_param(&o, BK_OSC_FREQUENCY, 4000.0f);
    bk_osc_process(&o, buf, 4800);  /* 0.1 s */
    zc = rising_zero_crossings(buf, 4800);
    CHECK(zc < 200, "osc glide: %d cycles in 0.1 s (no glide would be 400)", zc);
}

/* RMS gain of the ladder for a sine at `hz` (after settling). */
static float ladder_gain(float cutoff, float hz) {
    const float sr = 48000.0f;
    bk_ladder f;
    bk_ladder_init(&f, sr);
    bk_ladder_set_param(&f, BK_LADDER_CUTOFF, cutoff);
    double acc_in = 0.0, acc_out = 0.0;
    for (int i = 0; i < 48000; i++) {
        float x = 0.25f * sinf(2.0f * 3.14159265f * hz * (float)i / sr);
        float y = bk_ladder_tick(&f, x);
        if (i >= 24000) { acc_in += x * x; acc_out += y * y; }
    }
    return (float)sqrt(acc_out / acc_in);
}

static void test_ladder(void) {
    float pass = ladder_gain(2000.0f, 100.0f);
    float stop = ladder_gain(500.0f, 8000.0f);
    CHECK(pass > 0.7f && pass < 1.3f, "ladder passband gain %g", pass);
    CHECK(stop < 0.01f, "ladder stopband gain %g (24 dB/oct)", stop);

    /* 12 dB slope attenuates less than 24 dB. */
    bk_ladder f;
    bk_ladder_init(&f, 48000.0f);
    CHECK(bk_ladder_get_param(&f, BK_LADDER_SLOPE) == BK_LADDER_SLOPE_24DB, "ladder default slope");

    /* Self-oscillation at full resonance: a kick then silence keeps ringing. */
    bk_ladder_set_param(&f, BK_LADDER_RESONANCE, 1.0f);
    bk_ladder_set_param(&f, BK_LADDER_CUTOFF, 1000.0f);
    bk_ladder_tick(&f, 0.5f);
    float peak = 0.0f;
    for (int i = 0; i < 48000; i++) {
        float y = bk_ladder_tick(&f, 0.0f);
        if (i > 24000) peak = fmaxf(peak, fabsf(y));
    }
    CHECK(peak > 0.05f, "ladder self-oscillation, late peak %g", peak);
}

static void test_delay(void) {
    const float sr = 44100.0f;
    size_t size = bk_delay_memory_size(sr, 1.0f);
    void *mem = calloc(1, size);
    bk_delay d;
    CHECK(bk_delay_init(&d, sr, mem, size) == BK_OK, "delay init");
    CHECK(fabsf(bk_delay_max_time(&d) - 1.0f) < 0.001f, "delay max time %g", bk_delay_max_time(&d));

    bk_delay_set_param(&d, BK_DELAY_TIME, 0.1f);
    bk_delay_set_param(&d, BK_DELAY_FEEDBACK, 0.0f);
    bk_delay_set_param(&d, BK_DELAY_TONE, 20000.0f);
    bk_delay_set_param(&d, BK_DELAY_MIX, 1.0f);
    int peak_at = -1;
    float peak = 0.0f;
    for (int i = 0; i < 8820; i++) {
        float y = bk_delay_tick(&d, i == 0 ? 1.0f : 0.0f);
        if (fabsf(y) > peak) { peak = fabsf(y); peak_at = i; }
    }
    CHECK(abs(peak_at - 4410) <= 3, "delay echo at %d, want 4410", peak_at);

    /* Requests beyond the provided memory clamp to it. */
    bk_delay_set_param(&d, BK_DELAY_TIME, 4.0f);
    CHECK(bk_delay_get_param(&d, BK_DELAY_TIME) == 4.0f, "delay keeps requested time");
    CHECK(d.target_len <= (double)d.buf_len, "delay clamps to buffer");

    /* Feedback produces a second repeat. */
    bk_delay_set_param(&d, BK_DELAY_TIME, 0.05f);
    bk_delay_set_param(&d, BK_DELAY_FEEDBACK, 0.8f);
    bk_delay_reset(&d);
    float second = 0.0f;
    for (int i = 0; i < 6000; i++) {
        float y = bk_delay_tick(&d, i == 0 ? 1.0f : 0.0f);
        if (i > 4000 && i < 4600) second = fmaxf(second, fabsf(y));
    }
    CHECK(second > 0.3f, "delay second repeat %g", second);
    free(mem);
}

static void test_plate(void) {
    const float sr = 48000.0f;
    size_t size = bk_plate_memory_size(sr);
    void *mem = malloc(size);
    bk_plate p;
    CHECK(bk_plate_init(&p, sr, mem, size) == BK_OK, "plate init");
    bk_plate_set_param(&p, BK_PLATE_MIX, 1.0f);

    double tail_l = 0.0, tail_r = 0.0, diff = 0.0;
    for (int i = 0; i < 48000; i++) {
        float l = (i == 0) ? 1.0f : 0.0f, r = l;
        bk_plate_tick(&p, &l, &r);
        if (i > 24000) { tail_l += l * l; tail_r += r * r; diff += (l - r) * (l - r); }
    }
    CHECK(tail_l > 1e-6 && tail_r > 1e-6, "plate tail after 0.5 s: %g %g", tail_l, tail_r);
    CHECK(diff > 0.5 * (tail_l + tail_r) * 0.5, "plate stereo decorrelation");

    /* Longer decay → more tail energy. */
    double e[2];
    for (int k = 0; k < 2; k++) {
        bk_plate_set_param(&p, BK_PLATE_DECAY, k ? 1.0f : 0.3f);
        bk_plate_reset(&p);
        e[k] = 0.0;
        for (int i = 0; i < 48000; i++) {
            float l = (i == 0) ? 1.0f : 0.0f, r = l;
            bk_plate_tick(&p, &l, &r);
            if (i > 12000) e[k] += l * l;
        }
    }
    CHECK(e[1] > 10.0 * e[0], "plate decay: %g vs %g", e[1], e[0]);
    free(mem);
}

/* set_param memoizes and recomputes only what a param affects: the
 * resulting state must depend only on the final param values. Unit A
 * gets each value once; unit B gets other values first, then the same
 * finals in reverse order, each repeated. Both must render the same. */
static void test_set_param_memo(void) {
    const float sr = 48000.0f;
    const int n = 4096;
    enum { MAXP = 8 };
    float *in[MAXP], *oa[MAXP], *ob[MAXP];
    for (int c = 0; c < MAXP; c++) {
        in[c] = (float *)malloc((size_t)n * sizeof(float));
        oa[c] = (float *)calloc((size_t)n, sizeof(float));
        ob[c] = (float *)calloc((size_t)n, sizeof(float));
        for (int i = 0; i < n; i++) in[c][i] = 0.5f * bk_test_noise();
    }
    for (int k = 0; k < bk_unit_count(); k++) {
        const bk_unit_class *cls = bk_unit_at(k);
        void *a = bk_unit_new(cls, sr), *b = bk_unit_new(cls, sr);
        if (!a || !b) { CHECK(0, "%s: alloc", cls->id); bk_unit_free(a); bk_unit_free(b); continue; }
        const int np = cls->num_params;
        for (int i = 0; i < np; i++) {
            const bk_param_info *p = &cls->params[i];
            float other = p->min + 0.83f * (p->max - p->min);
            cls->set_param(b, i, other);
            cls->set_param(b, i, p->max);
        }
        for (int i = 0; i < np; i++) {
            const bk_param_info *p = &cls->params[i];
            cls->set_param(a, i, p->min + 0.37f * (p->max - p->min));
        }
        for (int i = np - 1; i >= 0; i--) {
            const bk_param_info *p = &cls->params[i];
            for (int r = 0; r < 3; r++) cls->set_param(b, i, p->min + 0.37f * (p->max - p->min));
        }
        for (int i = 0; i < np; i++)
            CHECK(cls->get_param(a, i) == cls->get_param(b, i), "%s.%s: memo value",
                  cls->id, cls->params[i].id);
        cls->reset(a);
        cls->reset(b);
        if (cls->note_on) { cls->note_on(a, 220.0f, 0.8f); cls->note_on(b, 220.0f, 0.8f); }
        cls->process(a, cls->num_inputs ? (const float *const *)in : NULL, oa, n);
        cls->process(b, cls->num_inputs ? (const float *const *)in : NULL, ob, n);
        int same = 1;
        for (int c = 0; c < cls->num_outputs; c++)
            if (memcmp(oa[c], ob[c], (size_t)n * sizeof(float)) != 0) same = 0;
        CHECK(same, "%s: output depends on set_param history", cls->id);

        /* Re-setting the current values mid-stream changes nothing. */
        for (int i = 0; i < np; i++) cls->set_param(b, i, cls->get_param(b, i));
        cls->process(a, cls->num_inputs ? (const float *const *)in : NULL, oa, n);
        cls->process(b, cls->num_inputs ? (const float *const *)in : NULL, ob, n);
        same = 1;
        for (int c = 0; c < cls->num_outputs; c++)
            if (memcmp(oa[c], ob[c], (size_t)n * sizeof(float)) != 0) same = 0;
        CHECK(same, "%s: re-setting a param to its value changed the output", cls->id);
        bk_unit_free(a);
        bk_unit_free(b);
    }
    for (int c = 0; c < MAXP; c++) { free(in[c]); free(oa[c]); free(ob[c]); }
}

/* Batch test entry points (tests/test_<batch>.c). */
void test_buffer(void);
void test_stereo_utils(void);
void test_chord_instruments(void);
void test_harmony(void);
void test_poly(void);
void test_patch(void);
void test_modsources(void);
void test_envelopes(void);
void test_distortion(void);
void test_drums(void);
void test_dynamics(void);
void test_filters(void);
void test_modfx(void);
void test_reverbs(void);
void test_voices(void);
void test_sampler(void);
void test_mixer(void);
void test_meters(void);
void test_events(void);
void test_sidechain(void);
void test_sequence(void);
void test_engine(void);
void test_sfx(void);
void test_motif(void);
void test_json(void);
void test_library(void);

int main(void) {
    test_helpers();
    test_registry();
    test_set_param_memo();
    test_osc();
    test_ladder();
    test_delay();
    test_plate();
    test_buffer();
    test_stereo_utils();
    test_chord_instruments();
    test_harmony();
    test_poly();
    test_patch();
    test_modsources();
    test_envelopes();
    test_distortion();
    test_drums();
    test_dynamics();
    test_filters();
    test_modfx();
    test_reverbs();
    test_voices();
    test_sampler();
    test_mixer();
    test_meters();
    test_events();
    test_sidechain();
    test_sequence();
    test_engine();
    test_sfx();
    test_motif();
    test_json();
    test_library();
    printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
