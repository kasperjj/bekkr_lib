/*
 * Distortion batch: saturate, distort, wavefolder, bitcrusher,
 * bus_drive, bus_color, air_exciter.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include "test.h"

#include "bekkr/saturate.h"
#include "bekkr/distort.h"
#include "bekkr/wavefolder.h"
#include "bekkr/bitcrusher.h"
#include "bekkr/bus_drive.h"
#include "bekkr/bus_color.h"
#include "bekkr/air_exciter.h"

#define TWO_PI_F 6.28318530718f
#define BK_TEST_TWO_PI 6.283185307179586

static float sine(float amp, float hz, int i, float sr) {
    return amp * sinf(TWO_PI_F * hz * (float)i / sr);
}

static void test_saturate(void) {
    const float sr = 48000.0f;
    bk_saturate s;
    CHECK(bk_saturate_init(&s, sr) == BK_OK, "saturate init");
    bk_saturate_set_param(&s, BK_SATURATE_DRIVE, 20.0f);

    /* Small-signal unity at any drive and warmth. */
    for (int w = 0; w <= 1; w++) {
        bk_saturate_set_param(&s, BK_SATURATE_WARMTH, (float)w);
        float y = bk_saturate_tick(&s, 1e-4f);
        CHECK(fabsf(y / 1e-4f - 1.0f) < 0.01f, "saturate small-signal gain %g (warmth %d)",
              y / 1e-4f, w);
    }
    /* Loud input is squashed well below drive × input. */
    float big = bk_saturate_tick(&s, 0.8f);
    CHECK(big < 0.8f, "saturate compresses peaks: %g", big);

    /* Warmth makes the curve asymmetric (even harmonics → DC on a sine). */
    double mean[2];
    for (int w = 0; w <= 1; w++) {
        bk_saturate_set_param(&s, BK_SATURATE_WARMTH, (float)w);
        mean[w] = 0.0;
        for (int i = 0; i < 4800; i++) mean[w] += bk_saturate_tick(&s, sine(0.8f, 100.0f, i, sr));
        mean[w] /= 4800.0;
    }
    CHECK(fabs(mean[0]) < 1e-4, "saturate symmetric at warmth 0: mean %g", mean[0]);
    CHECK(fabs(mean[1]) > 0.01, "saturate asymmetric at warmth 1: mean %g", mean[1]);
}

static void test_distort(void) {
    bk_distort d;
    CHECK(bk_distort_init(&d, 48000.0f) == BK_OK, "distort init");
    CHECK(bk_distort_get_param(&d, BK_DISTORT_TYPE) == BK_DISTORT_SOFT, "distort default type");

    bk_distort_set_param(&d, BK_DISTORT_TYPE, BK_DISTORT_HARD);
    bk_distort_set_param(&d, BK_DISTORT_DRIVE, 20.0f);   /* 10× */
    CHECK(bk_distort_tick(&d, 0.5f) == 1.0f, "distort hard clips at 1");
    CHECK(fabsf(bk_distort_tick(&d, 0.05f) - 0.5f) < 1e-5f, "distort hard linear below clip");

    bk_distort_set_param(&d, BK_DISTORT_TYPE, BK_DISTORT_SOFT);
    CHECK(fabsf(bk_distort_tick(&d, 0.5f) - 1.0f) < 1e-6f, "distort soft saturates to 1");

    bk_distort_set_param(&d, BK_DISTORT_MIX, 0.0f);
    CHECK(bk_distort_tick(&d, 0.3f) == 0.3f, "distort mix 0 is dry");

    /* Crush: the hold length is defined at 44.1 kHz, so the number of
     * distinct steps per second is the same at any rate. */
    bk_distort_set_param(&d, BK_DISTORT_MIX, 1.0f);
    bk_distort_set_param(&d, BK_DISTORT_TYPE, BK_DISTORT_CRUSH);
    bk_distort_set_param(&d, BK_DISTORT_DRIVE, 0.0f);      /* hold 2 @ 44.1k */
    float rates[2] = { 44100.0f, 88200.0f };
    int changes[2];
    for (int k = 0; k < 2; k++) {
        bk_distort_init(&d, rates[k]);
        bk_distort_set_param(&d, BK_DISTORT_TYPE, BK_DISTORT_CRUSH);
        bk_distort_set_param(&d, BK_DISTORT_DRIVE, 0.0f);
        float prev = 2.0f;
        changes[k] = 0;
        for (int i = 0; i < (int)rates[k]; i++) {
            float y = bk_distort_tick(&d, 0.9f * bk_test_noise());
            if (y != prev) changes[k]++;
            prev = y;
        }
    }
    CHECK(changes[0] > 21000 && changes[0] <= 22050, "distort crush steps @44.1k: %d", changes[0]);
    CHECK(abs(changes[1] - changes[0]) < 200, "distort crush steps @88.2k: %d vs %d",
          changes[1], changes[0]);
}

static void test_wavefolder(void) {
    bk_wavefolder w;
    CHECK(bk_wavefolder_init(&w, 48000.0f) == BK_OK, "wavefolder init");
    bk_wavefolder_set_param(&w, BK_WAVEFOLDER_DRIVE, 6.0206f);   /* 2× */
    bk_wavefolder_set_param(&w, BK_WAVEFOLDER_SMOOTH, 0.0f);
    /* 0.75 · 2 = 1.5 folds back to 0.5. */
    CHECK(fabsf(bk_wavefolder_tick(&w, 0.75f) - 0.5f) < 1e-4f, "wavefolder triangle fold");
    /* Sine fold: sin(π/2 · 1.5) = 0.7071. */
    bk_wavefolder_set_param(&w, BK_WAVEFOLDER_SMOOTH, 1.0f);
    CHECK(fabsf(bk_wavefolder_tick(&w, 0.75f) - 0.70711f) < 1e-4f, "wavefolder sine fold");
    /* Output never exceeds ±1 at full mix. */
    bk_wavefolder_set_param(&w, BK_WAVEFOLDER_DRIVE, 16.9f);
    bk_wavefolder_set_param(&w, BK_WAVEFOLDER_SMOOTH, 0.3f);
    bk_wavefolder_set_param(&w, BK_WAVEFOLDER_BIAS, 0.4f);
    float peak = 0.0f;
    for (int i = 0; i < 10000; i++) peak = fmaxf(peak, fabsf(bk_wavefolder_tick(&w, bk_test_noise())));
    CHECK(peak <= 1.0001f && peak > 0.9f, "wavefolder bounded: %g", peak);
}

static void test_bitcrusher(void) {
    const float sr = 48000.0f;
    bk_bitcrusher c;
    CHECK(bk_bitcrusher_init(&c, sr) == BK_OK, "bitcrusher init");

    /* 1 bit: output only takes the values -1, 0, 1. */
    bk_bitcrusher_set_param(&c, BK_BITCRUSHER_BITS, 1.0f);
    bk_bitcrusher_set_param(&c, BK_BITCRUSHER_RATE, 48000.0f);
    int bad = 0;
    for (int i = 0; i < 1000; i++) {
        float y = bk_bitcrusher_tick(&c, bk_test_noise());
        if (y != -1.0f && y != 0.0f && y != 1.0f) bad++;
    }
    CHECK(bad == 0, "bitcrusher 1-bit levels: %d off-grid", bad);

    /* Rate in Hz: 4800 Hz at 48 kHz holds each value for 10 samples. */
    bk_bitcrusher_set_param(&c, BK_BITCRUSHER_BITS, 16.0f);
    bk_bitcrusher_set_param(&c, BK_BITCRUSHER_RATE, 4800.0f);
    bk_bitcrusher_set_param(&c, BK_BITCRUSHER_DRIVE, 0.0f);
    bk_bitcrusher_reset(&c);
    int changes = 0;
    float prev = 2.0f;
    for (int i = 0; i < 48000; i++) {
        float y = bk_bitcrusher_tick(&c, 0.9f * bk_test_noise());
        if (y != prev) changes++;
        prev = y;
    }
    CHECK(abs(changes - 4800) <= 5, "bitcrusher 4800 Hz: %d steps in 1 s", changes);

    /* A non-integer ratio still averages to the target rate. */
    bk_bitcrusher_set_param(&c, BK_BITCRUSHER_RATE, 7000.0f);
    bk_bitcrusher_reset(&c);
    changes = 0;
    for (int i = 0; i < 48000; i++) {
        float y = bk_bitcrusher_tick(&c, 0.9f * bk_test_noise());
        if (y != prev) changes++;
        prev = y;
    }
    CHECK(abs(changes - 7000) <= 5, "bitcrusher 7000 Hz: %d steps in 1 s", changes);
}

static void test_bus_drive(void) {
    const float sr = 48000.0f;
    bk_bus_drive d;
    CHECK(bk_bus_drive_init(&d, sr) == BK_OK, "bus_drive init");

    /* Mix 0: exactly the dry signal, one sample late. */
    bk_bus_drive_set_param(&d, BK_BUS_DRIVE_MIX, 0.0f);
    float l = 0.5f, r = -0.25f;
    bk_bus_drive_tick(&d, &l, &r);
    CHECK(l == 0.0f && r == 0.0f, "bus_drive latency");
    l = 0.0f; r = 0.0f;
    bk_bus_drive_tick(&d, &l, &r);
    CHECK(l == 0.5f && r == -0.25f, "bus_drive dry after one sample");

    /* Small-signal unity, loud peaks compressed. */
    bk_bus_drive_set_param(&d, BK_BUS_DRIVE_MIX, 1.0f);
    bk_bus_drive_set_param(&d, BK_BUS_DRIVE_DRIVE, 15.563f);
    float amps[2] = { 0.001f, 0.9f };
    float gain[2];
    for (int k = 0; k < 2; k++) {
        bk_bus_drive_reset(&d);
        float peak = 0.0f;
        for (int i = 0; i < 4800; i++) {
            l = r = sine(amps[k], 200.0f, i, sr);
            bk_bus_drive_tick(&d, &l, &r);
            if (i > 2400) peak = fmaxf(peak, fabsf(l));
        }
        gain[k] = peak / amps[k];
    }
    CHECK(fabsf(gain[0] - 1.0f) < 0.02f, "bus_drive small-signal gain %g", gain[0]);
    CHECK(gain[1] < 0.75f, "bus_drive loud gain %g (peaks squashed)", gain[1]);
}

/* RMS of channel `ch` of a color unit's output for a stereo sine. */
static double color_rms(bk_bus_color *c, float amp, float hz, int ch) {
    const float sr = (float)c->sample_rate;
    bk_bus_color_reset(c);
    double acc = 0.0;
    int n = (int)sr / 2;
    for (int i = 0; i < n; i++) {
        float l = sine(amp, hz, i, sr), r = l;
        bk_bus_color_tick(c, &l, &r);
        if (i >= n / 2) acc += (double)(ch ? r : l) * (double)(ch ? r : l);
    }
    return sqrt(acc / (double)(n - n / 2));
}

static void test_bus_color(void) {
    const float sr = 48000.0f;
    size_t size = bk_bus_color_memory_size(sr);
    void *mem = malloc(size);
    bk_bus_color c;
    CHECK(bk_bus_color_init(&c, sr, mem, size) == BK_OK, "bus_color init");
    const double ref = 0.1 / sqrt(2.0);

    /* Linen is nearly transparent at 1 kHz (within 1.5 dB). */
    bk_bus_color_set_param(&c, BK_BUS_COLOR_PRESET, BK_BUS_COLOR_LINEN);
    double g = color_rms(&c, 0.1f, 1000.0f, 0) / ref;
    CHECK(g > 0.84 && g < 1.19, "bus_color linen 1 kHz gain %g", g);

    /* Felt rolls off the top hard compared with linen. */
    double linen_hi = color_rms(&c, 0.1f, 12000.0f, 0);
    bk_bus_color_set_param(&c, BK_BUS_COLOR_PRESET, BK_BUS_COLOR_FELT);
    double felt_hi = color_rms(&c, 0.1f, 12000.0f, 0);
    CHECK(felt_hi < 0.75 * linen_hi, "bus_color felt darker: %g vs %g", felt_hi, linen_hi);

    /* Channels are deliberately mismatched. */
    double l = color_rms(&c, 0.1f, 8000.0f, 0), r = color_rms(&c, 0.1f, 8000.0f, 1);
    CHECK(fabs(l - r) > 1e-4 * l, "bus_color channel mismatch: %g vs %g", l, r);

    /* Tone tilts the highs. */
    bk_bus_color_set_param(&c, BK_BUS_COLOR_PRESET, BK_BUS_COLOR_VELVET);
    bk_bus_color_set_param(&c, BK_BUS_COLOR_TONE, -4.0f);
    double dark = color_rms(&c, 0.1f, 8000.0f, 0);
    bk_bus_color_set_param(&c, BK_BUS_COLOR_TONE, 4.0f);
    double bright = color_rms(&c, 0.1f, 8000.0f, 0);
    CHECK(bright > 2.0 * dark, "bus_color tone: bright %g vs dark %g", bright, dark);
    free(mem);
}

static void test_air_exciter(void) {
    const float sr = 48000.0f;
    bk_air_exciter a;
    CHECK(bk_air_exciter_init(&a, sr) == BK_OK, "air_exciter init");

    /* Lows pass untouched. */
    float dev = 0.0f;
    for (int i = 0; i < 9600; i++) {
        float x = sine(0.5f, 100.0f, i, sr), l = x, r = x;
        bk_air_exciter_tick(&a, &l, &r);
        if (i > 4800) dev = fmaxf(dev, fabsf(l - x));
    }
    CHECK(dev < 0.01f, "air_exciter passes lows: dev %g", dev);

    /* Lift: quiet highs come up by close to the lift ceiling. */
    bk_air_exciter_set_param(&a, BK_AIR_EXCITER_HEAT, 0.0f);
    bk_air_exciter_set_param(&a, BK_AIR_EXCITER_LIFT, 6.0f);
    bk_air_exciter_reset(&a);
    double ein = 0.0, eout = 0.0;
    for (int i = 0; i < 48000; i++) {
        float x = sine(0.003f, 12000.0f, i, sr), l = x, r = x;
        bk_air_exciter_tick(&a, &l, &r);
        if (i > 24000) { ein += (double)x * x; eout += (double)l * l; }
    }
    double lift = sqrt(eout / ein);
    CHECK(lift > 1.6 && lift < 2.1, "air_exciter lift gain %g (want ~2)", lift);

    /* Lift leaves loud highs alone. */
    bk_air_exciter_reset(&a);
    ein = eout = 0.0;
    for (int i = 0; i < 48000; i++) {
        float x = sine(0.5f, 12000.0f, i, sr), l = x, r = x;
        bk_air_exciter_tick(&a, &l, &r);
        if (i > 24000) { ein += (double)x * x; eout += (double)l * l; }
    }
    CHECK(fabs(sqrt(eout / ein) - 1.0) < 0.02, "air_exciter loud highs %g", sqrt(eout / ein));

    /* Heat adds energy at a harmonic of a tone above the crossover. */
    double h[2];
    for (int k = 0; k < 2; k++) {
        bk_air_exciter_set_param(&a, BK_AIR_EXCITER_LIFT, 0.0f);
        bk_air_exciter_set_param(&a, BK_AIR_EXCITER_HEAT, k ? 1.0f : 0.0f);
        bk_air_exciter_reset(&a);
        double re = 0.0, im = 0.0;
        for (int i = 0; i < 48000; i++) {
            float x = sine(0.5f, 4000.0f, i, sr), l = x, r = x;
            bk_air_exciter_tick(&a, &l, &r);
            /* 8 kHz component (2nd harmonic, from the bias). */
            re += l * cos(BK_TEST_TWO_PI * 8000.0 * i / sr);
            im += l * sin(BK_TEST_TWO_PI * 8000.0 * i / sr);
        }
        h[k] = sqrt(re * re + im * im) / 24000.0;
    }
    CHECK(h[0] < 1e-4 && h[1] > 1e-3, "air_exciter heat 2nd harmonic: %g -> %g", h[0], h[1]);
}

void test_distortion(void) {
    bk_test_unit_class(&bk_saturate_class);
    bk_test_unit_class(&bk_distort_class);
    bk_test_unit_class(&bk_wavefolder_class);
    bk_test_unit_class(&bk_bitcrusher_class);
    bk_test_unit_class(&bk_bus_drive_class);
    bk_test_unit_class(&bk_bus_color_class);
    bk_test_unit_class(&bk_air_exciter_class);
    test_saturate();
    test_distort();
    test_wavefolder();
    test_bitcrusher();
    test_bus_drive();
    test_bus_color();
    test_air_exciter();
}
