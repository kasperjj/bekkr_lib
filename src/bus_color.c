/*
 * bk_bus_color — see include/bekkr/bus_color.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Param mapping from the original 0..100 knobs: preset index unchanged
 * (velvet, felt, lacquer, bronze, linen, slate); drive and mix k → k/100;
 * tone k → (k − 50)/50 · 4 dB of tilt (default 50 → 0 dB).
 *
 * Sample-rate handling. The voicing was built at 44.1 kHz:
 *   - EQ, tilt, sidechain highpass and compressor times are recomputed
 *     from their Hz / seconds. Filter corners are capped at 0.45 × the
 *     sample rate (never binds at 44.1 kHz).
 *   - The DC blocker pole 0.99886 is rescaled to the same time constant.
 *   - The impulse responses are defined on a 44.1 kHz sample grid. They
 *     are regenerated at the host rate: sparse taps move to the nearest
 *     host sample at the same time offset, smooth components are
 *     evaluated at the same times and scaled by 44100 / rate so their
 *     contribution to the response stays put, lengths scale with time.
 *     Each is then normalized to unity DC gain, as in the original.
 * At 44.1 kHz all of this reduces to the original values.
 */
#include <string.h>

#include "internal.h"
#include "distortion_shared.h"
#include "bekkr/bus_color.h"

static const char *const k_preset_choices[] = {
    "Velvet", "Felt", "Lacquer", "Bronze", "Linen", "Slate"
};

static const bk_param_info k_params[BK_BUS_COLOR_NUM_PARAMS] = {
    { "preset", "Preset", "",
      "The machine. Velvet: refined tube warmth. Felt: soft, dampened old "
      "tape. Lacquer: glossy record-cutting sheen with an air lift. Bronze: "
      "heavy low-mid iron. Linen: nearly transparent cohesion. Slate: "
      "mid-forward broadcast bite.",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, 5.0f, 0.0f, 6, k_preset_choices },
    { "drive", "Drive", "",
      "How hard the preset's saturation is driven. Adds harmonics, not "
      "loudness.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.3f, 0, NULL },
    { "tone", "Tone", "dB",
      "Tilt after the character: positive lifts the highs and dips the "
      "lows by the same amount, negative darkens.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -4.0f, 4.0f, 0.0f, 0, NULL },
    { "mix", "Mix", "",
      "Dry/wet balance: 0 is dry only, 1 is fully coloured.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 1.0f, 0, NULL },
};

/* ── Presets ──────────────────────────────────────────────────────── */

enum { BQ_PEAK = 0, BQ_LOW_SHELF = 1, BQ_HIGH_SHELF = 2 };

typedef struct {
    int    type;
    double f0, q, gain_db;
    double tol;   /* left channel corner × (1 + tol), right × (1 − tol) */
} band_def;

typedef struct {
    band_def bands[3];
    double sat_drive_base;   /* scaled by the drive param */
    double sat_bias;         /* asymmetry → even harmonics */
    double drive_tol[2];     /* per-channel gain mismatch */
    double comp_threshold;   /* linear */
    double comp_ratio;
    double comp_atk_s, comp_rel_s;
    int    ir_len;           /* samples at 44.1 kHz */
} preset_def;

static const preset_def k_presets[BK_BUS_COLOR_NUM_PRESETS] = {
    /* Velvet: slight transformer low bump, gentle top rolloff, mild
     * even-harmonic saturation, very subtle compression. */
    { { { BQ_LOW_SHELF,  120.0,   0.7,  1.5,  0.012 },
        { BQ_PEAK,       800.0,   1.0,  0.5, -0.012 },
        { BQ_HIGH_SHELF, 12000.0, 0.7, -1.0,  0.012 } },
      1.5, 0.05, { 1.006, 0.994 }, 0.6, 2.5, 0.001, 0.10, 32 },
    /* Felt: strong low "head bump", pronounced rolloff above ~8 kHz,
     * magnetic-style compression and saturation. */
    { { { BQ_LOW_SHELF,  80.0,   0.8,  3.0,  0.020 },
        { BQ_PEAK,       2000.0, 1.2,  0.5, -0.020 },
        { BQ_HIGH_SHELF, 8000.0, 0.7, -4.0,  0.020 } },
      2.5, 0.08, { 1.012, 0.988 }, 0.5, 3.0, 0.0005, 0.15, 128 },
    /* Lacquer: low rumble bump, broad air lift, rolloff above 14 kHz,
     * gentle tracking-limited compression. */
    { { { BQ_LOW_SHELF,  50.0,    0.7,  2.0,  0.025 },
        { BQ_PEAK,       11000.0, 1.0,  1.0, -0.025 },
        { BQ_HIGH_SHELF, 14000.0, 0.7, -3.0,  0.025 } },
      1.5, 0.04, { 1.008, 0.992 }, 0.6, 2.0, 0.001, 0.20, 256 },
    /* Bronze: bigger low body, low-mid weight, more even harmonics,
     * slower compression. */
    { { { BQ_LOW_SHELF,  90.0,    0.7,  2.5,  0.018 },
        { BQ_PEAK,       280.0,   1.0,  1.5, -0.018 },
        { BQ_HIGH_SHELF, 11000.0, 0.7, -1.5,  0.018 } },
      2.2, 0.07, { 1.010, 0.990 }, 0.55, 3.0, 0.002, 0.18, 64 },
    /* Linen: near-neutral, a touch of air, effectively no saturation. */
    { { { BQ_LOW_SHELF,  30.0,    0.7,  0.0,  0.004 },
        { BQ_PEAK,       5000.0,  1.5, -0.3, -0.004 },
        { BQ_HIGH_SHELF, 12000.0, 0.7,  1.0,  0.004 } },
      1.0, 0.0, { 1.002, 0.998 }, 0.7, 1.5, 0.002, 0.10, 16 },
    /* Slate: low trim, 2 kHz presence, faster compression. */
    { { { BQ_LOW_SHELF,  60.0,   0.7, -1.0,  0.008 },
        { BQ_PEAK,       2000.0, 1.2,  2.0, -0.008 },
        { BQ_HIGH_SHELF, 8000.0, 0.7,  0.5,  0.008 } },
      1.8, 0.06, { 1.005, 0.995 }, 0.5, 4.0, 0.0005, 0.08, 32 },
};

/* RBJ cookbook biquad (peak, low shelf, high shelf), normalized. */
static void compute_biquad(int type, double f0, double q, double gain_db,
                           double sr, double b[3], double a[2]) {
    if (f0 > 0.45 * sr) f0 = 0.45 * sr;
    double A = pow(10.0, gain_db / 40.0);
    double omega = 2.0 * BK_PI * f0 / sr;
    double sn = sin(omega), cs = cos(omega);
    double alpha = sn / (2.0 * q);
    double a0 = 1.0;

    if (type == BQ_PEAK) {
        double aA = alpha * A;
        double aoA = alpha / A;
        b[0] = 1.0 + aA;  b[1] = -2.0 * cs;  b[2] = 1.0 - aA;
        a0   = 1.0 + aoA; a[0] = -2.0 * cs;  a[1] = 1.0 - aoA;
    } else {
        double beta = 2.0 * sqrt(A) * alpha;
        double Ap = A + 1.0, Am = A - 1.0;
        if (type == BQ_LOW_SHELF) {
            b[0] = A * (Ap - Am*cs + beta);
            b[1] = 2.0*A * (Am - Ap*cs);
            b[2] = A * (Ap - Am*cs - beta);
            a0   = Ap + Am*cs + beta;
            a[0] = -2.0 * (Am + Ap*cs);
            a[1] = Ap + Am*cs - beta;
        } else {
            b[0] = A * (Ap + Am*cs + beta);
            b[1] = -2.0*A * (Am + Ap*cs);
            b[2] = A * (Ap + Am*cs - beta);
            a0   = Ap - Am*cs + beta;
            a[0] = 2.0 * (Am - Ap*cs);
            a[1] = Ap - Am*cs - beta;
        }
    }
    b[0] /= a0; b[1] /= a0; b[2] /= a0;
    a[0] /= a0; a[1] /= a0;
}

/* ── Impulse responses ────────────────────────────────────────────── */

typedef struct { int at; float gain; } ir_tap;

/* Sparse taps (time in 44.1 kHz samples), including the main impulse. */
static const ir_tap k_taps_velvet[] = { {0, 1.00f}, {2, -0.06f}, {5, 0.04f},
                                        {11, -0.025f}, {19, 0.015f} };
static const ir_tap k_taps_main[]   = { {0, 1.00f} };
static const ir_tap k_taps_bronze[] = { {0, 1.00f}, {3, -0.09f}, {7, 0.07f},
                                        {14, -0.04f}, {23, 0.025f}, {34, -0.015f} };
static const ir_tap k_taps_linen[]  = { {0, 1.00f}, {2, -0.02f}, {5, 0.012f} };
static const ir_tap k_taps_slate[]  = { {0, 1.00f}, {1, -0.08f}, {3, 0.045f},
                                        {8, -0.020f}, {16, 0.012f} };

/* Smooth part of each IR at time `t` (44.1 kHz samples, fractional at
 * other rates). Expression order follows the original so 44.1 kHz is
 * bit-identical. */
static double ir_smooth(int preset, double t) {
    switch (preset) {
    case BK_BUS_COLOR_VELVET:
        if (t >= 24.0 && t < 32.0)
            return 0.008 * sin(2.0*BK_PI*t/7.0) * exp(-(t-24.0)/6.0);
        return 0.0;
    case BK_BUS_COLOR_FELT: {
        /* Chirped trail: the period stretches as it decays, so the
         * smear has no single resonant frequency. Plus a slow tail for
         * the playback head's time response. */
        double trail = (t > 0.0) ? 0.08 * exp(-t/12.0)
                                  * cos(2.0*BK_PI*t/(6.0 + 0.2*t)) : 0.0;
        double tail = (t > 4.0) ? 0.04 * exp(-t/60.0) * sin(2.0*BK_PI*t/50.0) : 0.0;
        return trail + tail;
    }
    case BK_BUS_COLOR_LACQUER: {
        /* Every term oscillates around zero, so the DC normalization
         * doesn't eat into the main tap. Early rumble, an 11 kHz
         * mechanical resonance, and a softer tail. */
        double rumble = (t > 0.0 && t < 16.0)
                      ? 0.02 * (1.0 - t/16.0) * sin(2.0*BK_PI*t/25.0) : 0.0;
        double res  = (t > 0.0)  ? 0.07 * sin(2.0*BK_PI*11000.0*t/BK_REF_RATE)
                                 * exp(-t/180.0) : 0.0;
        double tail = (t > 42.0) ? 0.02 * exp(-(t-42.0)/80.0)
                                 * sin(2.0*BK_PI*(t-42.0)/36.0) : 0.0;
        return rumble + res + tail;
    }
    case BK_BUS_COLOR_BRONZE:
        if (t >= 40.0 && t < 64.0)
            return 0.012 * sin(2.0*BK_PI*t/9.0) * exp(-(t-40.0)/8.0);
        return 0.0;
    case BK_BUS_COLOR_SLATE:
        if (t >= 22.0 && t < 32.0)
            return 0.006 * sin(2.0*BK_PI*t/4.0) * exp(-(t-22.0)/4.0);
        return 0.0;
    default:
        return 0.0;
    }
}

static void ir_taps(int preset, const ir_tap **taps, int *n) {
    switch (preset) {
    case BK_BUS_COLOR_VELVET: *taps = k_taps_velvet; *n = 5; break;
    case BK_BUS_COLOR_BRONZE: *taps = k_taps_bronze; *n = 6; break;
    case BK_BUS_COLOR_LINEN:  *taps = k_taps_linen;  *n = 3; break;
    case BK_BUS_COLOR_SLATE:  *taps = k_taps_slate;  *n = 5; break;
    default:                  *taps = k_taps_main;   *n = 1; break;
    }
}

static void build_ir(int preset, float *ir, int len, double sr) {
    double r = BK_REF_RATE / sr;   /* 44.1 kHz samples per host sample */
    for (int i = 0; i < len; i++) {
        double v = ir_smooth(preset, (double)i * r);
        ir[i] = (float)(v * r);
    }
    const ir_tap *taps;
    int n;
    ir_taps(preset, &taps, &n);
    for (int k = 0; k < n; k++) {
        int i = (int)floor((double)taps[k].at / r + 0.5);
        if (i < len) ir[i] += taps[k].gain;
    }
    /* Unity DC gain: lows pass unchanged whatever the IR's shape. */
    double dc = 0.0;
    for (int i = 0; i < len; i++) dc += (double)ir[i];
    if (fabs(dc) < 1e-6) return;
    double s = 1.0 / dc;
    for (int i = 0; i < len; i++) ir[i] = (float)((double)ir[i] * s);
}

/* ── Setup ─────────────────────────────────────────────────────────── */

static int conv_len_for(double sr) {
    int m = 0;
    for (int p = 0; p < BK_BUS_COLOR_NUM_PRESETS; p++) {
        int n = bk_scale_len(k_presets[p].ir_len, sr);
        if (n > m) m = n;
    }
    return m;
}

size_t bk_bus_color_memory_size(float sample_rate) {
    if (!(sample_rate > 0.0f)) return 0;
    size_t total = 0;
    for (int p = 0; p < BK_BUS_COLOR_NUM_PRESETS; p++)
        total += bk_align16((size_t)bk_scale_len(k_presets[p].ir_len, sample_rate)
                            * sizeof(float));
    total += 2 * bk_align16((size_t)conv_len_for(sample_rate) * sizeof(float));
    return total;
}

static void update_preset(bk_bus_color *c) {
    const preset_def *p = &k_presets[(int)c->params[BK_BUS_COLOR_PRESET]];
    for (int b = 0; b < 3; b++) {
        const band_def *d = &p->bands[b];
        compute_biquad(d->type, d->f0 * (1.0 + d->tol), d->q, d->gain_db,
                       c->sample_rate, c->eq_b[0][b], c->eq_a[0][b]);
        compute_biquad(d->type, d->f0 * (1.0 - d->tol), d->q, d->gain_db,
                       c->sample_rate, c->eq_b[1][b], c->eq_a[1][b]);
    }
    c->thr_db = 20.0 * log10(p->comp_threshold);
    c->makeup_db = 0.4 * (-c->thr_db) * (1.0 - 1.0 / p->comp_ratio);
}

static void update_tone(bk_bus_color *c) {
    double tone_db = (double)c->params[BK_BUS_COLOR_TONE];
    compute_biquad(BQ_LOW_SHELF, 250.0, 0.7, -tone_db, c->sample_rate,
                   c->tilt_b[0], c->tilt_a[0]);
    compute_biquad(BQ_HIGH_SHELF, 2500.0, 0.7, tone_db, c->sample_rate,
                   c->tilt_b[1], c->tilt_a[1]);
}

bk_status bk_bus_color_init(bk_bus_color *c, float sample_rate, void *memory, size_t memory_size) {
    if (!c || !(sample_rate > 0.0f) || !memory) return BK_ERR_ARGUMENT;
    if (memory_size < bk_bus_color_memory_size(sample_rate)) return BK_ERR_MEMORY_SIZE;
    memset(c, 0, sizeof(*c));
    double sr = sample_rate;
    c->sample_rate = sr;

    bk_arena arena = { (unsigned char *)memory, memory_size };
    for (int p = 0; p < BK_BUS_COLOR_NUM_PRESETS; p++) {
        int len = bk_scale_len(k_presets[p].ir_len, sr);
        float *ir = (float *)bk_arena_take(&arena, (size_t)len * sizeof(float));
        build_ir(p, ir, len, sr);
        c->ir[p] = ir;
        c->ir_len[p] = len;
        c->comp_atk[p] = bk_onepole_tau(k_presets[p].comp_atk_s, sr);
        c->comp_rel[p] = bk_onepole_tau(k_presets[p].comp_rel_s, sr);
    }
    c->conv_len = conv_len_for(sr);
    for (int ch = 0; ch < 2; ch++)
        c->conv[ch] = (float *)bk_arena_take(&arena, (size_t)c->conv_len * sizeof(float));

    bk_os_tanh_coef(c->lp, sr);
    c->dc_pole = pow(0.99886, BK_REF_RATE / sr);
    /* Sidechain highpass at ~100 Hz: bass shouldn't pump the mix. */
    c->sc_hp_a = 1.0 / (1.0 + 2.0 * BK_PI * 100.0 / sr);

    for (int i = 0; i < BK_BUS_COLOR_NUM_PARAMS; i++) c->params[i] = k_params[i].def;
    update_preset(c);
    update_tone(c);
    bk_bus_color_reset(c);
    return BK_OK;
}

void bk_bus_color_reset(bk_bus_color *c) {
    memset(c->eq_s1, 0, sizeof(c->eq_s1));
    memset(c->eq_s2, 0, sizeof(c->eq_s2));
    memset(c->tilt_s1, 0, sizeof(c->tilt_s1));
    memset(c->tilt_s2, 0, sizeof(c->tilt_s2));
    memset(c->os_hist, 0, sizeof(c->os_hist));
    memset(c->os_lp, 0, sizeof(c->os_lp));
    memset(c->dc_x, 0, sizeof(c->dc_x));
    memset(c->dc_y, 0, sizeof(c->dc_y));
    memset(c->sc_x, 0, sizeof(c->sc_x));
    memset(c->sc_y, 0, sizeof(c->sc_y));
    c->comp_env = 0.0;
    memset(c->dry_z, 0, sizeof(c->dry_z));
    for (int ch = 0; ch < 2; ch++) {
        memset(c->conv[ch], 0, (size_t)c->conv_len * sizeof(float));
        c->conv_pos[ch] = 0;
    }
}

void bk_bus_color_set_param(bk_bus_color *c, int param, float value) {
    if (param < 0 || param >= BK_BUS_COLOR_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == c->params[param]) return;   /* skip coefficient work */
    c->params[param] = v;
    if (param == BK_BUS_COLOR_PRESET) update_preset(c);
    else if (param == BK_BUS_COLOR_TONE) update_tone(c);
}

float bk_bus_color_get_param(const bk_bus_color *c, int param) {
    if (param < 0 || param >= BK_BUS_COLOR_NUM_PARAMS) return 0.0f;
    return c->params[param];
}

/* ── Processing ───────────────────────────────────────────────────── */

void bk_bus_color_tick(bk_bus_color *c, float *l, float *r) {
    const int preset = (int)c->params[BK_BUS_COLOR_PRESET];
    const preset_def *pre = &k_presets[preset];
    const double drive = (double)c->params[BK_BUS_COLOR_DRIVE];
    const double mix = (double)c->params[BK_BUS_COLOR_MIX];
    const double bias = pre->sat_bias;
    const double tb = tanh(bias);

    double xs[2];
    double dry_in[2] = { (double)*l, (double)*r };
    for (int ch = 0; ch < 2; ch++) {
        double x = dry_in[ch];

        /* 1. Three-band EQ, per-channel coefficients. */
        for (int b = 0; b < 3; b++) {
            double v1 = c->eq_s1[ch][b];
            double v2 = c->eq_s2[ch][b];
            double y = c->eq_b[ch][b][0] * x + v1;
            c->eq_s1[ch][b] = c->eq_b[ch][b][1] * x - c->eq_a[ch][b][0] * y + v2;
            c->eq_s2[ch][b] = c->eq_b[ch][b][2] * x - c->eq_a[ch][b][1] * y;
            x = y;
        }

        /* 2. 2× oversampled saturation, small-signal unity. */
        double g = (1.0 + drive * pre->sat_drive_base * 4.0) * pre->drive_tol[ch];
        double inorm = 1.0 / (g * (1.0 - tb * tb));
        x = bk_os_tanh(c->lp, c->os_hist[ch], c->os_lp[ch], x, g, bias, tb, inorm);

        /* 3. DC blocker: the bias rectifies program into a wandering
         * offset; keep it out of the detector and the speakers. */
        double dcy = x - c->dc_x[ch] + c->dc_pole * c->dc_y[ch];
        c->dc_x[ch] = x;
        c->dc_y[ch] = dcy;
        xs[ch] = dcy;
    }

    /* 4. Stereo-linked soft-knee compressor with highpassed sidechain
     * and static makeup (~40% of the reduction a full-scale signal
     * would see). */
    double pk = 0.0;
    for (int ch = 0; ch < 2; ch++) {
        double schp = c->sc_hp_a * (c->sc_y[ch] + xs[ch] - c->sc_x[ch]);
        c->sc_x[ch] = xs[ch];
        c->sc_y[ch] = schp;
        double a = fabs(schp);
        if (a > pk) pk = a;
    }
    double env = c->comp_env;
    if (pk > env) env += c->comp_atk[preset] * (pk - env);
    else          env += c->comp_rel[preset] * (pk - env);
    c->comp_env = env;
    double gr_db = 0.0;
    double over = 20.0 * log10(env + 1e-9) - c->thr_db;
    const double knee = 6.0;
    double slope = 1.0 - 1.0 / pre->comp_ratio;
    if (over >= knee * 0.5) {
        gr_db = slope * over;
    } else if (over > -knee * 0.5) {
        double t = over + knee * 0.5;
        gr_db = slope * t * t / (2.0 * knee);
    }
    double cgain = pow(10.0, (c->makeup_db - gr_db) / 20.0);

    const float *ir = c->ir[preset];
    const int ir_len = c->ir_len[preset];
    for (int ch = 0; ch < 2; ch++) {
        double x = xs[ch] * cgain;

        /* 5. Direct convolution with the preset IR. */
        float *buf = c->conv[ch];
        buf[c->conv_pos[ch]] = (float)x;
        double conv_y = 0.0;
        int rp = c->conv_pos[ch];
        for (int i = 0; i < ir_len; i++) {
            conv_y += (double)buf[rp] * (double)ir[i];
            rp = rp - 1;
            if (rp < 0) rp = c->conv_len - 1;
        }
        c->conv_pos[ch] = (c->conv_pos[ch] + 1) % c->conv_len;
        x = conv_y;

        /* 6. Tilt: low shelf then high shelf. */
        for (int b = 0; b < 2; b++) {
            double v1 = c->tilt_s1[ch][b];
            double v2 = c->tilt_s2[ch][b];
            double y = c->tilt_b[b][0] * x + v1;
            c->tilt_s1[ch][b] = c->tilt_b[b][1] * x - c->tilt_a[b][0] * y + v2;
            c->tilt_s2[ch][b] = c->tilt_b[b][2] * x - c->tilt_a[b][1] * y;
            x = y;
        }

        /* 7. Mix against dry delayed by the oversampler's one sample. */
        double dry = c->dry_z[ch];
        c->dry_z[ch] = dry_in[ch];
        double outv = (1.0 - mix) * dry + mix * x;
        if (ch) *r = (float)outv; else *l = (float)outv;
    }
}

void bk_bus_color_process(bk_bus_color *c, const float *in_l, const float *in_r,
                          float *out_l, float *out_r, int frames) {
    for (int i = 0; i < frames; i++) {
        float l = in_l[i], r = in_r[i];
        bk_bus_color_tick(c, &l, &r);
        out_l[i] = l;
        out_r[i] = r;
    }
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(void *u, float sr, void *mem, size_t size) {
    return bk_bus_color_init((bk_bus_color *)u, sr, mem, size);
}
static void  g_reset(void *u) { bk_bus_color_reset((bk_bus_color *)u); }
static void  g_set(void *u, int p, float v) { bk_bus_color_set_param((bk_bus_color *)u, p, v); }
static float g_get(const void *u, int p) { return bk_bus_color_get_param((const bk_bus_color *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_bus_color_process((bk_bus_color *)u, in[0], in[1], out[0], out[1], n);
}

const bk_unit_class bk_bus_color_class = {
    .id = "bus_color",
    .name = "Bus Color",
    .category = "distortion",
    .description = "Analog-hardware character for a mix: six presets, each a different "
        "machine with its own tonal curve, saturation, gentle compression and time "
        "smear, the two channels slightly mismatched. Drive, tone tilt and mix dial "
        "it in.",
    .references = "R. Bristow-Johnson, \"Cookbook formulae for audio EQ biquad filter "
        "coefficients\".",
    .num_inputs = 2,
    .num_outputs = 2,
    .num_params = BK_BUS_COLOR_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_bus_color),
    .memory_size = bk_bus_color_memory_size,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
