/*
 * Tests for pan and gain, and for noise's output levels.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include "test.h"
#include "bekkr/gain.h"
#include "bekkr/noise.h"
#include "bekkr/pan.h"

#define SR 48000.0f

/* ── pan ──────────────────────────────────────────────────────────── */

static void test_pan(void) {
    bk_test_unit_class(&bk_pan_class);
    CHECK(strcmp(bk_pan_class.category, "stereo") == 0, "pan category");
    CHECK(bk_pan_class.num_inputs == 1 && bk_pan_class.num_outputs == 2, "pan is mono in, stereo out");

    bk_pan p;
    CHECK(bk_pan_init(&p, SR) == BK_OK, "pan init");
    CHECK(bk_pan_get_param(&p, BK_PAN_PAN) == 0.0f, "pan default centre");
    CHECK(bk_pan_get_param(&p, BK_PAN_LAW) == (float)BK_PAN_CONSTANT_POWER, "pan default law");

    /* Expected L/R at pan -1, 0, 1 for each law. */
    const float h = (float)sqrt(0.5);
    const float want[3][3][2] = {
        { { 1, 0 }, { h, h }, { 0, 1 } },          /* constant power */
        { { 1, 0 }, { 1, 1 }, { 0, 1 } },          /* balance */
        { { 1, 0 }, { 0.5f, 0.5f }, { 0, 1 } },    /* linear */
    };
    for (int law = 0; law < 3; law++) {
        bk_pan_set_param(&p, BK_PAN_LAW, (float)law);
        for (int k = 0; k < 3; k++) {
            bk_pan_set_param(&p, BK_PAN_PAN, (float)(k - 1));
            float gl, gr, l, r;
            bk_pan_gains(&p, &gl, &gr);
            CHECK(fabsf(gl - want[law][k][0]) < 1e-6f && fabsf(gr - want[law][k][1]) < 1e-6f,
                  "law %d pan %d: gains %g %g", law, k - 1, gl, gr);
            bk_pan_tick(&p, 0.5f, &l, &r);
            CHECK(fabsf(l - 0.5f * gl) < 1e-7f && fabsf(r - 0.5f * gr) < 1e-7f, "law %d tick", law);
        }
    }

    /* Constant power: L² + R² = 1 everywhere, monotonic. Linear: L + R = 1.
     * Balance: the near side stays at unity. */
    float prev_l = 2.0f;
    for (int law = 0; law < 3; law++) {
        bk_pan_set_param(&p, BK_PAN_LAW, (float)law);
        prev_l = 2.0f;
        for (int i = 0; i <= 200; i++) {
            float pan = -1.0f + (float)i / 100.0f, gl, gr;
            bk_pan_set_param(&p, BK_PAN_PAN, pan);
            bk_pan_gains(&p, &gl, &gr);
            CHECK(gl <= prev_l, "law %d: left gain falls as pan moves right", law);
            prev_l = gl;
            if (law == BK_PAN_CONSTANT_POWER)
                CHECK(fabsf(gl * gl + gr * gr - 1.0f) < 1e-6f, "constant power at %g: %g", pan,
                      gl * gl + gr * gr);
            else if (law == BK_PAN_LINEAR)
                CHECK(fabsf(gl + gr - 1.0f) < 1e-6f, "linear sums to 1 at %g", pan);
            else
                CHECK(fmaxf(gl, gr) == 1.0f, "balance near side unity at %g", pan);
        }
    }

    /* Audio-rate modulation: a per-sample pan is applied exactly at that
     * sample, and in-place processing works. */
    bk_pan_set_param(&p, BK_PAN_LAW, (float)BK_PAN_CONSTANT_POWER);
    float buf[64], r[64];
    for (int i = 0; i < 64; i++) buf[i] = 1.0f;
    for (int i = 0; i < 64; i++) {
        float pan = (i & 1) ? 1.0f : -1.0f;
        bk_pan_set_param(&p, BK_PAN_PAN, pan);
        bk_pan_tick(&p, buf[i], &buf[i], &r[i]);
        CHECK(buf[i] == ((i & 1) ? 0.0f : 1.0f) && r[i] == ((i & 1) ? 1.0f : 0.0f),
              "per-sample pan at %d: %g %g", i, buf[i], r[i]);
    }
    for (int i = 0; i < 64; i++) buf[i] = 0.25f;
    bk_pan_set_param(&p, BK_PAN_PAN, 0.0f);
    bk_pan_process(&p, buf, buf, r, 64);
    CHECK(fabsf(buf[63] - 0.25f * h) < 1e-7f && fabsf(r[63] - 0.25f * h) < 1e-7f, "in-place process");
}

/* ── gain ─────────────────────────────────────────────────────────── */

static void test_gain(void) {
    bk_test_unit_class(&bk_gain_class);
    CHECK(strcmp(bk_gain_class.category, "utility") == 0, "gain category");
    bk_gain g;
    CHECK(bk_gain_init(&g, SR) == BK_OK, "gain init");
    CHECK(bk_gain_get_param(&g, BK_GAIN_GAIN) == 1.0f, "gain default 1");

    float in[256], out[256];
    for (int i = 0; i < 256; i++) in[i] = bk_test_noise();
    bk_gain_process(&g, in, out, 256);
    CHECK(memcmp(in, out, sizeof(in)) == 0, "unity gain is bit-exact");

    const float gains[] = { 0.0f, 0.37f, 1.5f, 2.0f };
    for (int k = 0; k < 4; k++) {
        bk_gain_set_param(&g, BK_GAIN_GAIN, gains[k]);
        bk_gain_process(&g, in, out, 256);
        int exact = 1;
        for (int i = 0; i < 256; i++) exact &= out[i] == in[i] * gains[k];
        CHECK(exact, "gain %g is exact from the first sample", gains[k]);
    }
    bk_gain_set_param(&g, BK_GAIN_GAIN, 5.0f);
    CHECK(bk_gain_get_param(&g, BK_GAIN_GAIN) == 2.0f, "gain clamps to 2");

    /* Per-sample modulation applies immediately (no smoothing). */
    for (int i = 0; i < 16; i++) {
        bk_gain_set_param(&g, BK_GAIN_GAIN, (float)i / 8.0f);
        CHECK(bk_gain_tick(&g, 0.5f) == 0.5f * ((float)i / 8.0f), "tick at %d", i);
    }
}

/* ── noise levels ─────────────────────────────────────────────────── */

static void noise_stats(float sr, int color, float level, double *rms, double *peak) {
    bk_noise n;
    bk_noise_init(&n, sr);
    bk_noise_set_param(&n, BK_NOISE_COLOR, (float)color);
    bk_noise_set_param(&n, BK_NOISE_LEVEL, level);
    long skip = (long)sr, len = (long)sr * 10;
    double ss = 0.0, pk = 0.0;
    for (long i = 0; i < skip + len; i++) {
        double x = bk_noise_tick(&n);
        if (i < skip) continue;
        ss += x * x;
        if (fabs(x) > pk) pk = fabs(x);
    }
    *rms = sqrt(ss / (double)len);
    *peak = pk;
}

static void test_noise_levels(void) {
    /* Before: every color × 0.3, measured at 44.1 kHz, level 1:
     *   white rms 0.1732 (peak 0.3), pink 0.1291, brown 0.5867
     *   → pink/white 0.745, brown/white 3.387.
     * Now white × 1/0.3, pink × 0.11/0.075, brown × 0.29/0.9 relative to
     * the old output, so the old ratios scale by 0.44 and 0.0967:
     *   pink/white 0.328, brown/white 0.327 (pink ≈ brown in RMS). */
    const double want_pink = 0.745 * (0.11 / 0.075) * 0.3;
    const double want_brown = 3.387 * (0.29 / 0.9) * 0.3;
    double w_rms, w_pk, p_rms, p_pk, b_rms, b_pk;
    noise_stats(44100.0f, BK_NOISE_WHITE, 1.0f, &w_rms, &w_pk);
    noise_stats(44100.0f, BK_NOISE_PINK, 1.0f, &p_rms, &p_pk);
    noise_stats(44100.0f, BK_NOISE_BROWN, 1.0f, &b_rms, &b_pk);
    CHECK(w_pk > 0.999 && w_pk <= 1.0, "white full scale: peak %g", w_pk);
    CHECK(fabs(w_rms / sqrt(1.0 / 3.0) - 1.0) < 0.01, "white uniform rms %g", w_rms);
    CHECK(fabs(p_rms / w_rms / want_pink - 1.0) < 0.05, "pink/white %g, want %g", p_rms / w_rms, want_pink);
    CHECK(fabs(b_rms / w_rms / want_brown - 1.0) < 0.1, "brown/white %g, want %g", b_rms / w_rms, want_brown);

    /* Level scales linearly; white peaks at ±level. */
    double h_rms, h_pk;
    noise_stats(44100.0f, BK_NOISE_WHITE, 0.5f, &h_rms, &h_pk);
    CHECK(h_pk > 0.499 && h_pk <= 0.5, "white peak at level 0.5: %g", h_pk);

    /* Pink and brown keep their peaks near ±level at every rate. */
    const float rates[] = { 22050.0f, 44100.0f, 48000.0f, 96000.0f, 192000.0f };
    for (int k = 0; k < 5; k++) {
        for (int c = BK_NOISE_PINK; c <= BK_NOISE_BROWN; c++) {
            double rms, pk;
            noise_stats(rates[k], c, 1.0f, &rms, &pk);
            CHECK(pk < 1.1, "color %d at %g Hz: peak %g", c, rates[k], pk);
            CHECK(rms > 0.16 && rms < 0.22, "color %d at %g Hz: rms %g", c, rates[k], rms);
        }
    }
}

void test_stereo_utils(void) {
    test_pan();
    test_gain();
    test_noise_levels();
}
