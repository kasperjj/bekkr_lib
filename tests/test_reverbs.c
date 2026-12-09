/*
 * Behaviour tests for the reverb batch: hall, room, spring, cloud,
 * rumble.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include "test.h"

#include "bekkr/hall.h"
#include "bekkr/room.h"
#include "bekkr/spring.h"
#include "bekkr/cloud.h"
#include "bekkr/rumble.h"

/* Energy of a stereo unit's impulse response in [from, to) samples, per
 * channel, plus energy of L−R over the same span. */
typedef void (*stereo_tick)(void *u, float *l, float *r);

static void stereo_ir(void *u, stereo_tick tick, int n, int from,
                      double *el, double *er, double *ediff) {
    *el = *er = *ediff = 0.0;
    for (int i = 0; i < n; i++) {
        float l = (i == 0) ? 1.0f : 0.0f, r = l;
        tick(u, &l, &r);
        if (i >= from) {
            *el += (double)l * l;
            *er += (double)r * r;
            *ediff += (double)(l - r) * (l - r);
        }
    }
}

static void hall_tick(void *u, float *l, float *r) { bk_hall_tick((bk_hall *)u, l, r); }
static void spring_tick(void *u, float *l, float *r) { bk_spring_tick((bk_spring *)u, l, r); }
static void cloud_tick(void *u, float *l, float *r) { bk_cloud_tick((bk_cloud *)u, l, r); }

static void test_hall(void) {
    const float sr = 48000.0f;
    size_t size = bk_hall_memory_size(sr);
    void *mem = malloc(size);
    bk_hall h;
    CHECK(bk_hall_init(&h, sr, mem, size) == BK_OK, "hall init");
    bk_hall_set_param(&h, BK_HALL_MIX, 1.0f);

    /* Nothing arrives before the shortest line at its size-scaled tap
     * (about 0.4..1.0 × 41 ms); with size 1 the first echo is > 35 ms. */
    bk_hall_set_param(&h, BK_HALL_SIZE, 1.0f);
    bk_hall_reset(&h);
    int first = -1;
    for (int i = 0; i < 4800 && first < 0; i++) {
        float l = (i == 0) ? 1.0f : 0.0f, r = l;
        bk_hall_tick(&h, &l, &r);
        if (fabsf(l) > 1e-3f) first = i;
    }
    CHECK(first > (int)(0.035f * sr), "hall first arrival at %d samples", first);

    /* Stereo decorrelation and a real tail. */
    double el, er, ed;
    bk_hall_reset(&h);
    stereo_ir(&h, hall_tick, 48000, 24000, &el, &er, &ed);
    CHECK(el > 1e-5 && er > 1e-5, "hall tail %g %g", el, er);
    CHECK(ed > 0.5 * (el + er) * 0.5, "hall stereo decorrelation");

    /* Longer decay → more late energy. */
    double e[2];
    for (int k = 0; k < 2; k++) {
        bk_hall_set_param(&h, BK_HALL_DECAY, k ? 1.0f : 0.3f);
        bk_hall_reset(&h);
        stereo_ir(&h, hall_tick, 48000, 12000, &e[k], &er, &ed);
    }
    CHECK(e[1] > 10.0 * e[0], "hall decay: %g vs %g", e[1], e[0]);

    /* Damping darkens the tail: compare HF content (first difference). */
    double hf[2];
    for (int k = 0; k < 2; k++) {
        bk_hall_set_param(&h, BK_HALL_DECAY, 0.7f);
        bk_hall_set_param(&h, BK_HALL_DAMPING, k ? 1.0f : 0.0f);
        bk_hall_reset(&h);
        double d = 0.0, tot = 0.0;
        float prev = 0.0f;
        for (int i = 0; i < 24000; i++) {
            float l = (i == 0) ? 1.0f : 0.0f, r = l;
            bk_hall_tick(&h, &l, &r);
            if (i > 4800) { d += (double)(l - prev) * (l - prev); tot += (double)l * l; }
            prev = l;
        }
        hf[k] = d / tot;
    }
    CHECK(hf[1] < 0.5 * hf[0], "hall damping HF ratio %g vs %g", hf[1], hf[0]);
    free(mem);
}

static void test_room(void) {
    const float sr = 44100.0f;
    size_t size = bk_room_memory_size(sr);
    void *mem = malloc(size);
    bk_room rm;
    CHECK(bk_room_init(&rm, sr, mem, size) == BK_OK, "room init");
    bk_room_set_param(&rm, BK_ROOM_MIX, 1.0f);

    /* Size moves the first reflection: the shortest line (1487 samples)
     * is read at 0.3 × (size 0) or 1.0 × (size 1) of its length. */
    int first[2];
    for (int k = 0; k < 2; k++) {
        bk_room_set_param(&rm, BK_ROOM_SIZE, (float)k);
        bk_room_reset(&rm);
        first[k] = -1;
        for (int i = 0; i < 4000 && first[k] < 0; i++)
            if (fabsf(bk_room_tick(&rm, i == 0 ? 1.0f : 0.0f)) > 1e-3f) first[k] = i;
    }
    CHECK(first[0] > 400 && first[0] < 700, "room size 0 first reflection %d", first[0]);
    CHECK(first[1] > 1400 && first[1] < 1700, "room size 1 first reflection %d", first[1]);

    /* Decay 0 dies fast; default rings on. */
    double e[2];
    for (int k = 0; k < 2; k++) {
        bk_room_set_param(&rm, BK_ROOM_SIZE, 0.5f);
        bk_room_set_param(&rm, BK_ROOM_DECAY, k ? 0.9f : 0.0f);
        bk_room_reset(&rm);
        e[k] = 0.0;
        for (int i = 0; i < 44100; i++) {
            float y = bk_room_tick(&rm, i == 0 ? 1.0f : 0.0f);
            if (i > 11025) e[k] += (double)y * y;
        }
    }
    CHECK(e[0] < 1e-12 && e[1] > 1e-4, "room decay energies %g %g", e[0], e[1]);

    /* Mix 0 is a clean dry path. */
    bk_room_set_param(&rm, BK_ROOM_MIX, 0.0f);
    float y = bk_room_tick(&rm, 0.5f);
    CHECK(y == 0.5f, "room dry passthrough %g", y);
    free(mem);
}

static void test_spring(void) {
    const float sr = 44100.0f;
    size_t size = bk_spring_memory_size(sr);
    void *mem = malloc(size);
    bk_spring s;
    CHECK(bk_spring_init(&s, sr, mem, size) == BK_OK, "spring init");
    bk_spring_set_param(&s, BK_SPRING_MIX, 1.0f);

    /* Chirp 0: each allpass stage is a unit delay, so the first arrival
     * is exactly the delay line (4423) plus the 80-stage cascade. */
    bk_spring_set_param(&s, BK_SPRING_CHIRP, 0.0f);
    bk_spring_reset(&s);
    int peak_at = -1;
    float peak = 0.0f;
    for (int i = 0; i < 6000; i++) {
        float l = (i == 0) ? 1.0f : 0.0f, r = l;
        bk_spring_tick(&s, &l, &r);
        if (fabsf(l) > peak) { peak = fabsf(l); peak_at = i; }
    }
    CHECK(peak_at == 4423 + 80, "spring echo at %d, want %d", peak_at, 4423 + 80);

    /* Chirp spreads the click into a sweep: the first arrival's energy
     * (10%..90%) spans a few samples without chirp, hundreds with it. */
    int width[2];
    for (int k = 0; k < 2; k++) {
        static float ir[2000];
        bk_spring_set_param(&s, BK_SPRING_CHIRP, (float)k);
        bk_spring_reset(&s);
        double tot = 0.0;
        for (int i = 0; i < 4423 + 2000; i++) {
            float l = (i == 0) ? 1.0f : 0.0f, r = l;
            bk_spring_tick(&s, &l, &r);
            if (i >= 4423) { ir[i - 4423] = l; tot += (double)l * l; }
        }
        double acc = 0.0;
        int t10 = -1, t90 = -1;
        for (int i = 0; i < 2000; i++) {
            acc += (double)ir[i] * ir[i];
            if (t10 < 0 && acc >= 0.1 * tot) t10 = i;
            if (t90 < 0 && acc >= 0.9 * tot) t90 = i;
        }
        width[k] = t90 - t10;
    }
    CHECK(width[0] < 20 && width[1] > 100, "spring dispersion width %d vs %d",
          width[0], width[1]);

    /* Left and right springs have different loop lengths. */
    double el, er, ed;
    bk_spring_reset(&s);
    stereo_ir(&s, spring_tick, 44100, 11025, &el, &er, &ed);
    CHECK(ed > 0.5 * (el + er) * 0.5, "spring stereo decorrelation");

    /* The chirp mapping holds roughly across sample rates: at 96 kHz the
     * dispersed arrival's energy centroid stays near its 44.1k time. */
    double centroid[2];
    float rates[2] = { 44100.0f, 96000.0f };
    for (int k = 0; k < 2; k++) {
        size_t sz = bk_spring_memory_size(rates[k]);
        void *m = malloc(sz);
        bk_spring t;
        bk_spring_init(&t, rates[k], m, sz);
        bk_spring_set_param(&t, BK_SPRING_MIX, 1.0f);
        bk_spring_set_param(&t, BK_SPRING_DECAY, 0.0f);
        int n = (int)(0.2f * rates[k]);
        double num = 0.0, den = 0.0;
        for (int i = 0; i < n; i++) {
            float l = (i == 0) ? 1.0f : 0.0f, r = l;
            bk_spring_tick(&t, &l, &r);
            num += (double)i / rates[k] * l * l;
            den += (double)l * l;
        }
        centroid[k] = num / den;
        free(m);
    }
    CHECK(fabs(centroid[1] - centroid[0]) < 0.1 * centroid[0],
          "spring centroid %g s vs %g s", centroid[1], centroid[0]);
    free(mem);
}

/* Late-energy measure for the cloud: impulse, then energy from 1 s to 2 s. */
static double cloud_late(bk_cloud *c, float sr) {
    double e = 0.0;
    int n = (int)(2.0f * sr);
    for (int i = 0; i < n; i++) {
        float l = (i == 0) ? 1.0f : 0.0f, r = l;
        bk_cloud_tick(c, &l, &r);
        if (i >= (int)sr) e += (double)l * l + (double)r * r;
    }
    return e;
}

static void test_cloud(void) {
    const float sr = 44100.0f;
    size_t size = bk_cloud_memory_size(sr);
    CHECK(size > 900000 && size < 1400000, "cloud memory %zu", size);
    void *mem = malloc(size);
    bk_cloud c;
    CHECK(bk_cloud_init(&c, sr, mem, size) == BK_OK, "cloud init");
    bk_cloud_set_param(&c, BK_CLOUD_MIX, 1.0f);
    bk_cloud_set_param(&c, BK_CLOUD_PREDELAY, 0.0f);

    /* RT60 calibration: energy 1..2 s after an impulse scales with
     * decay. With RT60 = 2 s the level falls 30 dB per second. */
    bk_cloud_set_param(&c, BK_CLOUD_DECAY, 2.0f);
    bk_cloud_reset(&c);
    double e_short = cloud_late(&c, sr);
    bk_cloud_set_param(&c, BK_CLOUD_DECAY, 30.0f);
    bk_cloud_reset(&c);
    double e_long = cloud_late(&c, sr);
    CHECK(e_long > 100.0 * e_short, "cloud decay %g vs %g", e_long, e_short);

    /* Decorrelated channels. */
    double el, er, ed;
    bk_cloud_set_param(&c, BK_CLOUD_DECAY, 4.0f);
    bk_cloud_reset(&c);
    stereo_ir(&c, cloud_tick, 44100, 4410, &el, &er, &ed);
    CHECK(el > 1e-4 && er > 1e-4, "cloud tail %g %g", el, er);
    CHECK(ed > 0.5 * (el + er) * 0.5, "cloud stereo decorrelation");

    /* Predelay delays the onset by the requested time. */
    bk_cloud_set_param(&c, BK_CLOUD_PREDELAY, 0.1f);
    bk_cloud_reset(&c);
    int first = -1;
    for (int i = 0; i < 8820 && first < 0; i++) {
        float l = (i == 0) ? 1.0f : 0.0f, r = l;
        bk_cloud_tick(&c, &l, &r);
        if (fabsf(l) > 1e-6f || fabsf(r) > 1e-6f) first = i;
    }
    CHECK(first >= 4410, "cloud predelay onset %d", first);

    /* Changing set silences the tank. */
    for (int i = 0; i < 4410; i++) {
        float l = bk_test_noise(), r = bk_test_noise();
        bk_cloud_tick(&c, &l, &r);
    }
    bk_cloud_set_param(&c, BK_CLOUD_SET, BK_CLOUD_SET_NIMBUS);
    float l = 0.0f, r = 0.0f;
    bk_cloud_tick(&c, &l, &r);
    CHECK(l == 0.0f && r == 0.0f, "cloud set change clears tail");

    /* Shimmer adds sustained energy compared with none. */
    bk_cloud_set_param(&c, BK_CLOUD_SET, BK_CLOUD_SET_CUMULUS);
    bk_cloud_set_param(&c, BK_CLOUD_PREDELAY, 0.0f);
    bk_cloud_set_param(&c, BK_CLOUD_DECAY, 3.0f);
    double e_shim[2];
    for (int k = 0; k < 2; k++) {
        bk_cloud_set_param(&c, BK_CLOUD_SHIMMER, k ? 1.0f : 0.0f);
        bk_cloud_reset(&c);
        e_shim[k] = cloud_late(&c, sr);
    }
    CHECK(e_shim[1] > e_shim[0], "cloud shimmer energy %g vs %g", e_shim[1], e_shim[0]);
    free(mem);

    /* Every set runs and stays bounded. */
    bk_cloud *u = (bk_cloud *)bk_unit_new(&bk_cloud_class, 48000.0f);
    for (int s = 0; s < BK_CLOUD_NUM_SETS; s++) {
        bk_cloud_set_param(u, BK_CLOUD_SET, (float)s);
        bk_cloud_set_param(u, BK_CLOUD_MIX, 1.0f);
        float pk = 0.0f;
        for (int i = 0; i < 24000; i++) {
            float a = 0.5f * bk_test_noise(), b = 0.5f * bk_test_noise();
            bk_cloud_tick(u, &a, &b);
            pk = fmaxf(pk, fmaxf(fabsf(a), fabsf(b)));
        }
        CHECK(pk > 0.01f && pk < 4.0f, "cloud set %d peak %g", s, pk);
    }
    bk_unit_free(u);
}

static void test_rumble(void) {
    const float sr = 44100.0f;
    size_t size = bk_rumble_memory_size(sr);
    void *mem = malloc(size);
    bk_rumble rb;
    CHECK(bk_rumble_init(&rb, sr, mem, size) == BK_OK, "rumble init");
    bk_rumble_set_param(&rb, BK_RUMBLE_MIX, 1.0f);

    /* A 50 Hz kick-ish burst every 0.5 s. Measure tail energy right after
     * the hit (ducked) and just before the next (recovered). */
    double after[2], before[2];
    for (int k = 0; k < 2; k++) {
        bk_rumble_set_param(&rb, BK_RUMBLE_DUCK, k ? 1.0f : 0.0f);
        bk_rumble_reset(&rb);
        after[k] = before[k] = 0.0;
        for (int i = 0; i < 44100 * 3; i++) {
            int t = i % 22050;
            float x = t < 4410 ? 0.8f * sinf(2.0f * 3.14159265f * 50.0f * t / sr)
                                      * (1.0f - t / 4410.0f) : 0.0f;
            float y = bk_rumble_tick(&rb, x);
            if (i > 44100) {
                if (t >= 4410 && t < 6615) after[k] += (double)y * y;
                if (t >= 19845) before[k] += (double)y * y;
            }
        }
    }
    CHECK(before[0] > 1e-3, "rumble tail present %g", before[0]);
    CHECK(after[1] < 0.5 * after[0], "rumble ducks after hit: %g vs %g", after[1], after[0]);

    /* Tone keeps it sub: a 2 kHz input barely gets through the combs. */
    bk_rumble_set_param(&rb, BK_RUMBLE_DUCK, 0.0f);
    double e_lo = 0.0, e_hi = 0.0;
    for (int k = 0; k < 2; k++) {
        float f = k ? 2000.0f : 60.0f;
        bk_rumble_reset(&rb);
        double e = 0.0;
        for (int i = 0; i < 44100; i++) {
            float y = bk_rumble_tick(&rb, 0.1f * sinf(2.0f * 3.14159265f * f * i / sr));
            if (i > 22050) e += (double)y * y;
        }
        if (k) e_hi = e; else e_lo = e;
    }
    CHECK(e_hi < 0.01 * e_lo, "rumble tone: 2 kHz %g vs 60 Hz %g", e_hi, e_lo);
    free(mem);
}

void test_reverbs(void) {
    bk_test_unit_class(&bk_hall_class);
    bk_test_unit_class(&bk_room_class);
    bk_test_unit_class(&bk_spring_class);
    bk_test_unit_class(&bk_cloud_class);
    bk_test_unit_class(&bk_rumble_class);
    test_hall();
    test_room();
    test_spring();
    test_cloud();
    test_rumble();
}
