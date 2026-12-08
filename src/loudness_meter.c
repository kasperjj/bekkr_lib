/*
 * Loudness meter engine and unit — see include/bekkr/meter.h and
 * include/bekkr/loudness_meter.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include <math.h>
#include <string.h>

#include "internal.h"
#include "dsp_filter.h"
#include "dsp_kweight.h"
#include "meter_common.h"
#include "bekkr/loudness_meter.h"

#define GATE_ABS (-70.0)
#define BIN_LU 0.1

static double lufs(double z) { return z > 0.0 ? -0.691 + 10.0 * log10(z) : -1e9; }
static float out_lufs(double l) {
    return l > (double)BK_METER_FLOOR_DB ? (float)l : BK_METER_FLOOR_DB;
}
static int bin_of(double l) {
    int b = (int)((l - GATE_ABS) / BIN_LU);
    return b < 0 ? 0 : (b >= BK_LOUDNESS_BINS ? BK_LOUDNESS_BINS - 1 : b);
}
static double bin_centre(int b) { return GATE_ABS + BIN_LU * (b + 0.5); }

/* Modified Bessel function of the first kind, order 0 (Kaiser window). */
static double bessel_i0(double x) {
    double sum = 1.0, term = 1.0;
    for (int k = 1; k < 40; k++) {
        term *= (x / (2.0 * k)) * (x / (2.0 * k));
        sum += term;
        if (term < 1e-12 * sum) break;
    }
    return sum;
}

/* 4x interpolator for true peak: a Kaiser-windowed sinc (beta 7), 64
 * taps, each phase normalized to unity gain at DC. In steady state it
 * never over-reads and under-reads at most about 0.4 dB, near the top of
 * the audio band at 48 kHz. */
static void true_peak_design(bk_loudness_meter *m) {
    const int n = 4 * BK_TRUE_PEAK_TAPS;
    const double c = (n - 1) / 2.0;
    for (int p = 0; p < 4; p++) {
        double sum = 0.0;
        for (int k = 0; k < BK_TRUE_PEAK_TAPS; k++) {
            int i = 4 * k + p;
            double x = (i - c) / 4.0;
            double s = fabs(x) < 1e-9 ? 1.0 : sin(BK_PI * x) / (BK_PI * x);
            double r = (i - c) / (n / 2.0);
            double w = bessel_i0(7.0 * sqrt(fmax(0.0, 1.0 - r * r))) / bessel_i0(7.0);
            m->tp_coef[p][k] = (float)(s * w);
            sum += s * w;
        }
        for (int k = 0; k < BK_TRUE_PEAK_TAPS; k++) m->tp_coef[p][k] = (float)(m->tp_coef[p][k] / sum);
    }
}

static void publish(bk_loudness_meter *m) {
    m->sequence = m->sequence + 1;
    METER_FENCE();
    bk_loudness_snapshot *s = &m->snap;
    s->frames = m->frames;
    s->momentary = m->momentary;
    s->short_term = m->short_term;
    s->integrated = m->integrated;
    s->range = m->range;
    s->max_momentary = m->max_momentary;
    s->max_short_term = m->max_short_term;
    s->true_peak[0] = m->tp_max[0];
    s->true_peak[1] = m->tp_max[1];
    METER_FENCE();
    m->sequence = m->sequence + 1;
}

static void clear_since_reset(bk_loudness_meter *m) {
    memset(m->gate_count, 0, sizeof m->gate_count);
    memset(m->gate_energy, 0, sizeof m->gate_energy);
    memset(m->range_count, 0, sizeof m->range_count);
    m->gate_sum = m->range_sum = 0.0;
    m->gate_n = m->range_n = 0;
    m->integrated = m->max_momentary = m->max_short_term = BK_METER_FLOOR_DB;
    m->range = 0.0f;
    m->tp_max[0] = m->tp_max[1] = 0.0f;
}

void bk_loudness_meter_clear(bk_loudness_meter *m) {
    memset(m->pre_s, 0, sizeof m->pre_s);
    memset(m->rlb_s, 0, sizeof m->rlb_s);
    memset(m->tp_hist, 0, sizeof m->tp_hist);
    memset(m->blocks, 0, sizeof m->blocks);
    m->tp_pos = 0;
    m->block_pos = 0;
    m->block_acc = 0.0;
    m->blocks_filled = m->block_head = 0;
    m->momentary = m->short_term = BK_METER_FLOOR_DB;
    clear_since_reset(m);
    m->reset_seen = m->reset_request;
    publish(m);
}

void bk_loudness_meter_init(bk_loudness_meter *m, float sample_rate) {
    memset(m, 0, sizeof(*m));
    m->sample_rate = sample_rate > 0.0f ? sample_rate : 48000.0f;
    dsp_kweight_coeffs(m->sample_rate, m->pre_c, m->rlb_c);
    m->block_len = (int32_t)(0.1 * m->sample_rate + 0.5);
    if (m->block_len < 1) m->block_len = 1;
    true_peak_design(m);
    bk_loudness_meter_clear(m);
}

/* Integrated: blocks above the absolute gate, then above the relative
 * gate 10 LU under their mean. */
static void update_integrated(bk_loudness_meter *m) {
    if (!m->gate_n) return;
    double rel = lufs(m->gate_sum / m->gate_n) - 10.0;
    double e = 0.0;
    uint32_t n = 0;
    for (int b = 0; b < BK_LOUDNESS_BINS; b++) {
        if (!m->gate_count[b] || bin_centre(b) < rel) continue;
        e += m->gate_energy[b];
        n += m->gate_count[b];
    }
    if (n) m->integrated = out_lufs(lufs(e / n));
}

/* Loudness range: short-term values above the absolute gate and 20 LU
 * under their mean; the spread from the 10th to the 95th percentile. */
static void update_range(bk_loudness_meter *m) {
    if (!m->range_n) return;
    double rel = lufs(m->range_sum / m->range_n) - 20.0;
    int first = bin_of(rel);
    if (bin_centre(first) < rel) first++;
    uint32_t total = 0;
    for (int b = first; b < BK_LOUDNESS_BINS; b++) total += m->range_count[b];
    if (total < 2) { m->range = 0.0f; return; }
    double lo = 0.0, hi = 0.0;
    uint32_t cum = 0;
    int have_lo = 0;
    for (int b = first; b < BK_LOUDNESS_BINS; b++) {
        cum += m->range_count[b];
        if (!have_lo && cum >= 0.10 * total) { lo = bin_centre(b); have_lo = 1; }
        if (cum >= 0.95 * total) { hi = bin_centre(b); break; }
    }
    m->range = (float)(hi - lo);
}

static void end_block(bk_loudness_meter *m, int channels) {
    (void)channels;
    m->blocks[m->block_head] = m->block_acc / m->block_len;
    m->block_head = (m->block_head + 1) % BK_LOUDNESS_BLOCKS;
    if (m->blocks_filled < BK_LOUDNESS_BLOCKS) m->blocks_filled++;
    m->block_acc = 0.0;
    m->block_pos = 0;

    if (m->blocks_filled >= 4) {
        double z = 0.0;
        for (int k = 1; k <= 4; k++)
            z += m->blocks[(m->block_head - k + BK_LOUDNESS_BLOCKS) % BK_LOUDNESS_BLOCKS];
        z /= 4.0;
        double l = lufs(z);
        m->momentary = out_lufs(l);
        if (m->momentary > m->max_momentary) m->max_momentary = m->momentary;
        if (l >= GATE_ABS) {
            int b = bin_of(l);
            m->gate_count[b]++;
            m->gate_energy[b] += z;
            m->gate_sum += z;
            m->gate_n++;
            update_integrated(m);
        }
    }
    if (m->blocks_filled >= BK_LOUDNESS_BLOCKS) {
        double z = 0.0;
        for (int k = 0; k < BK_LOUDNESS_BLOCKS; k++) z += m->blocks[k];
        z /= BK_LOUDNESS_BLOCKS;
        double l = lufs(z);
        m->short_term = out_lufs(l);
        if (m->short_term > m->max_short_term) m->max_short_term = m->short_term;
        if (l >= GATE_ABS) {
            m->range_count[bin_of(l)]++;
            m->range_sum += z;
            m->range_n++;
            update_range(m);
        }
    }
    publish(m);
}

static inline float true_peak(bk_loudness_meter *m, int ch) {
    const float *h = m->tp_hist[ch];
    float peak = 0.0f;
    for (int p = 0; p < 4; p++) {
        float y = 0.0f;
        for (int k = 0; k < BK_TRUE_PEAK_TAPS; k++)
            y += m->tp_coef[p][k] * h[(m->tp_pos - k + BK_TRUE_PEAK_TAPS) % BK_TRUE_PEAK_TAPS];
        y = fabsf(y);
        if (y > peak) peak = y;
    }
    return peak;
}

void bk_loudness_meter_process(bk_loudness_meter *m, const float *l, const float *r, int frames) {
    uint32_t req = m->reset_request;
    if (req != m->reset_seen) {
        m->reset_seen = req;
        clear_since_reset(m);
    }
    const int channels = r ? 2 : 1;
    for (int i = 0; i < frames; i++) {
        float x[2] = { l[i], r ? r[i] : l[i] };
        m->tp_pos = (m->tp_pos + 1) % BK_TRUE_PEAK_TAPS;
        for (int c = 0; c < channels; c++) {
            double k = dsp_biquad_tick(m->pre_c, m->pre_s[c], x[c]);
            k = dsp_biquad_tick(m->rlb_c, m->rlb_s[c], k);
            m->block_acc += k * k;
        }
        for (int c = 0; c < 2; c++) {
            m->tp_hist[c][m->tp_pos] = x[c];
            float tp = true_peak(m, c);
            if (tp > m->tp_max[c]) m->tp_max[c] = tp;
        }
        if (++m->block_pos >= m->block_len) end_block(m, channels);
    }
    m->frames += (uint64_t)(frames > 0 ? frames : 0);
}

void bk_loudness_meter_read(const bk_loudness_meter *m, bk_meter_stamp *stamp,
                            bk_loudness_reading *out) {
    bk_loudness_snapshot s;
    uint32_t a, b;
    for (int tries = 0;; tries++) {
        a = m->sequence;
        METER_FENCE();
        memcpy(&s, (const void *)&m->snap, sizeof s);
        METER_FENCE();
        b = m->sequence;
        if ((a == b && !(a & 1u)) || tries > 1000) break;
    }
    if (stamp) {
        stamp->frames = s.frames;
        stamp->sequence = a / 2u;
    }
    if (!out) return;
    out->momentary = s.momentary;
    out->short_term = s.short_term;
    out->integrated = s.integrated;
    out->range = s.range;
    out->max_momentary = s.max_momentary;
    out->max_short_term = s.max_short_term;
    out->true_peak[0] = bk_meter_db(s.true_peak[0]);
    out->true_peak[1] = bk_meter_db(s.true_peak[1]);
}

void bk_loudness_meter_request_reset(bk_loudness_meter *m) {
    m->reset_request = m->reset_request + 1;
}

/* ── Unit ─────────────────────────────────────────────────────────── */

bk_status bk_loudness_meter_unit_init(bk_loudness_meter_unit *u, float sample_rate) {
    if (!u || !(sample_rate > 0.0f)) return BK_ERR_ARGUMENT;
    memset(u, 0, sizeof(*u));
    u->sample_rate = sample_rate;
    bk_loudness_meter_init(&u->meter, sample_rate);
    return BK_OK;
}

void bk_loudness_meter_unit_reset(bk_loudness_meter_unit *u) { bk_loudness_meter_clear(&u->meter); }

void bk_loudness_meter_unit_process(bk_loudness_meter_unit *u, const float *in_l, const float *in_r,
                                    float *out_l, float *out_r, int frames) {
    bk_loudness_meter_process(&u->meter, in_l, in_r, frames);
    if (out_l != in_l) memmove(out_l, in_l, (size_t)frames * sizeof(float));
    if (out_r && in_r && out_r != in_r) memmove(out_r, in_r, (size_t)frames * sizeof(float));
    else if (out_r && !in_r) memmove(out_r, in_l, (size_t)frames * sizeof(float));
}

static const bk_port_info k_inputs[2] = {
    { "in_left", "In L", "", "Left input.", BK_PORT_AUDIO, -1.0f, 1.0f },
    { "in_right", "In R", "", "Right input.", BK_PORT_AUDIO, -1.0f, 1.0f },
};
static const bk_port_info k_outputs[2] = {
    { "out_left", "Out L", "", "The left input, unchanged.", BK_PORT_AUDIO, -1.0f, 1.0f },
    { "out_right", "Out R", "", "The right input, unchanged.", BK_PORT_AUDIO, -1.0f, 1.0f },
};

static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls; (void)mem; (void)size;
    return bk_loudness_meter_unit_init((bk_loudness_meter_unit *)u, sr);
}
static void  g_reset(void *u) { bk_loudness_meter_unit_reset((bk_loudness_meter_unit *)u); }
static void  g_set(void *u, int p, float v) { (void)u; (void)p; (void)v; }
static float g_get(const void *u, int p) { (void)u; (void)p; return 0.0f; }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_loudness_meter_unit_process((bk_loudness_meter_unit *)u, in[0], in[1], out[0], out[1], n);
}

static void *g_meter(void *u, int index, bk_meter_kind *kind) {
    if (index != 0) return NULL;
    *kind = BK_METER_LOUDNESS;
    return &((bk_loudness_meter_unit *)u)->meter;
}

const bk_unit_class bk_loudness_meter_class = {
    .id = "loudness_meter",
    .name = "Loudness Meter",
    .category = "utility",
    .description = "Stereo loudness meter that passes audio through: momentary, short-term "
        "and integrated loudness (LUFS), loudness range and true peak, as delivery "
        "specifications measure them, readable from any thread.",
    .references = "ITU-R Recommendation BS.1770-4, \"Algorithms to measure audio programme "
        "loudness and true-peak audio level\", 2015. EBU Tech 3341 and 3342, loudness "
        "metering and loudness range, 2016.",
    .num_inputs = 2,
    .num_outputs = 2,
    .inputs = k_inputs,
    .outputs = k_outputs,
    .num_params = 0,
    .params = NULL,
    .state_size = sizeof(bk_loudness_meter_unit),
    .memory_size = NULL,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .meter = g_meter,
};
