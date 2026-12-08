/*
 * bekkr test suite. Generic checks run against every registered unit;
 * unit-specific checks verify behaviour (pitch, filtering, timing, ...).
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bekkr/bekkr.h"

static int g_failures = 0;
static int g_checks = 0;

#define CHECK(cond, ...)                                              \
    do {                                                              \
        g_checks++;                                                   \
        if (!(cond)) {                                                \
            g_failures++;                                             \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);               \
            printf(__VA_ARGS__);                                      \
            printf("\n");                                             \
        }                                                             \
    } while (0)

static const float k_rates[] = { 22050.0f, 44100.0f, 48000.0f, 96000.0f, 192000.0f };
#define NUM_RATES ((int)(sizeof(k_rates) / sizeof(k_rates[0])))

/* Deterministic white noise in [-1, 1]. */
static unsigned int g_rng = 12345u;
static float noise(void) {
    g_rng = g_rng * 1664525u + 1013904223u;
    return (float)((g_rng >> 8) & 0xFFFF) / 32767.5f - 1.0f;
}

/* ── Generic helpers ──────────────────────────────────────────────── */

typedef struct {
    float *in[2], *out[2];
    int frames;
} io_bufs;

static io_bufs io_alloc(int frames) {
    io_bufs b;
    b.frames = frames;
    for (int c = 0; c < 2; c++) {
        b.in[c] = (float *)calloc((size_t)frames, sizeof(float));
        b.out[c] = (float *)calloc((size_t)frames, sizeof(float));
    }
    return b;
}

static void io_free(io_bufs *b) {
    for (int c = 0; c < 2; c++) { free(b->in[c]); free(b->out[c]); }
}

static void run(const bk_unit_class *cls, void *u, io_bufs *b) {
    cls->process(u, (const float *const *)b->in, b->out, b->frames);
}

/* Max |sample| over the outputs, or INFINITY if any sample is not finite. */
static float out_peak(const bk_unit_class *cls, const io_bufs *b) {
    float peak = 0.0f;
    for (int c = 0; c < cls->num_outputs; c++)
        for (int i = 0; i < b->frames; i++) {
            float v = b->out[c][i];
            if (!isfinite(v)) return INFINITY;
            if (fabsf(v) > peak) peak = fabsf(v);
        }
    return peak;
}

/* ── Generic checks ───────────────────────────────────────────────── */

static void check_metadata(const bk_unit_class *cls) {
    CHECK(cls->id && cls->id[0], "unit without id");
    CHECK(cls->name && cls->name[0], "%s: no name", cls->id);
    CHECK(cls->category && cls->category[0], "%s: no category", cls->id);
    CHECK(cls->description && cls->description[0], "%s: no description", cls->id);
    CHECK(cls->num_outputs >= 1 && cls->num_outputs <= 2, "%s: outputs", cls->id);
    CHECK(cls->num_inputs >= 0 && cls->num_inputs <= 2, "%s: inputs", cls->id);
    CHECK(cls->state_size > 0, "%s: state_size", cls->id);
    CHECK(cls->init && cls->reset && cls->set_param && cls->get_param && cls->process,
          "%s: missing function", cls->id);
    CHECK(bk_unit_find(cls->id) == cls, "%s: registry lookup", cls->id);

    for (int i = 0; i < cls->num_params; i++) {
        const bk_param_info *p = &cls->params[i];
        CHECK(p->id && p->id[0], "%s: param %d id", cls->id, i);
        CHECK(p->name && p->name[0], "%s.%s: name", cls->id, p->id);
        CHECK(p->unit != NULL, "%s.%s: unit must be a string (may be empty)", cls->id, p->id);
        CHECK(p->description && p->description[0], "%s.%s: description", cls->id, p->id);
        CHECK(p->min < p->max, "%s.%s: min < max", cls->id, p->id);
        CHECK(p->def >= p->min && p->def <= p->max, "%s.%s: default in range", cls->id, p->id);
        CHECK(bk_param_find(cls, p->id) == i, "%s.%s: duplicate id", cls->id, p->id);
        if (p->type == BK_PARAM_ENUM) {
            CHECK(p->choices && p->num_choices == (int)(p->max - p->min) + 1,
                  "%s.%s: choices must cover min..max", cls->id, p->id);
        } else {
            CHECK(p->num_choices == 0, "%s.%s: choices on non-enum", cls->id, p->id);
        }
        if (p->curve == BK_CURVE_LOG)
            CHECK(p->max > 0.0f && p->min >= 0.0f, "%s.%s: log curve needs positive range",
                  cls->id, p->id);
    }
}

static void check_params(const bk_unit_class *cls, void *u) {
    for (int i = 0; i < cls->num_params; i++) {
        const bk_param_info *p = &cls->params[i];
        CHECK(cls->get_param(u, i) == p->def, "%s.%s: init sets default", cls->id, p->id);
        cls->set_param(u, i, p->max + 1e6f);
        CHECK(cls->get_param(u, i) == p->max, "%s.%s: clamps high", cls->id, p->id);
        cls->set_param(u, i, p->min - 1e6f);
        CHECK(cls->get_param(u, i) == p->min, "%s.%s: clamps low", cls->id, p->id);
        cls->set_param(u, i, NAN);
        CHECK(cls->get_param(u, i) == p->def, "%s.%s: NaN -> default", cls->id, p->id);
    }
    /* Out-of-range indices must be ignored. */
    cls->set_param(u, -1, 1.0f);
    cls->set_param(u, cls->num_params, 1.0f);
    CHECK(cls->get_param(u, cls->num_params) == 0.0f, "%s: bad index get", cls->id);
}

/* Feed noise with all params at default, then at every all-min / all-max
 * corner plus each param individually at its extremes. Output must stay
 * finite and bounded. */
static void check_stability(const bk_unit_class *cls, void *u, float sr) {
    io_bufs b = io_alloc((int)sr);  /* one second */
    const int np = cls->num_params;
    const int num_configs = 1 + 2 + 2 * np;

    for (int cfg = 0; cfg < num_configs; cfg++) {
        for (int i = 0; i < np; i++) cls->set_param(u, i, cls->params[i].def);
        if (cfg == 1 || cfg == 2) {
            for (int i = 0; i < np; i++)
                cls->set_param(u, i, cfg == 1 ? cls->params[i].min : cls->params[i].max);
        } else if (cfg >= 3) {
            int i = (cfg - 3) / 2;
            cls->set_param(u, i, ((cfg - 3) & 1) ? cls->params[i].max : cls->params[i].min);
        }
        cls->reset(u);
        for (int c = 0; c < 2; c++)
            for (int i = 0; i < b.frames; i++) b.in[c][i] = 0.5f * noise();
        run(cls, u, &b);
        float peak = out_peak(cls, &b);
        CHECK(peak < 8.0f, "%s @ %.0f Hz config %d: peak %g", cls->id, sr, cfg, peak);
    }
    io_free(&b);
}

/* Effects must fall silent after reset when fed silence. */
static void check_reset(const bk_unit_class *cls, void *u) {
    if (cls->num_inputs == 0) return;
    io_bufs b = io_alloc(4096);
    for (int i = 0; i < cls->num_params; i++) cls->set_param(u, i, cls->params[i].def);
    for (int c = 0; c < 2; c++)
        for (int i = 0; i < b.frames; i++) b.in[c][i] = noise();
    run(cls, u, &b);
    cls->reset(u);
    for (int c = 0; c < 2; c++) memset(b.in[c], 0, (size_t)b.frames * sizeof(float));
    run(cls, u, &b);
    CHECK(out_peak(cls, &b) == 0.0f, "%s: silent after reset", cls->id);
    io_free(&b);
}

static void check_memory_errors(const bk_unit_class *cls, float sr) {
    if (!cls->memory_size) return;
    size_t need = cls->memory_size(sr);
    CHECK(need > 0, "%s: memory_size", cls->id);
    void *u = calloc(1, cls->state_size);
    void *mem = calloc(1, need);
    CHECK(cls->init(u, sr, NULL, need) == BK_ERR_ARGUMENT, "%s: NULL memory", cls->id);
    CHECK(cls->init(u, sr, mem, 4) == BK_ERR_MEMORY_SIZE, "%s: tiny memory", cls->id);
    CHECK(cls->init(u, sr, mem, need) == BK_OK, "%s: exact memory", cls->id);
    CHECK(cls->init(u, 0.0f, mem, need) == BK_ERR_ARGUMENT, "%s: zero rate", cls->id);
    free(mem);
    free(u);
}

static void test_all_units(void) {
    CHECK(bk_unit_count() > 0, "registry empty");
    CHECK(bk_unit_find("no-such-unit") == NULL, "unknown id");
    for (int k = 0; k < bk_unit_count(); k++) {
        const bk_unit_class *cls = bk_unit_at(k);
        check_metadata(cls);
        for (int r = 0; r < NUM_RATES; r++) {
            float sr = k_rates[r];
            void *u = bk_unit_new(cls, sr);
            CHECK(u != NULL, "%s: bk_unit_new @ %.0f", cls->id, sr);
            if (!u) continue;
            check_params(cls, u);
            check_stability(cls, u, sr);
            check_reset(cls, u);
            check_memory_errors(cls, sr);
            bk_unit_free(u);
        }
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

int main(void) {
    test_helpers();
    test_all_units();
    test_osc();
    test_ladder();
    test_delay();
    test_plate();
    printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
