/*
 * Generic contract checks applied to every unit. See test.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
/* The standalone main/counters in test.h belong to the batch file only. */
#undef BK_TEST_STANDALONE
#include "test.h"

/* Most ports any unit may have (multi-output modulation sources). */
#define BK_TEST_MAX_PORTS 8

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
    float *in[BK_TEST_MAX_PORTS], *out[BK_TEST_MAX_PORTS];
    int frames;
} io_bufs;

static io_bufs io_alloc(int frames) {
    io_bufs b;
    b.frames = frames;
    for (int c = 0; c < BK_TEST_MAX_PORTS; c++) {
        b.in[c] = (float *)calloc((size_t)frames, sizeof(float));
        b.out[c] = (float *)calloc((size_t)frames, sizeof(float));
    }
    return b;
}

static void io_free(io_bufs *b) {
    for (int c = 0; c < BK_TEST_MAX_PORTS; c++) { free(b->in[c]); free(b->out[c]); }
}

static void run(const bk_unit_class *cls, void *u, io_bufs *b) {
    cls->process(u, (const float *const *)b->in, b->out, b->frames);
}

/* Max |sample| over the outputs, or INFINITY if any sample is not finite. */
/* Max |sample| over the outputs, or INFINITY if any sample is not
 * finite. Control outputs are scaled by their declared extent, so a
 * semitone output at ±12 counts as 1 like an audio sample at ±1. */
static float out_peak(const bk_unit_class *cls, const io_bufs *b) {
    float peak = 0.0f;
    for (int c = 0; c < cls->num_outputs; c++) {
        const bk_port_info *p = bk_unit_output(cls, c);
        float scale = 1.0f;
        if (p && p->kind == BK_PORT_CONTROL) {
            float extent = fmaxf(fabsf(p->min), fabsf(p->max));
            if (extent > 0.0f) scale = 1.0f / extent;
        }
        for (int i = 0; i < b->frames; i++) {
            float v = b->out[c][i];
            if (!isfinite(v)) return INFINITY;
            if (fabsf(v) * scale > peak) peak = fabsf(v) * scale;
        }
    }
    return peak;
}

/* ── Generic checks ───────────────────────────────────────────────── */

static void check_metadata(const bk_unit_class *cls) {
    CHECK(cls->id && cls->id[0], "unit without id");
    CHECK(cls->name && cls->name[0], "%s: no name", cls->id);
    CHECK(cls->category && cls->category[0], "%s: no category", cls->id);
    CHECK(cls->description && cls->description[0], "%s: no description", cls->id);
    CHECK(cls->num_outputs >= 1 && cls->num_outputs <= BK_TEST_MAX_PORTS, "%s: outputs", cls->id);
    CHECK(cls->num_inputs >= 0 && cls->num_inputs <= BK_TEST_MAX_PORTS, "%s: inputs", cls->id);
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

static void check_ports(const bk_unit_class *cls) {
    for (int dir = 0; dir < 2; dir++) {
        int n = dir ? cls->num_outputs : cls->num_inputs;
        for (int i = 0; i < n; i++) {
            const bk_port_info *p = dir ? bk_unit_output(cls, i) : bk_unit_input(cls, i);
            CHECK(p && p->id && p->id[0] && p->name && p->unit && p->description,
                  "%s: %s port %d incomplete", cls->id, dir ? "output" : "input", i);
            if (!p) continue;
            CHECK(p->min < p->max, "%s.%s: port range", cls->id, p->id);
            CHECK(p->kind == BK_PORT_AUDIO || p->kind == BK_PORT_CONTROL ||
                  (p->kind == BK_PORT_KEY && !dir && i >= bk_unit_main_inputs(cls)),
                  "%s.%s: port kind", cls->id, p->id);
        }
    }
    CHECK(bk_unit_output(cls, cls->num_outputs) == NULL, "%s: output index guard", cls->id);
}

/* Normalized <-> real round trip and modulation clamping. */
static void check_normalized(const bk_unit_class *cls) {
    for (int i = 0; i < cls->num_params; i++) {
        const bk_param_info *p = &cls->params[i];
        CHECK(bk_param_from_normalized(p, 0.0f) == p->min ||
              p->curve == BK_CURVE_LOG, "%s.%s: norm 0", cls->id, p->id);
        CHECK(bk_param_from_normalized(p, 1.0f) == p->max, "%s.%s: norm 1", cls->id, p->id);
        float n = bk_param_to_normalized(p, p->def);
        float back = bk_param_from_normalized(p, n);
        float tol = (p->type == BK_PARAM_FLOAT) ? 1e-3f * (fabsf(p->def) + 1e-3f * (p->max - p->min)) : 0.0f;
        CHECK(fabsf(back - p->def) <= tol, "%s.%s: round trip %g -> %g -> %g", cls->id, p->id,
              p->def, n, back);
        CHECK(bk_param_modulate(p, p->def, 10.0f) == p->max, "%s.%s: modulate clamps up", cls->id, p->id);
        float lo = bk_param_modulate(p, p->def, -10.0f);
        CHECK(lo >= p->min && lo <= p->min + 1e-3f * (p->max - p->min) + 1e-6f,
              "%s.%s: modulate clamps down (%g)", cls->id, p->id, lo);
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

/* Control outputs must stay inside their declared range (audio outputs
 * are only nominally bounded and are covered by the peak check). */
static void check_output_ranges(const bk_unit_class *cls, const io_bufs *b, int cfg) {
    for (int c = 0; c < cls->num_outputs; c++) {
        const bk_port_info *p = bk_unit_output(cls, c);
        if (p->kind != BK_PORT_CONTROL) continue;
        float slack = 1e-3f * (p->max - p->min);
        float lo = INFINITY, hi = -INFINITY;
        for (int i = 0; i < b->frames; i++) {
            lo = fminf(lo, b->out[c][i]);
            hi = fmaxf(hi, b->out[c][i]);
        }
        CHECK(lo >= p->min - slack && hi <= p->max + slack,
              "%s.%s config %d: range %g..%g outside %g..%g", cls->id, p->id, cfg,
              lo, hi, p->min, p->max);
    }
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
        for (int c = 0; c < BK_TEST_MAX_PORTS; c++)
            for (int i = 0; i < b.frames; i++) b.in[c][i] = 0.5f * bk_test_noise();
        run(cls, u, &b);
        float peak = out_peak(cls, &b);
        CHECK(peak < 8.0f, "%s @ %.0f Hz config %d: peak %g", cls->id, sr, cfg, peak);
        CHECK(isfinite(peak), "%s @ %.0f Hz config %d: not finite", cls->id, sr, cfg);
        check_output_ranges(cls, &b, cfg);
    }
    io_free(&b);
}

/* Effects must fall silent after reset when fed silence. */
static void check_reset(const bk_unit_class *cls, void *u) {
    if (cls->num_inputs == 0 || (cls->flags & BK_UNIT_SELF_NOISE)) return;
    io_bufs b = io_alloc(4096);
    for (int i = 0; i < cls->num_params; i++) cls->set_param(u, i, cls->params[i].def);
    for (int c = 0; c < BK_TEST_MAX_PORTS; c++)
        for (int i = 0; i < b.frames; i++) b.in[c][i] = bk_test_noise();
    run(cls, u, &b);
    cls->reset(u);
    for (int c = 0; c < BK_TEST_MAX_PORTS; c++) memset(b.in[c], 0, (size_t)b.frames * sizeof(float));
    run(cls, u, &b);
    CHECK(out_peak(cls, &b) == 0.0f, "%s: silent after reset", cls->id);
    io_free(&b);
}

static void check_memory_errors(const bk_unit_class *cls, float sr) {
    if (!cls->memory_size) return;
    size_t need = cls->memory_size(cls, sr);
    CHECK(need > 0, "%s: memory_size", cls->id);
    void *u = calloc(1, cls->state_size);
    void *mem = calloc(1, need);
    CHECK(cls->init(cls, u, sr, NULL, need) == BK_ERR_ARGUMENT, "%s: NULL memory", cls->id);
    CHECK(cls->init(cls, u, sr, mem, 4) == BK_ERR_MEMORY_SIZE, "%s: tiny memory", cls->id);
    CHECK(cls->init(cls, u, sr, mem, need) == BK_OK, "%s: exact memory", cls->id);
    CHECK(cls->init(cls, u, 0.0f, mem, need) == BK_ERR_ARGUMENT, "%s: zero rate", cls->id);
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
        check_output_ranges(cls, &b, 100 + k);
        if (cls->note_off) cls->note_off(u, freqs[k]);
        run(cls, u, &b);
        CHECK(out_peak(cls, &b) < 8.0f, "%s: after note_off", cls->id);
    }
    io_free(&b);
}

/* Note contract (see bk_unit_class.note_off): a note_off for a note
 * that is not playing is ignored. Plays `n` events on a fresh unit at
 * default params, rendering a segment after each, and fills `out` with
 * all output channels of all segments. Events: hz > 0 is note_on(hz),
 * hz < 0 is note_off(-hz). */
#define NC_SEGMENTS 4
static void note_script(const bk_unit_class *cls, void *u, const float *ev, int n,
                        io_bufs *b, float *out) {
    for (int i = 0; i < cls->num_params; i++) cls->set_param(u, i, cls->params[i].def);
    if (cls->seed) cls->seed(u, 0u);
    cls->reset(u);
    g_rng = 777u;
    int pos = 0;
    for (int e = 0; e < NC_SEGMENTS; e++) {
        if (e < n) {
            if (ev[e] > 0.0f) cls->note_on(u, ev[e], 0.8f);
            else if (ev[e] < 0.0f && cls->note_off) cls->note_off(u, -ev[e]);
        }
        for (int c = 0; c < BK_TEST_MAX_PORTS; c++)
            for (int i = 0; i < b->frames; i++) b->in[c][i] = 0.5f * bk_test_noise();
        run(cls, u, b);
        for (int c = 0; c < cls->num_outputs; c++) {
            memcpy(out + pos, b->out[c], (size_t)b->frames * sizeof(float));
            pos += b->frames;
        }
    }
}

static void check_note_contract(const bk_unit_class *cls, void *u, float sr) {
    if (!cls->note_on || !cls->note_off) return;
    io_bufs b = io_alloc((int)(sr / 16));
    size_t len = (size_t)NC_SEGMENTS * (size_t)cls->num_outputs * (size_t)b.frames;
    float *x = (float *)calloc(len, sizeof(float)), *y = (float *)calloc(len, sizeof(float));
    unsigned int saved_rng = g_rng;

    /* (a) note_off for a note that is not playing changes nothing. */
    const float a1[] = { 220.0f, 0.0f, 0.0f, 0.0f };
    const float a2[] = { 220.0f, -330.0f, 0.0f, 0.0f };
    note_script(cls, u, a1, 4, &b, x);
    note_script(cls, u, a2, 4, &b, y);
    CHECK(memcmp(x, y, len * sizeof(float)) == 0,
          "%s @ %.0f: note_off(330) must not release note 220", cls->id, sr);

    /* (b) legato: note_on(new), then note_off(old) keeps the new note.
     * Polyphonic units legitimately release the old voice instead. */
    if (!(cls->flags & BK_UNIT_POLYPHONIC)) {
        const float b1[] = { 220.0f, 330.0f, 0.0f, 0.0f };
        const float b2[] = { 220.0f, 330.0f, -220.0f, 0.0f };
        note_script(cls, u, b1, 4, &b, x);
        note_script(cls, u, b2, 4, &b, y);
        CHECK(memcmp(x, y, len * sizeof(float)) == 0,
              "%s @ %.0f: legato note_off(220) must not release note 330", cls->id, sr);
    }

    g_rng = saved_rng;
    free(x);
    free(y);
    io_free(&b);
}

/* A unit reporting activity must go idle after its notes end. */
static void check_active(const bk_unit_class *cls, void *u, float sr) {
    if (!cls->active) return;
    for (int i = 0; i < cls->num_params; i++) cls->set_param(u, i, cls->params[i].def);
    cls->reset(u);
    io_bufs b = io_alloc((int)sr);
    if (cls->note_on) {
        cls->note_on(u, 220.0f, 1.0f);
        run(cls, u, &b);
        if (cls->note_off) cls->note_off(u, 220.0f);
    }
    for (int s = 0; s < 20; s++) run(cls, u, &b);  /* 20 s of silence */
    CHECK(!cls->active(u), "%s: still active 20 s after note_off", cls->id);
    io_free(&b);
}

/* Same seed → identical output after reset; seeding is repeatable. */
static void check_seed(const bk_unit_class *cls, void *u, float sr) {
    if (!cls->seed) return;
    io_bufs a = io_alloc((int)(sr / 2)), b = io_alloc((int)(sr / 2));
    for (int i = 0; i < cls->num_params; i++) cls->set_param(u, i, cls->params[i].def);
    for (int c = 0; c < BK_TEST_MAX_PORTS; c++)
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

/* Events and transport: sample-placed notes and params, all notes off,
 * and odd transports must leave the output finite and bounded. */
static void check_events(const bk_unit_class *cls, void *u, float sr) {
    io_bufs b = io_alloc((int)(sr / 10.0f));
    for (int c = 0; c < BK_TEST_MAX_PORTS; c++)
        for (int i = 0; i < b.frames; i++) b.in[c][i] = 0.3f * bk_test_noise();
    bk_event ev[6];
    int n = 0;
    if (cls->note_on) {
        ev[n++] = (bk_event){ 7, BK_EVENT_NOTE_ON, 0, 0, 220.0f, 0.9f, 0.0f, 0.0f };
        ev[n++] = (bk_event){ 900, BK_EVENT_NOTE_ON, 0, 0, 330.0f, 0.5f, 0.0f, 0.0f };
        ev[n++] = (bk_event){ 1500, BK_EVENT_NOTE_OFF, 0, 0, 220.0f, 0.0f, 0.0f, 0.0f };
    }
    if (cls->num_params > 0)
        ev[n++] = (bk_event){ 2000, BK_EVENT_PARAM, 0, cls->num_params - 1,
                              cls->params[cls->num_params - 1].max, 0.0f, 0.0f, 0.0f };
    ev[n++] = (bk_event){ 3000, BK_EVENT_ALL_NOTES_OFF, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f };
    static const bk_transport tps[3] = {
        { 120.0, 0.0, 1, 4, 4, NULL }, { 300.0, 1e6 + 0.37, 1, 7, 8, NULL }, { 20.0, -3.0, 0, 0, 0, NULL } };
    for (int k = 0; k < 3; k++) {
        bk_unit_process_events(cls, u, (const float *const *)b.in, b.out, b.frames, ev, n, &tps[k]);
        float peak = out_peak(cls, &b);
        CHECK(isfinite(peak) && peak < 8.0f, "%s: events / transport %d: peak %g", cls->id, k, peak);
    }
    for (int i = 0; i < cls->num_params; i++) cls->set_param(u, i, cls->params[i].def);
    cls->reset(u);
    io_free(&b);
}

/* The meter hook: kinds valid, every meter readable, NULL past the end. */
static void check_meters(const bk_unit_class *cls, void *u) {
    if (!cls->meter) return;
    int n = 0;
    for (; n < 16; n++) {
        bk_meter_kind kind = (bk_meter_kind)-1;
        void *m = cls->meter(u, n, &kind);
        if (!m) break;
        bk_meter_stamp st;
        if (kind == BK_METER_LEVEL) {
            bk_level_reading r;
            bk_stereo_reading s;
            bk_level_meter_read((const bk_level_meter *)m, &st, &r);
            bk_level_meter_read_stereo((const bk_level_meter *)m, &st, &s);
            CHECK(r.peak[0] >= BK_METER_FLOOR_DB && isfinite(r.rms[1]) && s.correlation >= -1.0f &&
                  s.correlation <= 1.0f, "%s: level meter %d", cls->id, n);
        } else if (kind == BK_METER_LOUDNESS) {
            bk_loudness_reading r;
            bk_loudness_meter_read((const bk_loudness_meter *)m, &st, &r);
            CHECK(r.momentary >= BK_METER_FLOOR_DB && isfinite(r.integrated), "%s: loudness meter %d", cls->id, n);
        } else if (kind == BK_METER_GAIN_REDUCTION) {
            bk_dynamics_reading r;
            bk_gr_meter_read((const bk_gr_meter *)m, &st, &r);
            CHECK(r.gain_reduction <= 0.0f && r.max_gain_reduction <= r.gain_reduction + 1e-6f &&
                  isfinite(r.max_gain_reduction), "%s: gain reduction meter %d", cls->id, n);
        } else {
            CHECK(0, "%s: meter %d has an unknown kind", cls->id, n);
        }
    }
    CHECK(n < 16, "%s: meter hook never ends", cls->id);
}

void bk_test_unit_class(const bk_unit_class *cls) {
    check_metadata(cls);
    check_ports(cls);
    check_normalized(cls);
    for (int r = 0; r < NUM_RATES; r++) {
        float sr = k_rates[r];
        void *u = bk_unit_new(cls, sr);
        CHECK(u != NULL, "%s: bk_unit_new @ %.0f", cls->id, sr);
        if (!u) continue;
        check_params(cls, u);
        check_stability(cls, u, sr);
        check_reset(cls, u);
        check_notes(cls, u, sr);
        check_note_contract(cls, u, sr);
        check_seed(cls, u, sr);
        if (r == 1) check_active(cls, u, sr);
        check_meters(cls, u);
        if (r == 2) check_events(cls, u, sr);
        check_memory_errors(cls, sr);
        bk_unit_free(u);
    }
}
