/*
 * Generic contract checks applied to every unit. See test.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
/* The standalone main/counters in test.h belong to the batch file only. */
#undef BK_TEST_STANDALONE
#include "test.h"

static const float k_rates[] = { 22050.0f, 44100.0f, 48000.0f, 96000.0f, 192000.0f };
#define NUM_RATES ((int)(sizeof(k_rates) / sizeof(k_rates[0])))

/* Deterministic white noise in [-1, 1]. */
static unsigned int g_rng = 12345u;
float bk_test_noise(void) {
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
    CHECK(bk_unit_find(cls->id) == NULL || bk_unit_find(cls->id) == cls,
          "%s: id clashes with another registered unit", cls->id);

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
            for (int i = 0; i < b.frames; i++) b.in[c][i] = 0.5f * bk_test_noise();
        run(cls, u, &b);
        float peak = out_peak(cls, &b);
        CHECK(peak < 8.0f, "%s @ %.0f Hz config %d: peak %g", cls->id, sr, cfg, peak);
    }
    io_free(&b);
}

/* Effects must fall silent after reset when fed silence. */
static void check_reset(const bk_unit_class *cls, void *u) {
    if (cls->num_inputs == 0 || (cls->flags & BK_UNIT_SELF_NOISE)) return;
    io_bufs b = io_alloc(4096);
    for (int i = 0; i < cls->num_params; i++) cls->set_param(u, i, cls->params[i].def);
    for (int c = 0; c < 2; c++)
        for (int i = 0; i < b.frames; i++) b.in[c][i] = bk_test_noise();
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


/* Units that take notes must respond to them without blowing up. */
static void check_notes(const bk_unit_class *cls, void *u, float sr) {
    if (!cls->note_on) {
        CHECK(cls->note_off == NULL, "%s: note_off without note_on", cls->id);
        return;
    }
    io_bufs b = io_alloc((int)(sr / 4));
    for (int i = 0; i < cls->num_params; i++) cls->set_param(u, i, cls->params[i].def);
    cls->reset(u);
    float freqs[3] = { 55.0f, 440.0f, 3520.0f };
    for (int k = 0; k < 3; k++) {
        cls->note_on(u, freqs[k], k == 0 ? 0.2f : 1.0f);
        run(cls, u, &b);
        float peak = out_peak(cls, &b);
        CHECK(peak < 8.0f, "%s: note %g Hz peak %g", cls->id, freqs[k], peak);
        if (cls->note_off) cls->note_off(u);
        run(cls, u, &b);
        CHECK(out_peak(cls, &b) < 8.0f, "%s: after note_off", cls->id);
    }
    io_free(&b);
}

/* Same seed → identical output after reset; seeding is repeatable. */
static void check_seed(const bk_unit_class *cls, void *u, float sr) {
    if (!cls->seed) return;
    io_bufs a = io_alloc((int)(sr / 2)), b = io_alloc((int)(sr / 2));
    for (int i = 0; i < cls->num_params; i++) cls->set_param(u, i, cls->params[i].def);
    for (int c = 0; c < 2; c++)
        for (int i = 0; i < a.frames; i++) a.in[c][i] = b.in[c][i] = 0.5f * bk_test_noise();
    io_bufs *runs[2] = { &a, &b };
    for (int k = 0; k < 2; k++) {
        cls->seed(u, 1234u);
        cls->reset(u);
        if (cls->note_on) cls->note_on(u, 220.0f, 1.0f);
        run(cls, u, runs[k]);
    }
    int same = 1;
    for (int c = 0; c < cls->num_outputs; c++)
        if (memcmp(a.out[c], b.out[c], (size_t)a.frames * sizeof(float)) != 0) same = 0;
    CHECK(same, "%s: same seed must give identical output", cls->id);

    /* Seed 0 selects the default: matches a freshly initialized unit. */
    void *fresh = bk_unit_new(cls, sr);
    for (int i = 0; i < cls->num_params; i++) cls->set_param(fresh, i, cls->params[i].def);
    cls->reset(fresh);
    if (cls->note_on) cls->note_on(fresh, 220.0f, 1.0f);
    run(cls, fresh, &a);
    cls->seed(u, 0u);
    cls->reset(u);
    if (cls->note_on) cls->note_on(u, 220.0f, 1.0f);
    run(cls, u, &b);
    same = 1;
    for (int c = 0; c < cls->num_outputs; c++)
        if (memcmp(a.out[c], b.out[c], (size_t)a.frames * sizeof(float)) != 0) same = 0;
    CHECK(same, "%s: seed 0 must select the default seed", cls->id);
    bk_unit_free(fresh);
    io_free(&a);
    io_free(&b);
}

void bk_test_unit_class(const bk_unit_class *cls) {
    check_metadata(cls);
    for (int r = 0; r < NUM_RATES; r++) {
        float sr = k_rates[r];
        void *u = bk_unit_new(cls, sr);
        CHECK(u != NULL, "%s: bk_unit_new @ %.0f", cls->id, sr);
        if (!u) continue;
        check_params(cls, u);
        check_stability(cls, u, sr);
        check_reset(cls, u);
        check_notes(cls, u, sr);
        check_seed(cls, u, sr);
        check_memory_errors(cls, sr);
        bk_unit_free(u);
    }
}
