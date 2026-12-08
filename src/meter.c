/*
 * Meter engines — see include/bekkr/meter.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Snapshots are handed between threads with a sequence counter: the
 * writer makes the counter odd, copies, makes it even again; a reader
 * retries until it copied between two equal, even counts.
 */
#include <math.h>
#include <string.h>

#include "internal.h"
#include "bekkr/meter.h"

#if defined(__GNUC__) || defined(__clang__)
#define METER_FENCE() __atomic_thread_fence(__ATOMIC_SEQ_CST)
#elif defined(_MSC_VER)
#include <intrin.h>
#define METER_FENCE() _ReadWriteBarrier()   /* x86/x64: stores are ordered */
#else
#define METER_FENCE() ((void)0)
#endif

#define PUBLISH_SECONDS 0.002

float bk_meter_db(float amplitude) {
    if (!(amplitude > 1e-6f)) return BK_METER_FLOOR_DB;
    float db = 20.0f * log10f(amplitude);
    return db > BK_METER_FLOOR_DB ? db : BK_METER_FLOOR_DB;
}

static float clampf(float v, float lo, float hi) {
    if (!(v == v)) return lo;
    return v < lo ? lo : (v > hi ? hi : v);
}

void bk_level_meter_set_ballistics(bk_level_meter *m, const bk_level_ballistics *b) {
    bk_level_ballistics d = BK_LEVEL_BALLISTICS_DEFAULT;
    if (b) d = *b;
    d.fall = clampf(d.fall, 1.0f, 200.0f);
    d.hold = clampf(d.hold, 0.0f, 10.0f);
    d.window = clampf(d.window, 0.01f, 3.0f);
    d.clip = clampf(d.clip, -20.0f, 6.0f);
    m->ballistics = d;
    m->fall_mul = powf(10.0f, -d.fall / (20.0f * (float)m->sample_rate));
    m->hold_samples = (int32_t)(d.hold * m->sample_rate);
    m->rms_coef = (float)(1.0 - exp(-1.0 / (d.window * m->sample_rate)));
    m->clip_level = powf(10.0f, d.clip / 20.0f);
}

void bk_level_meter_init(bk_level_meter *m, float sample_rate) {
    memset(m, 0, sizeof(*m));
    m->sample_rate = sample_rate > 0.0f ? sample_rate : 48000.0f;
    bk_level_meter_set_ballistics(m, NULL);
    bk_level_meter_clear(m);
}

static void publish(bk_level_meter *m) {
    m->sequence = m->sequence + 1;   /* odd: writing */
    METER_FENCE();
    bk_level_snapshot *s = &m->snap;
    s->frames = m->frames;
    for (int c = 0; c < 2; c++) {
        s->peak[c] = m->peak[c];
        s->hold[c] = m->hold[c];
        s->mean_square[c] = m->mean_square[c];
        s->max[c] = m->max[c];
        s->clips[c] = m->clips[c];
    }
    METER_FENCE();
    m->sequence = m->sequence + 1;   /* even: done */
    m->until_publish = (int32_t)(PUBLISH_SECONDS * m->sample_rate);
}

void bk_level_meter_clear(bk_level_meter *m) {
    for (int c = 0; c < 2; c++) {
        m->peak[c] = m->hold[c] = m->mean_square[c] = m->max[c] = 0.0f;
        m->hold_left[c] = 0;
        m->clips[c] = 0;
    }
    m->reset_seen = m->reset_request;
    publish(m);
}

static inline void side(bk_level_meter *m, int c, float x) {
    float a = fabsf(x);
    float p = m->peak[c] * m->fall_mul;
    if (a > p) p = a;
    if (p < 1e-7f) p = 0.0f;
    m->peak[c] = p;
    if (p >= m->hold[c]) {
        m->hold[c] = p;
        m->hold_left[c] = m->hold_samples;
    } else if (m->hold_left[c] > 0) {
        m->hold_left[c]--;
    } else {
        m->hold[c] = p;
    }
    float ms = m->mean_square[c] + m->rms_coef * (a * a - m->mean_square[c]);
    m->mean_square[c] = ms < 1e-14f ? 0.0f : ms;
    if (a > m->max[c]) m->max[c] = a;
    if (a >= m->clip_level) m->clips[c]++;
}

static inline void check_reset(bk_level_meter *m) {
    uint32_t r = m->reset_request;
    if (r != m->reset_seen) {
        m->reset_seen = r;
        m->max[0] = m->max[1] = 0.0f;
        m->clips[0] = m->clips[1] = 0;
    }
}

void bk_level_meter_tick(bk_level_meter *m, float l, float r) {
    check_reset(m);
    side(m, 0, l);
    side(m, 1, r);
    m->frames++;
    if (--m->until_publish <= 0) publish(m);
}

void bk_level_meter_process(bk_level_meter *m, const float *l, const float *r, int frames) {
    check_reset(m);
    if (!r) r = l;
    for (int i = 0; i < frames; i++) {
        side(m, 0, l[i]);
        side(m, 1, r[i]);
    }
    m->frames += (uint64_t)(frames > 0 ? frames : 0);
    m->until_publish -= frames;
    if (m->until_publish <= 0) publish(m);
}

void bk_level_meter_read(const bk_level_meter *m, bk_meter_stamp *stamp, bk_level_reading *out) {
    bk_level_snapshot s;
    uint32_t a, b;
    for (int tries = 0;; tries++) {
        a = m->sequence;
        METER_FENCE();
        memcpy(&s, (const void *)&m->snap, sizeof s);
        METER_FENCE();
        b = m->sequence;
        if (a == b && !(a & 1u)) break;
        if (tries > 1000) break;   /* writer stuck mid-publish: take what we have */
    }
    if (stamp) {
        stamp->frames = s.frames;
        stamp->sequence = a / 2u;
    }
    if (!out) return;
    for (int c = 0; c < 2; c++) {
        out->peak[c] = bk_meter_db(s.peak[c]);
        out->peak_hold[c] = bk_meter_db(s.hold[c]);
        out->rms[c] = bk_meter_db(sqrtf(s.mean_square[c]));
        out->max_peak[c] = bk_meter_db(s.max[c]);
        out->clips[c] = s.clips[c];
    }
}

void bk_level_meter_request_reset(bk_level_meter *m) {
    m->reset_request = m->reset_request + 1;
}
