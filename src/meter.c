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

#include "meter_common.h"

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
    s->cross = m->cross;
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
    m->cross = 0.0f;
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
        /* restart from the needle, so the max never reads under it */
        m->max[0] = m->peak[0];
        m->max[1] = m->peak[1];
        m->clips[0] = m->clips[1] = 0;
    }
}

static inline void cross(bk_level_meter *m, float l, float r) {
    float x = m->cross + m->rms_coef * (l * r - m->cross);
    m->cross = fabsf(x) < 1e-14f ? 0.0f : x;
}

void bk_level_meter_tick(bk_level_meter *m, float l, float r) {
    check_reset(m);
    side(m, 0, l);
    side(m, 1, r);
    cross(m, l, r);
    m->frames++;
    if (--m->until_publish <= 0) publish(m);
}

void bk_level_meter_process(bk_level_meter *m, const float *l, const float *r, int frames) {
    check_reset(m);
    if (!r) r = l;
    for (int i = 0; i < frames; i++) {
        side(m, 0, l[i]);
        side(m, 1, r[i]);
        cross(m, l[i], r[i]);
    }
    m->frames += (uint64_t)(frames > 0 ? frames : 0);
    m->until_publish -= frames;
    if (m->until_publish <= 0) publish(m);
}

static uint32_t take(const bk_level_meter *m, bk_level_snapshot *s) {
    uint32_t a, b;
    for (int tries = 0;; tries++) {
        a = m->sequence;
        METER_FENCE();
        memcpy(s, (const void *)&m->snap, sizeof *s);
        METER_FENCE();
        b = m->sequence;
        if (a == b && !(a & 1u)) break;
        if (tries > 1000) break;   /* writer stuck mid-publish: take what we have */
    }
    return a;
}

void bk_level_meter_read_stereo(const bk_level_meter *m, bk_meter_stamp *stamp,
                                bk_stereo_reading *out) {
    bk_level_snapshot s;
    uint32_t a = take(m, &s);
    if (stamp) {
        stamp->frames = s.frames;
        stamp->sequence = a / 2u;
    }
    if (!out) return;
    double l = s.mean_square[0], r = s.mean_square[1];
    const double quiet = 1e-12;   /* -120 dB */
    if (l < quiet && r < quiet) {
        out->correlation = 0.0f;
        out->balance = 0.0f;
        return;
    }
    double c = (l > quiet && r > quiet) ? s.cross / sqrt(l * r) : 0.0;
    out->correlation = (float)(c > 1.0 ? 1.0 : (c < -1.0 ? -1.0 : c));
    double bal = 10.0 * log10((r > quiet ? r : quiet) / (l > quiet ? l : quiet));
    out->balance = (float)bal;
}

void bk_level_meter_read(const bk_level_meter *m, bk_meter_stamp *stamp, bk_level_reading *out) {
    bk_level_snapshot s;
    uint32_t a = take(m, &s);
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

/* ── Gain reduction ───────────────────────────────────────────────── */

static void gr_publish(bk_gr_meter *m) {
    float now = m->deepest_db;
    if (m->lowest_gain < 1.0f) {
        float g = -bk_meter_db(m->lowest_gain);
        if (g > now) now = g;
    }
    if (now > m->max_db) m->max_db = now;
    m->sequence = m->sequence + 1;
    METER_FENCE();
    m->snap_frames = m->frames;
    m->snap_now = now;
    m->snap_max = m->max_db;
    METER_FENCE();
    m->sequence = m->sequence + 1;
    m->deepest_db = 0.0f;
    m->lowest_gain = 1.0f;
    m->until_publish = (int32_t)(PUBLISH_SECONDS * m->sample_rate);
}

void bk_gr_meter_init(bk_gr_meter *m, float sample_rate) {
    memset(m, 0, sizeof(*m));
    m->sample_rate = sample_rate > 0.0f ? sample_rate : 48000.0f;
    bk_gr_meter_clear(m);
}

void bk_gr_meter_clear(bk_gr_meter *m) {
    m->deepest_db = 0.0f;
    m->lowest_gain = 1.0f;
    m->max_db = 0.0f;
    m->reset_seen = m->reset_request;
    gr_publish(m);
}

static inline void gr_step(bk_gr_meter *m) {
    if (m->reset_request != m->reset_seen) {
        m->reset_seen = m->reset_request;
        m->max_db = 0.0f;
    }
    m->frames++;
    if (--m->until_publish <= 0) gr_publish(m);
}

void bk_gr_meter_tick_db(bk_gr_meter *m, float reduction_db) {
    if (reduction_db > m->deepest_db) m->deepest_db = reduction_db;
    gr_step(m);
}

void bk_gr_meter_tick_gain(bk_gr_meter *m, float gain) {
    if (gain < m->lowest_gain) m->lowest_gain = gain;
    gr_step(m);
}

void bk_gr_meter_read(const bk_gr_meter *m, bk_meter_stamp *stamp, bk_dynamics_reading *out) {
    uint32_t a, b;
    uint64_t frames;
    float now, max;
    for (int tries = 0;; tries++) {
        a = m->sequence;
        METER_FENCE();
        frames = m->snap_frames;
        now = m->snap_now;
        max = m->snap_max;
        METER_FENCE();
        b = m->sequence;
        if ((a == b && !(a & 1u)) || tries > 1000) break;
    }
    if (stamp) {
        stamp->frames = frames;
        stamp->sequence = a / 2u;
    }
    if (out) {
        out->gain_reduction = now > 0.0f ? -now : 0.0f;
        out->max_gain_reduction = max > 0.0f ? -max : 0.0f;
    }
}

void bk_gr_meter_request_reset(bk_gr_meter *m) {
    m->reset_request = m->reset_request + 1;
}
