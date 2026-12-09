/*
 * Meter tests.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include "test.h"

#define SR 48000.0f

static int near_db(float a, float b, float tol) { return fabsf(a - b) < tol; }

static void sine(float *x, int n, float amp, float hz) {
    for (int i = 0; i < n; i++) x[i] = amp * sinf(6.2831853f * hz * (float)i / SR);
}

static void test_level_engine(void) {
    static float x[48000], z[48000];
    bk_level_meter m;
    bk_level_reading r;
    bk_meter_stamp st;
    bk_level_meter_init(&m, SR);
    bk_level_meter_read(&m, &st, &r);
    CHECK(r.peak[0] == BK_METER_FLOOR_DB && r.rms[1] == BK_METER_FLOOR_DB && st.frames == 0,
          "silence reads the floor");

    sine(x, 48000, 0.5f, 1000.0f);
    bk_level_meter_process(&m, x, NULL, 48000);
    bk_level_meter_read(&m, &st, &r);
    CHECK(st.frames == 48000 && st.sequence > 0, "stamp: %llu frames", (unsigned long long)st.frames);
    CHECK(near_db(r.peak[0], -6.02f, 0.1f) && near_db(r.peak[1], -6.02f, 0.1f), "peak %g", r.peak[0]);
    /* exponential averaging: after 1 s (3.3 time constants) within 0.2 dB */
    CHECK(near_db(r.rms[0], -9.03f, 0.2f), "rms of a sine is 3 dB under its peak: %g", r.rms[0]);
    CHECK(near_db(r.max_peak[0], -6.02f, 0.05f) && r.clips[0] == 0, "max peak, no clips");

    /* falls 20 dB/s with no hold; the hold marker stays 1.5 s */
    for (int i = 0; i < 48000; i++) z[i] = 0.0f;
    bk_level_meter_process(&m, z, NULL, 24000);
    bk_level_meter_read(&m, NULL, &r);
    CHECK(near_db(r.peak[0], -16.02f, 0.2f), "half a second later the needle fell 10 dB: %g", r.peak[0]);
    CHECK(near_db(r.peak_hold[0], -6.02f, 0.1f), "hold marker still up: %g", r.peak_hold[0]);
    bk_level_meter_process(&m, z, NULL, 48000);
    bk_level_meter_read(&m, NULL, &r);
    CHECK(near_db(r.peak_hold[0], r.peak[0], 0.01f), "after the hold it follows the needle");
    CHECK(near_db(r.max_peak[0], -6.02f, 0.05f), "max peak latches");

    /* clips and the clip level */
    x[100] = 1.0f;
    x[200] = -1.2f;
    bk_level_meter_process(&m, x, NULL, 1000);
    bk_level_meter_read(&m, NULL, &r);
    CHECK(r.clips[0] == 2 && near_db(r.max_peak[0], 1.58f, 0.05f), "clips %u", r.clips[0]);
    bk_level_ballistics b = BK_LEVEL_BALLISTICS_DEFAULT;
    b.clip = -6.0206f;
    bk_level_meter_set_ballistics(&m, &b);
    bk_level_meter_request_reset(&m);
    sine(x, 4800, 0.5f, 1000.0f);
    bk_level_meter_process(&m, x, NULL, 4800);
    bk_level_meter_read(&m, NULL, &r);
    CHECK(r.clips[0] >= 8 && r.clips[0] <= 300, "reset, then clips counted at -6 dB: %u", r.clips[0]);
    CHECK(r.max_peak[0] >= r.peak[0], "the max restarts from the needle, never under it");

    /* stereo sides are separate */
    bk_level_meter_clear(&m);
    bk_level_meter_process(&m, x, z, 4800);
    bk_level_meter_read(&m, NULL, &r);
    CHECK(r.peak[1] == BK_METER_FLOOR_DB && r.peak[0] > -7.0f, "left and right");
}

static void test_level_unit(void) {
    static float l[4800], r[4800], ol[4800], orr[4800], pk[4800], rm[4800];
    sine(l, 4800, 0.25f, 500.0f);
    sine(r, 4800, 0.5f, 500.0f);
    void *u = bk_unit_new(&bk_level_meter_class, SR);
    bk_level_meter_class.set_param(u, BK_LEVEL_METER_WINDOW, 0.01f);
    bk_level_meter_class.process(u, (const float *const[]){ l, r }, (float *[]){ ol, orr, pk, rm }, 4800);
    CHECK(ol[1234] == l[1234] && orr[1234] == r[1234], "passes audio through");
    CHECK(fabsf(pk[4799] - 0.5f) < 0.02f && fabsf(rm[4799] - 0.3536f) < 0.03f,
          "control outputs follow the louder side: %g %g", pk[4799], rm[4799]);
    bk_level_reading rd;
    bk_level_meter_read(&((bk_level_meter_unit *)u)->meter, NULL, &rd);
    CHECK(near_db(rd.peak[0], -12.04f, 0.2f) && near_db(rd.peak[1], -6.02f, 0.2f), "readable");
    bk_unit_free(u);
}

static void test_channel_meters(void) {
    static float in[4800], ol[4800], orr[4800], pl[4800], pr[4800];
    for (int i = 0; i < 4800; i++) in[i] = 0.5f;
    bk_channel c;
    bk_channel_init(&c, SR);
    bk_channel_set_param(&c, BK_CHANNEL_LEVEL, -6.0206f);
    bk_channel_reset(&c);
    bk_channel_process(&c, in, in, ol, orr, pl, pr, 4800);
    bk_level_reading post, pre;
    bk_level_meter_read(bk_channel_level_meter(&c, 0), NULL, &post);
    bk_level_meter_read(bk_channel_level_meter(&c, 1), NULL, &pre);
    CHECK(near_db(post.peak[0], -12.04f, 0.05f) && near_db(pre.peak[0], -6.02f, 0.05f),
          "post and pre meters: %g %g", post.peak[0], pre.peak[0]);
    bk_channel_set_param(&c, BK_CHANNEL_METER, BK_CHANNEL_METER_OFF);
    bk_channel_reset(&c);
    bk_channel_process(&c, in, in, ol, orr, pl, pr, 4800);
    bk_level_meter_read(bk_channel_level_meter(&c, 0), NULL, &post);
    CHECK(post.peak[0] == BK_METER_FLOOR_DB, "metering off");
}

static int find_param(const bk_unit_class *cls, const char *id) {
    for (int i = 0; i < cls->num_params; i++)
        if (strcmp(cls->params[i].id, id) == 0) return i;
    return -1;
}

static void test_mixer_meters(void) {
    bk_mixer_builder *m = bk_mixer_builder_new("metered", "Metered");
    int bus = bk_mixer_add_bus(m, "bus", BK_MIXER_MASTER);
    int a = bk_mixer_add_input(m, "a", 1, bus);
    int b = bk_mixer_add_input(m, "b", 2, BK_MIXER_MASTER);
    bk_mixer_set(m, b, BK_MIXER_LEVEL, -80.0f);
    CHECK(bk_mixer_add_bus(m, "meter", BK_MIXER_MASTER) < 0, "'meter' is reserved");
    bk_mixer_builder_free(m);

    m = bk_mixer_builder_new("metered", "Metered");
    bus = bk_mixer_add_bus(m, "bus", BK_MIXER_MASTER);
    a = bk_mixer_add_input(m, "a", 1, bus);
    b = bk_mixer_add_input(m, "b", 2, BK_MIXER_MASTER);
    bk_mixer_set(m, b, BK_MIXER_LEVEL, -80.0f);
    int verb = bk_mixer_add_bus(m, "verb", BK_MIXER_MASTER);
    bk_mixer_send(m, a, verb, -6.0f, 0);
    int lufs = bk_mixer_insert(m, BK_MIXER_MASTER, &bk_loudness_meter_class, "lufs");
    int dly = bk_mixer_insert(m, verb, &bk_delay_class, "delay");
    const bk_unit_class *cls = bk_mixer_build(m);
    CHECK(cls != NULL, "metered mixer: %s", cls ? "" : bk_mixer_error(m));
    if (!cls) { bk_mixer_builder_free(m); return; }
    CHECK(find_param(cls, "meter.mode") >= 0 && find_param(cls, "meter.clip") >= 0, "meter params");
    void *u = bk_unit_new(cls, SR);
    static float i0[4800], i1[4800], i2[4800], o0[4800], o1[4800];
    for (int i = 0; i < 4800; i++) { i0[i] = 1.0f; i1[i] = 0.2f; i2[i] = 0.4f; }
    cls->process(u, (const float *const[]){ i0, i1, i2 }, (float *[]){ o0, o1 }, 4800);
    bk_level_reading r;
    bk_meter_stamp st;
    CHECK(bk_mixer_meter_level(cls, u, a, 0, &st, &r) == BK_OK, "read a strip");
    CHECK(near_db(r.peak[0], -3.01f, 0.05f) && near_db(r.peak[1], -3.01f, 0.05f), "a: panned centre, %g", r.peak[0]);
    CHECK(st.frames >= 4700, "stamp frames %llu", (unsigned long long)st.frames);
    bk_mixer_meter_level(cls, u, b, 0, NULL, &r);
    CHECK(r.peak[0] == BK_METER_FLOOR_DB, "b post-fader: silent");
    bk_mixer_meter_level(cls, u, b, 1, NULL, &r);
    CHECK(near_db(r.peak[0], -13.98f, 0.05f) && near_db(r.peak[1], -7.96f, 0.05f), "b pre-fader: %g %g", r.peak[0], r.peak[1]);
    bk_mixer_meter_level(cls, u, BK_MIXER_MASTER, 0, NULL, &r);
    CHECK(r.peak[0] > -3.5f, "master");
    CHECK(bk_mixer_meter_level(cls, u, 99, 0, NULL, &r) == BK_ERR_ARGUMENT, "no such strip");
    CHECK(bk_mixer_insert_class(cls, lufs) == &bk_loudness_meter_class, "insert class");
    bk_loudness_meter_unit *lm = (bk_loudness_meter_unit *)bk_mixer_insert_unit(cls, u, lufs, 0);
    CHECK(lm && !bk_mixer_insert_unit(cls, u, lufs, 1), "insert unit, no second side");
    CHECK(bk_mixer_insert_unit(cls, u, dly, 1) != NULL, "a mono insert on a bus is a pair");
    if (lm) {
        bk_loudness_reading lr;
        bk_loudness_meter_read(&lm->meter, NULL, &lr);
        CHECK(lr.true_peak[0] > -4.0f, "loudness meter on the master: %g dBTP", lr.true_peak[0]);
    }

    /* reset latches, metering mode off */
    /* a fast needle falls away in a second of silence; then reset */
    cls->set_param(u, find_param(cls, "meter.fall"), 200.0f);
    for (int i = 0; i < 4800; i++) i0[i] = 0.0f;
    for (int k = 0; k < 10; k++)
        cls->process(u, (const float *const[]){ i0, i1, i2 }, (float *[]){ o0, o1 }, 4800);
    bk_mixer_meter_reset(cls, u, -1);
    cls->process(u, (const float *const[]){ i0, i1, i2 }, (float *[]){ o0, o1 }, 4800);
    bk_mixer_meter_level(cls, u, a, 0, NULL, &r);
    CHECK(r.max_peak[0] == BK_METER_FLOOR_DB, "reset clears the latched max");
    cls->set_param(u, find_param(cls, "meter.mode"), BK_CHANNEL_METER_POST);
    bk_mixer_meter_reset(cls, u, -1);
    for (int i = 0; i < 4800; i++) i0[i] = 1.0f;
    cls->reset(u);
    cls->process(u, (const float *const[]){ i0, i1, i2 }, (float *[]){ o0, o1 }, 4800);
    bk_mixer_meter_level(cls, u, b, 1, NULL, &r);
    CHECK(r.peak[0] == BK_METER_FLOOR_DB, "post-only: no pre-fader reading");
    bk_mixer_meter_level(cls, u, a, 0, NULL, &r);
    CHECK(r.peak[0] > -3.1f, "post still metered");
    bk_unit_free(u);
    bk_mixer_class_free(cls);
}

/* ── Loudness: the EBU Tech 3341 / 3342 reference cases ───────────── */

/* Feeds `seconds` of a stereo 1 kHz sine at `dbfs` peak per channel. */
static void feed_sine(bk_loudness_meter *m, float dbfs, float seconds, double *phase) {
    static float l[4800];
    float a = powf(10.0f, dbfs / 20.0f);
    int total = (int)(seconds * SR);
    for (int done = 0; done < total; ) {
        int n = total - done < 4800 ? total - done : 4800;
        for (int i = 0; i < n; i++) {
            l[i] = a * (float)sin(*phase);
            *phase += 6.283185307179586 * 1000.0 / SR;
        }
        bk_loudness_meter_process(m, l, l, n);
        done += n;
    }
}

static void test_loudness(void) {
    static bk_loudness_meter m;   /* large: histograms */
    bk_loudness_reading r;
    double ph = 0.0;
    bk_loudness_meter_init(&m, SR);
    bk_loudness_meter_read(&m, NULL, &r);
    CHECK(r.momentary == BK_METER_FLOOR_DB && r.integrated == BK_METER_FLOOR_DB && r.range == 0.0f,
          "nothing measured yet");

    feed_sine(&m, -23.0f, 20.0f, &ph);
    bk_loudness_meter_read(&m, NULL, &r);
    CHECK(near_db(r.momentary, -23.0f, 0.1f) && near_db(r.short_term, -23.0f, 0.1f) &&
          near_db(r.integrated, -23.0f, 0.1f), "-23 dBFS sine reads -23 LUFS: %g %g %g",
          r.momentary, r.short_term, r.integrated);
    CHECK(near_db(r.true_peak[0], -23.0f, 0.1f), "true peak of a 1 kHz sine: %g", r.true_peak[0]);

    bk_loudness_meter_init(&m, SR);
    feed_sine(&m, -33.0f, 20.0f, &ph);
    bk_loudness_meter_read(&m, NULL, &r);
    CHECK(near_db(r.integrated, -33.0f, 0.1f), "-33: %g", r.integrated);

    /* relative gate: the quiet parts 13 LU down do not count */
    bk_loudness_meter_init(&m, SR);
    feed_sine(&m, -36.0f, 10.0f, &ph);
    feed_sine(&m, -23.0f, 60.0f, &ph);
    feed_sine(&m, -36.0f, 10.0f, &ph);
    bk_loudness_meter_read(&m, NULL, &r);
    CHECK(near_db(r.integrated, -23.0f, 0.1f), "relative gate: %g", r.integrated);
    CHECK(near_db(r.max_momentary, -23.0f, 0.1f), "max momentary %g", r.max_momentary);

    /* absolute gate: silence does not count */
    bk_loudness_meter_init(&m, SR);
    feed_sine(&m, -23.0f, 10.0f, &ph);
    feed_sine(&m, -200.0f, 20.0f, &ph);
    bk_loudness_meter_read(&m, NULL, &r);
    CHECK(near_db(r.integrated, -23.0f, 0.1f), "absolute gate: %g", r.integrated);
    CHECK(r.momentary == BK_METER_FLOOR_DB, "silence reads the floor now");

    /* loudness range: 20 s at -20 then 20 s at -30 spans 10 LU */
    bk_loudness_meter_init(&m, SR);
    feed_sine(&m, -20.0f, 20.0f, &ph);
    feed_sine(&m, -30.0f, 20.0f, &ph);
    bk_loudness_meter_read(&m, NULL, &r);
    CHECK(fabsf(r.range - 10.0f) < 1.0f, "loudness range: %g LU", r.range);

    /* reset from another thread's point of view: latched values clear */
    bk_loudness_meter_request_reset(&m);
    feed_sine(&m, -26.0f, 5.0f, &ph);
    bk_loudness_meter_read(&m, NULL, &r);
    CHECK(near_db(r.integrated, -26.0f, 0.15f) && near_db(r.max_short_term, -26.0f, 0.5f),
          "after reset: %g %g", r.integrated, r.max_short_term);

    /* true peak between samples: a quarter-rate sine sampled at 45
     * degrees has samples at 0.707 of its peak */
    static float tp[48000];
    for (int i = 0; i < 48000; i++) tp[i] = 0.5f * sinf(1.5707963f * (float)i + 0.7853982f);
    bk_loudness_meter_init(&m, SR);
    bk_loudness_meter_process(&m, tp, tp, 48000);
    bk_loudness_meter_read(&m, NULL, &r);
    CHECK(r.true_peak[0] > -6.02f - 0.5f && r.true_peak[0] < -6.02f + 0.2f,
          "true peak finds the peak between samples: %g dBTP (samples at -9.03)", r.true_peak[0]);
}

static void test_stereo(void) {
    static float a[48000], b[48000], n2[48000];
    sine(a, 48000, 0.5f, 300.0f);
    for (int i = 0; i < 48000; i++) { b[i] = -a[i]; n2[i] = 0.5f * bk_test_noise(); }
    bk_level_meter m;
    bk_stereo_reading s;
    bk_level_meter_init(&m, SR);
    bk_level_meter_read_stereo(&m, NULL, &s);
    CHECK(s.correlation == 0.0f && s.balance == 0.0f, "silence: 0, 0");
    bk_level_meter_process(&m, a, a, 48000);
    bk_level_meter_read_stereo(&m, NULL, &s);
    CHECK(s.correlation > 0.99f && fabsf(s.balance) < 0.01f, "mono: %g", s.correlation);
    bk_level_meter_clear(&m);
    bk_level_meter_process(&m, a, b, 48000);
    bk_level_meter_read_stereo(&m, NULL, &s);
    CHECK(s.correlation < -0.99f, "out of phase: %g", s.correlation);
    bk_level_meter_clear(&m);
    bk_level_meter_process(&m, a, n2, 48000);
    bk_level_meter_read_stereo(&m, NULL, &s);
    CHECK(fabsf(s.correlation) < 0.1f, "unrelated: %g", s.correlation);
    for (int i = 0; i < 48000; i++) b[i] = 0.5f * a[i];
    bk_level_meter_clear(&m);
    bk_level_meter_process(&m, a, b, 48000);
    bk_level_meter_read_stereo(&m, NULL, &s);
    CHECK(near_db(s.balance, -6.02f, 0.05f), "right 6 dB down: %g", s.balance);
}

static void test_gain_reduction(void) {
    static float x[48000], y[48000];
    sine(x, 48000, 0.9f, 200.0f);
    void *u = bk_unit_new(&bk_compressor_class, SR);
    bk_meter_kind kind;
    bk_gr_meter *gm = (bk_gr_meter *)bk_compressor_class.meter(u, 0, &kind);
    CHECK(gm && kind == BK_METER_GAIN_REDUCTION && !bk_compressor_class.meter(u, 1, &kind), "one GR meter");
    bk_dynamics_reading r;
    bk_gr_meter_read(gm, NULL, &r);
    CHECK(r.gain_reduction == 0.0f && r.max_gain_reduction == 0.0f, "nothing yet");
    bk_compressor_class.set_param(u, BK_COMPRESSOR_THRESHOLD, -30.0f);
    bk_compressor_class.set_param(u, BK_COMPRESSOR_RELEASE, 0.05f);
    bk_compressor_class.process(u, (const float *const[]){ x, x }, (float *[]){ y }, 48000);
    bk_gr_meter_read(gm, NULL, &r);
    CHECK(r.gain_reduction < -10.0f && r.max_gain_reduction <= r.gain_reduction, "loud input is turned down: %g (max %g)",
          r.gain_reduction, r.max_gain_reduction);
    for (int i = 0; i < 48000; i++) x[i] = 0.0f;
    bk_compressor_class.process(u, (const float *const[]){ x, x }, (float *[]){ y }, 48000);
    bk_gr_meter_read(gm, NULL, &r);
    float held = r.max_gain_reduction;
    CHECK(r.gain_reduction > -0.5f && held < -10.0f, "released, the max stays: %g %g", r.gain_reduction, held);
    bk_gr_meter_request_reset(gm);
    bk_compressor_class.process(u, (const float *const[]){ x, x }, (float *[]){ y }, 480);
    bk_gr_meter_read(gm, NULL, &r);
    CHECK(r.max_gain_reduction > -0.5f, "reset clears the max: %g", r.max_gain_reduction);
    bk_unit_free(u);

    /* the limiter reports in gain terms */
    sine(x, 48000, 1.0f, 200.0f);
    u = bk_unit_new(&bk_maximizer_class, SR);
    bk_maximizer_class.set_param(u, BK_MAXIMIZER_DRIVE, 12.0f);
    bk_maximizer_class.process(u, (const float *const[]){ x, x }, (float *[]){ y, y }, 48000);
    gm = (bk_gr_meter *)bk_maximizer_class.meter(u, 0, &kind);
    bk_gr_meter_read(gm, NULL, &r);
    CHECK(r.max_gain_reduction < -10.0f, "limiter: %g", r.max_gain_reduction);
    bk_unit_free(u);
}

void test_meters(void) {
    test_level_engine();
    test_level_unit();
    test_channel_meters();
    test_mixer_meters();
    test_loudness();
    test_stereo();
    test_gain_reduction();
}
