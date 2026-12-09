/*
 * Sidechain tests: key inputs on the compressors, and mixer sidechains.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include "test.h"

#define SR 48000.0f
#define N  24000
#define TWO_PI 6.283185307f

static float rms(const float *x, int a, int b) {
    double s = 0.0;
    for (int i = a; i < b; i++) s += (double)x[i] * x[i];
    return (float)sqrt(s / (b - a));
}

static void test_compressor_key(void) {
    static float sig[N], key[N], out[N];
    for (int i = 0; i < N; i++) {
        sig[i] = 0.1f * sinf(TWO_PI * 220.0f * i / SR);
        key[i] = (i >= N / 2) ? 0.9f * sinf(TWO_PI * 1000.0f * i / SR) : 0.0f;
    }
    bk_compressor c;
    bk_compressor_init(&c, SR);
    bk_compressor_set_param(&c, BK_COMPRESSOR_THRESHOLD, -30.0f);
    bk_compressor_set_param(&c, BK_COMPRESSOR_RELEASE, 0.05f);
    bk_compressor_process(&c, sig, out, N);
    float self = rms(out, N / 4, N / 2);
    bk_compressor_reset(&c);
    bk_compressor_set_param(&c, BK_COMPRESSOR_SIDECHAIN, BK_COMPRESSOR_SIDECHAIN_KEY);
    bk_compressor_process_key(&c, sig, key, out, N);
    float quiet_key = rms(out, N / 4, N / 2), loud_key = rms(out, 3 * N / 4, N);
    CHECK(fabsf(quiet_key - rms(sig, N / 4, N / 2)) < 1e-4f && self < quiet_key * 1.6f,
          "silent key: the signal passes unchanged (%g; self-compressed %g)", quiet_key, self);
    CHECK(loud_key < 0.3f * quiet_key, "loud key pushes it down: %g -> %g", quiet_key, loud_key);

    /* through the class: key is input 1 */
    void *u = bk_unit_new(&bk_compressor_class, SR);
    bk_compressor_class.set_param(u, BK_COMPRESSOR_THRESHOLD, -30.0f);
    bk_compressor_class.set_param(u, BK_COMPRESSOR_RELEASE, 0.05f);
    bk_compressor_class.set_param(u, BK_COMPRESSOR_SIDECHAIN, 1.0f);
    bk_compressor_class.process(u, (const float *const[]){ sig, key }, (float *[]){ out }, N);
    CHECK(fabsf(rms(out, 3 * N / 4, N) - loud_key) < 1e-6f, "class matches typed API");
    CHECK(bk_unit_main_inputs(&bk_compressor_class) == 1 &&
          bk_unit_input(&bk_compressor_class, 1)->kind == BK_PORT_KEY, "key port declared");
    bk_unit_free(u);

    /* key filter: a 40 Hz key barely registers above 300 Hz */
    for (int i = 0; i < N; i++) key[i] = 0.9f * sinf(TWO_PI * 40.0f * i / SR);
    bk_compressor_reset(&c);
    bk_compressor_process_key(&c, sig, key, out, N);
    float unfiltered = rms(out, N / 2, N);
    bk_compressor_reset(&c);
    bk_compressor_set_param(&c, BK_COMPRESSOR_KEY_FILTER, 300.0f);
    bk_compressor_process_key(&c, sig, key, out, N);
    float filtered = rms(out, N / 2, N);
    CHECK(filtered > 2.0f * unfiltered, "key filter: %g vs %g", filtered, unfiltered);
}

static void test_glue_key(void) {
    static float l[N], r[N], kl[N], kr[N], ol[N], orr[N];
    for (int i = 0; i < N; i++) {
        l[i] = r[i] = 0.1f * sinf(TWO_PI * 220.0f * i / SR);
        kl[i] = (i >= N / 2) ? 0.9f * sinf(TWO_PI * 1000.0f * i / SR) : 0.0f;
        kr[i] = 0.0f;
    }
    void *u = bk_unit_new(&bk_glue_compressor_class, SR);
    bk_glue_compressor_class.set_param(u, BK_GLUE_COMPRESSOR_THRESHOLD, -30.0f);
    bk_glue_compressor_class.set_param(u, BK_GLUE_COMPRESSOR_SPEED, 1.0f);
    bk_glue_compressor_class.set_param(u, BK_GLUE_COMPRESSOR_SIDECHAIN, 1.0f);
    bk_glue_compressor_class.process(u, (const float *const[]){ l, r, kl, kr }, (float *[]){ ol, orr }, N);
    float before = rms(ol, N / 4, N / 2), after = rms(orr, 3 * N / 4, N);
    CHECK(after < 0.5f * before, "glue: a one-sided key ducks both sides: %g -> %g", before, after);
    bk_unit_free(u);
}

static void test_mixer_sidechain(void) {
    /* bass ducked by a kick whose fader is down, keyed pre-fader */
    bk_mixer_builder *m = bk_mixer_builder_new("sc", "Sidechain");
    int kick = bk_mixer_add_input(m, "kick", 1, BK_MIXER_MASTER);
    int bass = bk_mixer_add_input(m, "bass", 1, BK_MIXER_MASTER);
    int duck = bk_mixer_insert(m, bass, &bk_compressor_class, "duck");
    bk_mixer_insert_set(m, duck, BK_COMPRESSOR_THRESHOLD, -30.0f);
    bk_mixer_insert_set(m, duck, BK_COMPRESSOR_RELEASE, 0.05f);
    bk_mixer_set(m, kick, BK_MIXER_LEVEL, -80.0f);
    CHECK(bk_mixer_sidechain(m, duck, kick, 1) == BK_OK, "sidechain: %s", bk_mixer_error(m));
    const bk_unit_class *mix = bk_mixer_build(m);
    CHECK(mix != NULL, "build: %s", mix ? "" : bk_mixer_error(m));
    if (!mix) { bk_mixer_builder_free(m); return; }
    static float ki[N], bi[N], ol[N], orr[N];
    for (int i = 0; i < N; i++) {
        bi[i] = 0.1f * sinf(TWO_PI * 220.0f * i / SR);
        ki[i] = (i >= N / 2) ? 0.9f * sinf(TWO_PI * 1000.0f * i / SR) : 0.0f;
    }
    void *u = bk_unit_new(mix, SR);
    CHECK(bk_compressor_class.get_param(bk_mixer_insert_unit(mix, u, duck, 0), BK_COMPRESSOR_SIDECHAIN) == 1.0f,
          "the insert listens to its key");
    mix->process(u, (const float *const[]){ ki, bi }, (float *[]){ ol, orr }, N);
    float before = rms(ol, N / 4, N / 2), after = rms(ol, 3 * N / 4, N);
    CHECK(after < 0.3f * before, "kick ducks the bass: %g -> %g", before, after);
    bk_unit_free(u);
    bk_mixer_class_free(mix);

    /* a mono compressor on a stereo path is doubled, each side keyed */
    m = bk_mixer_builder_new("sc2", "Sidechain 2");
    int pad = bk_mixer_add_input(m, "pad", 2, BK_MIXER_MASTER);
    int k2 = bk_mixer_add_input(m, "kick", 1, BK_MIXER_MASTER);
    int comp = bk_mixer_insert(m, pad, &bk_compressor_class, "comp");
    int glue = bk_mixer_insert(m, BK_MIXER_MASTER, &bk_glue_compressor_class, "glue");
    int verb = bk_mixer_add_bus(m, "verb", BK_MIXER_MASTER);
    int plate = bk_mixer_insert(m, verb, &bk_plate_class, "plate");
    CHECK(bk_mixer_sidechain(m, comp, k2, 0) == BK_OK, "doubled insert keyed");
    mix = bk_mixer_build(m);
    CHECK(mix && mix->num_inputs == 3, "stereo pad + mono kick: 3 inputs (%s)", mix ? "" : bk_mixer_error(m));
    if (mix) {
        u = bk_unit_new(mix, SR);
        CHECK(bk_mixer_insert_unit(mix, u, comp, 1) != NULL, "compressor doubled");
        bk_unit_free(u);
        bk_mixer_class_free(mix);
    } else {
        bk_mixer_builder_free(m);
    }
    (void)glue; (void)plate;

    /* errors */
    m = bk_mixer_builder_new("sc3", "Sidechain 3");
    int a = bk_mixer_add_input(m, "a", 1, BK_MIXER_MASTER);
    int bus = bk_mixer_add_bus(m, "bus", BK_MIXER_MASTER);
    int b2 = bk_mixer_add_input(m, "b", 1, bus);
    int ca = bk_mixer_insert(m, a, &bk_compressor_class, "c");
    int pl = bk_mixer_insert(m, bus, &bk_plate_class, "plate");
    CHECK(bk_mixer_sidechain(m, pl, a, 0) != BK_OK, "no key input: refused");
    bk_mixer_builder_free(m);
    m = bk_mixer_builder_new("sc3b", "Sidechain 3b");
    a = bk_mixer_add_input(m, "a", 1, BK_MIXER_MASTER);
    b2 = bk_mixer_add_input(m, "b", 1, BK_MIXER_MASTER);
    ca = bk_mixer_insert(m, a, &bk_compressor_class, "c");
    CHECK(bk_mixer_sidechain(m, ca, b2, 0) == BK_OK && bk_mixer_sidechain(m, ca, b2, 1) != BK_OK,
          "one key per insert");
    bk_mixer_builder_free(m);
    m = bk_mixer_builder_new("sc4", "Sidechain 4");
    a = bk_mixer_add_input(m, "a", 1, BK_MIXER_MASTER);
    ca = bk_mixer_insert(m, a, &bk_compressor_class, "c");
    CHECK(bk_mixer_sidechain(m, ca, BK_MIXER_MASTER, 0) != BK_OK, "key from downstream: loop refused");
    CHECK(bk_mixer_sidechain(m, ca, a, 0) != BK_OK, "key from its own strip: loop refused");
    bk_mixer_builder_free(m);
    m = bk_mixer_builder_new("sc5", "Sidechain 5");
    a = bk_mixer_add_input(m, "a", 1, BK_MIXER_MASTER);
    b2 = bk_mixer_add_input(m, "b", 1, BK_MIXER_MASTER);
    int cA = bk_mixer_insert(m, a, &bk_compressor_class, "c");
    int cB = bk_mixer_insert(m, b2, &bk_compressor_class, "c");
    CHECK(bk_mixer_sidechain(m, cA, b2, 0) == BK_OK, "b keys a");
    CHECK(bk_mixer_sidechain(m, cB, a, 0) != BK_OK, "a keying b back would be a cycle: refused");
    bk_mixer_builder_free(m);
    (void)ca;
}

void test_sidechain(void) {
    test_compressor_key();
    test_glue_key();
    test_mixer_sidechain();
}
