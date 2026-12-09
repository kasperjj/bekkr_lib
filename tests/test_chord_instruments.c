/*
 * Tests for the chord instruments (pad, bell, noise chord), their voice
 * patches, the units they introduced (morph_osc, fm_osc, resonator) and
 * chord following.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "test.h"
#include "bekkr/bekkr.h"
#include "bekkr/chord_instruments.h"
#include "bekkr/fm_osc.h"
#include "bekkr/morph_osc.h"
#include "bekkr/patch.h"
#include "bekkr/poly.h"
#include "bekkr/resonator.h"

#define SR 48000.0f

/* ── Helpers ──────────────────────────────────────────────────────── */

/* Render `frames` stereo frames of a poly into l/r (either may be NULL). */
static void render(const bk_unit_class *c, void *u, float *l, float *r, int frames) {
    float bl[512], br[512];
    for (int pos = 0; pos < frames; pos += 512) {
        int n = frames - pos < 512 ? frames - pos : 512;
        c->process(u, NULL, (float *[]){ bl, br }, n);
        if (l) memcpy(l + pos, bl, (size_t)n * sizeof(float));
        if (r) memcpy(r + pos, br, (size_t)n * sizeof(float));
    }
}

static float peak_of(const float *x, int n) {
    float p = 0.0f;
    for (int i = 0; i < n; i++) if (fabsf(x[i]) > p) p = fabsf(x[i]);
    return p;
}

static float rms_of(const float *x, int n) {
    double s = 0.0;
    for (int i = 0; i < n; i++) s += (double)x[i] * x[i];
    return n > 0 ? (float)sqrt(s / n) : 0.0f;
}

/* Frequency from upward zero crossings (linear interpolation) between
 * samples a and b. 0 if fewer than two crossings. */
static float zc_freq(const float *x, int a, int b) {
    double first = -1.0, last = -1.0;
    int count = 0;
    for (int i = a + 1; i < b; i++) {
        if (x[i - 1] < 0.0f && x[i] >= 0.0f) {
            double t = (i - 1) + (double)x[i - 1] / ((double)x[i - 1] - x[i]);
            if (first < 0.0) first = t;
            last = t;
            count++;
        }
    }
    if (count < 2) return 0.0f;
    return (float)((count - 1) * SR / (last - first));
}

/* ── Probe voice: logs note calls, outputs nothing ────────────────── */

typedef struct { int dummy; } probe;
typedef struct { char op; float f; } probe_ev;
static probe_ev g_ev[256];
static int g_nev;

static const bk_param_info k_probe_param[1] = {
    { "x", "X", "", "Unused.", BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
};
static bk_status pr_init(const bk_unit_class *c, void *u, float sr, void *m, size_t s) {
    (void)c; (void)sr; (void)m; (void)s; memset(u, 0, sizeof(probe)); return BK_OK;
}
static void pr_reset(void *u) { (void)u; }
static void pr_set(void *u, int p, float v) { (void)u; (void)p; (void)v; }
static float pr_get(const void *u, int p) { (void)u; (void)p; return 0.0f; }
static void pr_process(void *u, const float *const *in, float *const *out, int n) {
    (void)u; (void)in; memset(out[0], 0, (size_t)n * sizeof(float));
}
static void pr_on(void *u, float f, float v) {
    (void)u; (void)v; if (g_nev < 256) { g_ev[g_nev].op = '+'; g_ev[g_nev].f = f; g_nev++; }
}
static void pr_off(void *u, float f) {
    (void)u; if (g_nev < 256) { g_ev[g_nev].op = '-'; g_ev[g_nev].f = f; g_nev++; }
}
static const bk_unit_class k_probe = {
    .id = "chord_probe", .name = "Probe", .category = "test", .description = "Logs notes.",
    .num_outputs = 1, .num_params = 1, .params = k_probe_param, .state_size = sizeof(probe),
    .init = pr_init, .reset = pr_reset, .set_param = pr_set, .get_param = pr_get,
    .process = pr_process, .note_on = pr_on, .note_off = pr_off,
};

static int ev_touches(float hz) {
    for (int i = 0; i < g_nev; i++)
        if (fabsf(g_ev[i].f / hz - 1.0f) < 1e-4f) return 1;
    return 0;
}

/* ── Tests ────────────────────────────────────────────────────────── */

static void test_contracts(void) {
    bk_test_unit_class(&bk_morph_osc_class);
    bk_test_unit_class(&bk_fm_osc_class);
    bk_test_unit_class(&bk_resonator_class);

    const bk_unit_class *(*voices[3])(void) = {
        bk_pad_voice_build, bk_bell_voice_build, bk_noise_chord_voice_build };
    const bk_unit_class *(*insts[3])(void) = { bk_pad_build, bk_bell_build, bk_noise_chord_build };
    const int nparams[3] = { BK_PAD_NUM_PARAMS, BK_BELL_NUM_PARAMS, BK_NOISE_CHORD_NUM_PARAMS };
    for (int k = 0; k < 3; k++) {
        const bk_unit_class *v = voices[k]();
        CHECK(v != NULL, "voice %d build", k);
        if (v) {
            CHECK(v->num_params == nparams[k], "%s: %d params", v->id, v->num_params);
            CHECK(v->note_on && v->note_off && v->active, "%s: note hooks", v->id);
            bk_test_unit_class(v);
            bk_patch_class_free(v);
        }
        const bk_unit_class *p = insts[k]();
        CHECK(p != NULL, "instrument %d build", k);
        if (p) {
            CHECK(p->flags & BK_UNIT_POLYPHONIC, "%s: polyphonic", p->id);
            CHECK(bk_poly_param_index(p, BK_POLY_VOICES) == nparams[k], "%s: voice params first", p->id);
            bk_test_unit_class(p);
            bk_chord_instrument_free(p);
        }
    }
    bk_chord_instrument_free(NULL);
}

/* Param indices match the enums. */
static void test_param_layout(void) {
    const bk_unit_class *pad = bk_pad_build(), *bell = bk_bell_build(), *nc = bk_noise_chord_build();
    if (!pad || !bell || !nc) { CHECK(0, "build"); return; }
    CHECK(bk_param_find(pad, "shape") == BK_PAD_SHAPE && bk_param_find(pad, "detune") == BK_PAD_DETUNE &&
          bk_param_find(pad, "glide") == BK_PAD_GLIDE && bk_param_find(pad, "level") == BK_PAD_LEVEL &&
          bk_param_find(pad, "attack") == BK_PAD_ATTACK && bk_param_find(pad, "release") == BK_PAD_RELEASE,
          "pad param layout");
    CHECK(bk_param_find(bell, "ratio") == BK_BELL_RATIO && bk_param_find(bell, "index") == BK_BELL_INDEX &&
          bk_param_find(bell, "glide") == BK_BELL_GLIDE && bk_param_find(bell, "level") == BK_BELL_LEVEL &&
          bk_param_find(bell, "attack") == BK_BELL_ATTACK && bk_param_find(bell, "release") == BK_BELL_RELEASE,
          "bell param layout");
    CHECK(bk_param_find(nc, "q") == BK_NOISE_CHORD_Q && bk_param_find(nc, "glide") == BK_NOISE_CHORD_GLIDE &&
          bk_param_find(nc, "level") == BK_NOISE_CHORD_LEVEL &&
          bk_param_find(nc, "attack") == BK_NOISE_CHORD_ATTACK &&
          bk_param_find(nc, "release") == BK_NOISE_CHORD_RELEASE, "noise chord param layout");
    CHECK(fabsf(pad->params[BK_PAD_GLIDE].def - 0.045f) < 1e-6f, "pad glide default");
    CHECK(fabsf(pad->params[BK_PAD_SHAPE].def - 2.0f) < 1e-6f, "pad starts as saw");
    CHECK(fabsf(bell->params[BK_BELL_RATIO].def - 2.0f) < 1e-6f, "bell ratio default");
    bk_chord_instrument_free(pad);
    bk_chord_instrument_free(bell);
    bk_chord_instrument_free(nc);
}

/* The pure follower: voicings, inversions, lead. */
static void test_follower_notes(void) {
    bk_chord_follower f;
    int chord[8], out[8], n;

    /* I in C, close, octave 3: C3 E3 G3. */
    bk_chord_follower_init(&f);
    n = bk_chord_diatonic(0, BK_SCALE_MAJOR, 0, 3, 3, chord, 8);
    int m = bk_chord_follower_next(&f, chord, n, BK_VOICING_CLOSE, 0, 1, out, 8);
    CHECK(m == 3 && out[0] == 48 && out[1] == 52 && out[2] == 55, "I close: %d %d %d", out[0], out[1], out[2]);

    /* vi with lead: C and E are common tones and hold, G steps to A. */
    n = bk_chord_diatonic(0, BK_SCALE_MAJOR, 5, 3, 3, chord, 8);
    m = bk_chord_follower_next(&f, chord, n, BK_VOICING_CLOSE, 0, 1, out, 8);
    CHECK(m == 3 && out[0] == 48 && out[1] == 52 && out[2] == 57, "vi led: %d %d %d", out[0], out[1], out[2]);

    /* IV with lead: C holds, E→F, A holds. */
    n = bk_chord_diatonic(0, BK_SCALE_MAJOR, 3, 3, 3, chord, 8);
    m = bk_chord_follower_next(&f, chord, n, BK_VOICING_CLOSE, 0, 1, out, 8);
    CHECK(m == 3 && out[0] == 48 && out[1] == 53 && out[2] == 57, "IV led: %d %d %d", out[0], out[1], out[2]);

    /* V with lead: C→B, F→D, A→G (every voice by step). */
    n = bk_chord_diatonic(0, BK_SCALE_MAJOR, 4, 3, 3, chord, 8);
    m = bk_chord_follower_next(&f, chord, n, BK_VOICING_CLOSE, 0, 1, out, 8);
    CHECK(m == 3 && out[0] == 47 && out[1] == 50 && out[2] == 55, "V led: %d %d %d", out[0], out[1], out[2]);

    /* Without lead: the exact voicing of V (G3 B3 D4). */
    m = bk_chord_follower_next(&f, chord, n, BK_VOICING_CLOSE, 0, 0, out, 8);
    CHECK(m == 3 && out[0] == 55 && out[1] == 59 && out[2] == 62, "V parallel: %d %d %d", out[0], out[1], out[2]);

    /* First inversion of I: E3 G3 C4. Spread: C3 G3 E4 C5. */
    bk_chord_follower_init(&f);
    n = bk_chord_diatonic(0, BK_SCALE_MAJOR, 0, 3, 3, chord, 8);
    m = bk_chord_follower_next(&f, chord, n, BK_VOICING_CLOSE, 1, 0, out, 8);
    CHECK(m == 3 && out[0] == 52 && out[1] == 55 && out[2] == 60, "I6: %d %d %d", out[0], out[1], out[2]);
    /* A voice-count change (3 → 4) re-voices fresh even with lead. */
    int ii7[8];
    int n7 = bk_chord_diatonic(0, BK_SCALE_MAJOR, 1, 4, 3, ii7, 8);
    m = bk_chord_follower_next(&f, ii7, n7, BK_VOICING_CLOSE, 0, 1, out, 8);
    CHECK(m == 4 && out[0] == 50 && out[1] == 53 && out[2] == 57 && out[3] == 60, "ii7 fresh");
    m = bk_chord_follower_next(&f, chord, n, BK_VOICING_SPREAD, 0, 0, out, 8);
    CHECK(m == 4 && out[0] == 48 && out[1] == 55 && out[2] == 64 && out[3] == 72, "spread");

    /* Lead never leaves voices far from the voicing: walk a long cycle
     * of fifths upward and check the register stays put. */
    bk_chord_follower_init(&f);
    for (int k = 0; k < 24; k++) {
        n = bk_chord_from_quality(48 + (7 * k) % 12, BK_CHORD_MAJ7, chord, 8);
        m = bk_chord_follower_next(&f, chord, n, BK_VOICING_CLOSE, 0, 1, out, 8);
        float mean = 0.0f;
        for (int i = 0; i < m; i++) mean += (float)out[i];
        mean /= (float)m;
        CHECK(m == 4 && mean > 38.0f && mean < 66.0f, "lead drift step %d: mean %g", k, mean);
        for (int i = 0; i < m; i++)
            for (int j = 0; j < i; j++) CHECK(out[i] != out[j], "duplicate voice at step %d", k);
    }

    /* Bad arguments. */
    CHECK(bk_chord_follower_next(&f, NULL, 3, BK_VOICING_CLOSE, 0, 1, out, 8) == 0, "NULL chord");
    CHECK(bk_chord_follower_next(&f, chord, 0, BK_VOICING_CLOSE, 0, 1, out, 8) == 0, "empty chord");
}

/* Lead holds common tones on the poly: no note events for them. */
static void test_common_tones(void) {
    const bk_unit_class *poly = bk_poly_build(&k_probe, 8, "probe_poly", NULL);
    void *p = bk_unit_new(poly, SR);
    bk_chord_follower f;
    bk_chord_follower_init(&f);
    for (int lead = 0; lead < 2; lead++) {
        bk_chord_follower_init(&f);
        bk_chord_follow(&f, p, 0, BK_SCALE_MAJOR, 0, 3, BK_VOICING_CLOSE, 0, 3, lead, 1.0f); /* C E G */
        g_nev = 0;
        int m = bk_chord_follow(&f, p, 0, BK_SCALE_MAJOR, 5, 3, BK_VOICING_CLOSE, 0, 3, lead, 1.0f);
        CHECK(m == 3, "vi notes");
        if (lead) {
            /* C3 E3 held, G3 → A3 legato: note_on(A3) then note_off(G3). */
            CHECK(!ev_touches(bk_note_to_hz(48)) && !ev_touches(bk_note_to_hz(52)),
                  "common tones untouched (%d events)", g_nev);
            CHECK(g_nev == 2 && g_ev[0].op == '+' && fabsf(g_ev[0].f - bk_note_to_hz(57)) < 0.01f &&
                  g_ev[1].op == '-' && fabsf(g_ev[1].f - bk_note_to_hz(55)) < 0.01f,
                  "legato move G3 -> A3");
        } else {
            /* Exact voicing A3 C4 E4: no common pitch with C3 E3 G3, so every
             * voice moves, each legato (on before off). */
            CHECK(g_nev == 6, "parallel: three legato moves (%d events)", g_nev);
            for (int i = 0; i + 1 < g_nev; i += 2) CHECK(g_ev[i].op == '+' && g_ev[i + 1].op == '-', "legato order");
        }
        bk_chord_follower_release(&f, p);
        CHECK(f.num == 0, "release forgets");
    }
    bk_unit_free(p);
    bk_poly_class_free(poly);
}

/* Right pitch through the real pad, and a glide over the glide time. */
static void test_pitch_and_glide(void) {
    const bk_unit_class *pad = bk_pad_build();
    void *p = bk_unit_new(pad, SR);
    pad->set_param(p, BK_PAD_SHAPE, 0.0f);    /* sine: clean zero crossings */
    pad->set_param(p, BK_PAD_DETUNE, 0.0f);
    pad->set_param(p, BK_PAD_GLIDE, 0.1f);
    const int n = (int)SR;
    float *x = (float *)calloc((size_t)n, sizeof(float));
    bk_chord_follower f;
    bk_chord_follower_init(&f);

    /* size 1: just the chord root. V in C, octave 3 → G3. */
    bk_chord_follow(&f, p, 0, BK_SCALE_MAJOR, 4, 1, BK_VOICING_CLOSE, 0, 3, 1, 1.0f);
    render(pad, p, x, NULL, n);
    float g3 = bk_note_to_hz(55), a3 = bk_note_to_hz(57);
    float got = zc_freq(x, n / 4, n);
    CHECK(fabsf(got / g3 - 1.0f) < 1e-3f, "G3: %g Hz, want %g (no swoop on the first note)", got, g3);
    got = zc_freq(x, 0, (int)(0.03f * SR));
    CHECK(fabsf(got / g3 - 1.0f) < 2e-3f, "first note starts on pitch: %g", got);

    /* vi → A3: glides with a 0.1 s time constant. */
    bk_chord_follow(&f, p, 0, BK_SCALE_MAJOR, 5, 1, BK_VOICING_CLOSE, 0, 3, 1, 1.0f);
    render(pad, p, x, NULL, n);
    float early = zc_freq(x, 0, (int)(0.02f * SR));
    float at_tau = zc_freq(x, (int)(0.09f * SR), (int)(0.11f * SR));
    float late = zc_freq(x, n / 2, n);
    float want_tau = a3 - (a3 - g3) * expf(-1.0f);
    CHECK(early > g3 * 0.999f && early < g3 + 0.4f * (a3 - g3), "glide starts near G3: %g", early);
    CHECK(fabsf(at_tau - want_tau) < 0.12f * (a3 - g3), "at the glide time: %g, want ~%g", at_tau, want_tau);
    CHECK(fabsf(late / a3 - 1.0f) < 1e-3f, "arrives at A3: %g", late);

    /* A 4-voice 7th chord's level stays put while held (always on). */
    bk_chord_follower_release(&f, p);
    render(pad, p, x, NULL, n);
    pad->reset(p);
    free(x);
    bk_unit_free(p);
    bk_chord_instrument_free(pad);
}

/* Always on while held; silent and idle after release. Levels sane. */
static void test_sustain_release_levels(void) {
    const bk_unit_class *(*insts[3])(void) = { bk_pad_build, bk_bell_build, bk_noise_chord_build };
    /* Level windows around the original's (four voices summed at 0.15
     * each for pad/bell, 0.3 for the noise chord). */
    const float lo_rms[3] = { 0.08f, 0.08f, 0.01f }, hi_peak[3] = { 0.9f, 0.9f, 0.9f };
    const int n = (int)SR;
    float *l = (float *)calloc((size_t)n, sizeof(float)), *r = (float *)calloc((size_t)n, sizeof(float));
    for (int k = 0; k < 3; k++) {
        const bk_unit_class *c = insts[k]();
        void *u = bk_unit_new(c, SR);
        bk_chord_follower f;
        bk_chord_follower_init(&f);
        /* Imaj7, close, octave 3. */
        CHECK(bk_chord_follow(&f, u, 0, BK_SCALE_MAJOR, 0, 4, BK_VOICING_CLOSE, 0, 3, 1, 1.0f) == 4, "4 notes");
        render(c, u, l, r, n);
        float rms1 = rms_of(l + n / 2, n / 2), pk = peak_of(l, n);
        CHECK(bk_poly_voices_sounding(u) == 4, "%s: 4 voices", c->id);
        for (int s = 0; s < 8; s++) render(c, u, l, r, n);
        float rms9 = rms_of(l, n);
        CHECK(rms1 > lo_rms[k] && pk < hi_peak[k], "%s: level rms %g peak %g", c->id, rms1, pk);
        CHECK(fabsf(rms9 / rms1 - 1.0f) < 0.15f, "%s: always on (rms %g after 9 s vs %g)", c->id, rms9, rms1);
        CHECK(fabsf(rms_of(l, n) - rms_of(r, n)) < 1e-6f, "%s: centred", c->id);

        /* A chord change keeps the voice count (legato moves). */
        bk_chord_follow(&f, u, 0, BK_SCALE_MAJOR, 5, 4, BK_VOICING_CLOSE, 0, 3, 1, 1.0f);
        render(c, u, l, r, n / 4);
        CHECK(bk_poly_voices_sounding(u) == 4, "%s: still 4 voices after a change (%d)", c->id,
              bk_poly_voices_sounding(u));
        bk_chord_follower_release(&f, u);
        for (int s = 0; s < 4; s++) render(c, u, l, r, n);
        CHECK(bk_poly_voices_sounding(u) == 0, "%s: idle after release", c->id);
        CHECK(peak_of(l, n) == 0.0f, "%s: silent after release", c->id);
        bk_unit_free(u);
        bk_chord_instrument_free(c);
    }
    free(l);
    free(r);
}

/* Character checks of the new units. */
static void test_units(void) {
    /* morph_osc: shape 1 is a triangle, 2 a saw; fresh notes jump,
     * legato notes glide; drift follows the seed. */
    bk_morph_osc o;
    bk_morph_osc_init(&o, SR);
    bk_morph_osc_set_param(&o, BK_MORPH_OSC_SHAPE, 1.0f);
    bk_morph_osc_set_param(&o, BK_MORPH_OSC_FREQUENCY, 100.0f);
    bk_morph_osc_reset(&o);
    float x[480];
    bk_morph_osc_process(&o, x, 480);
    CHECK(fabsf(x[0] + 1.0f) < 1e-6f && fabsf(x[240] - 1.0f) < 1e-3f, "triangle shape");
    bk_morph_osc_set_param(&o, BK_MORPH_OSC_GLIDE, 0.5f);
    bk_morph_osc_note_on(&o, 300.0f, 1.0f);
    CHECK(o.freq == 300.0, "fresh note jumps");
    bk_morph_osc_note_on(&o, 600.0f, 1.0f);
    bk_morph_osc_tick(&o);
    CHECK(o.freq < 301.0, "legato note glides");
    bk_morph_osc_set_param(&o, BK_MORPH_OSC_DRIFT, 40.0f);
    double m1 = o.pitch_mult;
    bk_morph_osc_seed(&o, 99u);
    double m2 = o.pitch_mult;
    double c1 = 1200.0 * log2(m1), c2 = 1200.0 * log2(m2);
    CHECK(fabs(c1) >= 20.0 - 1e-6 && fabs(c1) <= 40.0 + 1e-6 && fabs(c2) >= 20.0 - 1e-6 &&
          fabs(c2) <= 40.0 + 1e-6 && c1 != c2, "drift %g / %g cents", c1, c2);

    /* fm_osc: index 0 is a sine at the carrier. */
    bk_fm_osc fm;
    bk_fm_osc_init(&fm, SR);
    bk_fm_osc_set_param(&fm, BK_FM_OSC_INDEX, 0.0f);
    bk_fm_osc_note_on(&fm, 480.0f, 1.0f);
    float y[4800];
    bk_fm_osc_process(&fm, y, 4800);
    CHECK(fabsf(zc_freq(y, 0, 4800) - 480.0f) < 0.5f && fabsf(peak_of(y, 4800) - 1.0f) < 1e-3f, "fm sine");

    /* resonator: rings at the note, louder at higher Q for a centred sine. */
    bk_resonator rz;
    bk_resonator_init(&rz, SR);
    bk_resonator_note_on(&rz, 1000.0f, 1.0f);
    float pk_on = 0.0f, pk_off = 0.0f;
    for (int i = 0; i < 48000; i++) {
        float a = bk_resonator_tick(&rz, sinf(6.2831853f * 1000.0f * (float)i / SR));
        if (i > 24000 && fabsf(a) > pk_on) pk_on = fabsf(a);
    }
    bk_resonator_reset(&rz);
    bk_resonator_note_on(&rz, 1000.0f, 1.0f);
    for (int i = 0; i < 48000; i++) {
        float a = bk_resonator_tick(&rz, sinf(6.2831853f * 1500.0f * (float)i / SR));
        if (i > 24000 && fabsf(a) > pk_off) pk_off = fabsf(a);
    }
    CHECK(fabsf(pk_on - sqrtf(8.0f)) < 0.05f, "centre gain sqrt(Q): %g", pk_on);
    CHECK(pk_off < 0.5f * pk_on, "off-centre attenuated: %g", pk_off);
}

void test_chord_instruments(void) {
    test_contracts();
    test_param_layout();
    test_follower_notes();
    test_common_tones();
    test_pitch_and_glide();
    test_sustain_release_levels();
    test_units();
}
