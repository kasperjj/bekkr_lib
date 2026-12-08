/*
 * bk_cloud — see include/bekkr/cloud.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Voiced at 44.1 kHz. Buffer sizes below are samples at that rate and
 * are rescaled at init; every delay time in the geometry is drawn in ms
 * and converted at the actual rate, and LFO depths given in samples are
 * rescaled, so each set describes the same space at any rate (the
 * seeded draws are identical; only the sample rounding differs).
 *
 * Param mappings from the original 0..100 knobs:
 *   decay    RT60 = 0.25 · 240^(knob/100) s; here given directly in s.
 *            Each line's gain is 0.001^(line_len / RT60), capped at
 *            0.9997, so every line decays at the same rate.
 *   predelay knob/100 · 0.18 s; given directly in s.
 *   shimmer  0..1 → return gain 0 .. 0.7 into the tanh soft clip.
 */
#include <string.h>

#include "dsp_delay.h"
#include "dsp_rng.h"
#include "bekkr/cloud.h"

#define PRE_LEN   8192   /* ~186 ms predelay ring */
#define AP_LEN    3072   /* ~70 ms max diffuser stage */
#define LINE_LEN  10368  /* ~235 ms max late line + mod margin */
#define LAP_LEN   1152   /* ~26 ms max in-loop allpass */
#define SHIM_LEN  8192   /* shimmer ring: window + margin */
#define SHIM_WIN  4410.0 /* 100 ms grain window */
#define LINE_APS  2

static const double k_shim_ratios[5] = {
    0.5, 1.4983070768766815, 2.0, 2.996614153753363, 4.0
};

typedef struct {
    uint32_t seed;     /* part of the sound, never re-rolled */
    int    lines;      /* late lines per channel */
    int    stages;     /* input diffuser stages */
    double scale;      /* 0..1 line-length range */
    double mod_depth;  /* line LFO excursion, samples @44.1k (diffusers 0.35×) */
    double mod_rate;   /* base LFO rate, Hz (randomized per element) */
    double damp_hz;    /* in-loop damping lowpass */
    double hp_hz;      /* input highpass */
    double lp_hz;      /* input lowpass */
    double cross;      /* input L/R cross-mix, 0 = hard split */
    double ap_g;       /* diffuser allpass gain (density) */
    double drive;      /* input tanh drive with makeup, 0 = clean */
    double loop_sat;   /* in-loop tanh drive, 0 = clean; unity small-signal gain */
} cloud_set;

/* Ordered light → deep. */
static const cloud_set k_sets[BK_CLOUD_NUM_SETS] = {
    /*  seed        ln st  scale depth rate   damp     hp     lp      cross  g    drv  sat */
    { 0x005EBA17u,  4, 3, 0.10, 10.0, 2.20,  9000.0, 260.0, 13500.0, 0.20, 0.55, 0.0, 0.0 }, /* zephyr */
    { 0xC1AB5EEDu,  4, 4, 0.30,  6.0, 0.50, 11000.0, 400.0, 16000.0, 0.15, 0.62, 0.0, 0.0 }, /* cirrus */
    { 0x00C0FFEEu,  7, 6, 0.55, 12.0, 0.35,  6000.0, 120.0, 12000.0, 0.30, 0.70, 1.2, 0.0 }, /* cumulus */
    { 0x0A11C0DEu,  7, 7, 0.65,  7.0, 0.70, 12000.0, 450.0, 16000.0, 0.30, 0.72, 0.0, 0.0 }, /* halo */
    { 0xBEEFCAFEu,  8, 8, 0.75,  9.0, 0.20,  3800.0,  90.0,  8000.0, 0.40, 0.75, 1.5, 0.4 }, /* stratus */
    { 0x00DDBA11u,  7, 6, 0.66, 40.0, 1.00,  7000.0, 130.0, 12000.0, 0.35, 0.70, 1.3, 0.0 }, /* aurora */
    { 0xFADEDFADu,  8, 8, 0.85, 22.0, 0.12,  1200.0,  80.0,  3200.0, 0.50, 0.78, 2.2, 0.8 }, /* vapor */
    { 0x0D15EA5Eu,  8, 8, 1.00, 14.0, 0.30,  2400.0,  60.0,  7000.0, 0.45, 0.76, 2.8, 1.0 }, /* nimbus */
};

static const char *const k_set_choices[BK_CLOUD_NUM_SETS] = {
    "zephyr", "cirrus", "cumulus", "halo", "stratus", "aurora", "vapor", "nimbus"
};
static const char *const k_interval_choices[5] = { "-12", "+7", "+12", "+19", "+24" };

static const bk_param_info k_params[BK_CLOUD_NUM_PARAMS] = {
    { "set", "Set", "",
      "The space, light to deep: zephyr (small, fast flutter), cirrus (thin "
      "high air), cumulus (neutral daylight), halo (weightless and bright), "
      "stratus (wide grey pad bed), aurora (deep pitch swirl), vapor (dark, "
      "crushed), nimbus (heaviest driven wash). Changing it silences the tail.",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, 7.0f, 2.0f, BK_CLOUD_NUM_SETS, k_set_choices },
    { "decay", "Decay", "s",
      "Reverb time (to -60 dB), from a quarter second to a minute.",
      BK_PARAM_FLOAT, BK_CURVE_LOG, 0.25f, 60.0f, 6.699876f, 0, NULL },
    { "predelay", "Predelay", "s",
      "Gap before the wash starts; keeps attacks clear of the tail.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 0.18f, 0.0144f, 0, NULL },
    { "shimmer", "Shimmer", "",
      "Feeds the tail back through a pitch shifter, so it climbs (or sinks) "
      "by the interval each time around: the shimmer choir.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.0f, 0, NULL },
    { "interval", "Interval", "st",
      "Shimmer pitch step: +12 is the classic octave, +7 a halo of fifths, "
      "-12 a dark undertow.",
      BK_PARAM_ENUM, BK_CURVE_LINEAR, 0.0f, 4.0f, 2.0f, 5, k_interval_choices },
    { "mix", "Mix", "",
      "Dry/wet balance: 0 is dry only, 1 is reverb only.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.3f, 0, NULL },
};

/* ── Seeded geometry ──────────────────────────────────────────────── */

/* The geometry draws must stay bit-identical (each set name is a
 * reproducible place), so this keeps its own low-24-bit mapping rather
 * than dsp_rng_unit(). Not user-seedable for the same reason. */
static double frand(uint32_t *s) {
    return (double)(dsp_rng_u32(s) & 0xFFFFFF) / 16777216.0;
}

/* Buffer lengths at `sr`, in carve order. */
typedef struct { int pre, ap, line, lap, shim; } cloud_lens;

static cloud_lens lens_at(double sr) {
    cloud_lens L;
    L.pre = bk_scale_len(PRE_LEN, sr);
    L.ap = bk_scale_len(AP_LEN, sr);
    L.line = bk_scale_len(LINE_LEN, sr);
    L.lap = bk_scale_len(LAP_LEN, sr);
    L.shim = bk_scale_len(SHIM_LEN, sr);
    return L;
}

static size_t channel_bytes(const cloud_lens *L) {
    return bk_align16((size_t)L->pre * sizeof(float))
         + BK_CLOUD_MAX_STAGES * bk_align16((size_t)L->ap * sizeof(float))
         + BK_CLOUD_MAX_LINES * bk_align16((size_t)L->line * sizeof(float))
         + BK_CLOUD_MAX_LINES * LINE_APS * bk_align16((size_t)L->lap * sizeof(float))
         + bk_align16((size_t)L->shim * sizeof(float));
}

size_t bk_cloud_memory_size(float sample_rate) {
    if (!(sample_rate > 0.0f)) return 0;
    cloud_lens L = lens_at(sample_rate);
    return 2 * channel_bytes(&L);
}

static void compute_feedback(bk_cloud *c) {
    const cloud_set *cs = &k_sets[c->set];
    double rt60 = c->params[BK_CLOUD_DECAY];
    for (int ch = 0; ch < 2; ch++)
        for (int i = 0; i < cs->lines; i++) {
            double len_sec = c->ch[ch].line_len[i] / c->sample_rate;
            double fb = pow(0.001, len_sec / rt60);
            if (fb > 0.9997) fb = 0.9997;
            c->ch[ch].line_fb[i] = fb;
        }
}

static float *take_line(bk_arena *arena, int len) {
    return (float *)bk_arena_take(arena, (size_t)len * sizeof(float));
}

/* Clear the whole tank and lay out the geometry of the current set. */
static void build(bk_cloud *c) {
    const cloud_set *cs = &k_sets[c->set];
    const double sr = c->sample_rate;
    const double k = sr / BK_REF_RATE;

    memset(c->memory, 0, c->memory_size);
    bk_arena arena = { (unsigned char *)c->memory, c->memory_size };

    c->mod_depth = cs->mod_depth * k;
    c->damp_a = bk_onepole_hz(cs->damp_hz, sr);
    c->hp_a = 1.0 / (1.0 + BK_TWO_PI * cs->hp_hz / sr);
    c->lp_a = bk_onepole_hz(cs->lp_hz, sr);

    const int ap_min = bk_scale_len(8, sr);
    const int ap_max = c->ap_buf_len - bk_scale_len(64, sr);
    const double line_min = 64.0 * k;
    const double line_max = (double)(c->line_buf_len - 2) - c->mod_depth - 4.0;

    for (int chi = 0; chi < 2; chi++) {
        bk_cloud_channel *st = &c->ch[chi];
        memset(st, 0, sizeof(*st));
        st->pre.buf = take_line(&arena, c->pre_len);
        st->pre.len = c->pre_len;
        for (int s = 0; s < BK_CLOUD_MAX_STAGES; s++) {
            st->ap[s].buf = take_line(&arena, c->ap_buf_len);
            st->ap[s].len = c->ap_buf_len;
        }
        for (int i = 0; i < BK_CLOUD_MAX_LINES; i++) {
            st->line[i].buf = take_line(&arena, c->line_buf_len);
            st->line[i].len = c->line_buf_len;
        }
        /* In-loop allpass lengths come from the geometry below. */
        for (int i = 0; i < BK_CLOUD_MAX_LINES; i++)
            for (int a = 0; a < LINE_APS; a++)
                st->lap[i][a].buf = take_line(&arena, c->lap_buf_len);
        st->shim.buf = take_line(&arena, c->shim_len);
        st->shim.len = c->shim_len;

        uint32_t rng = cs->seed ^ (chi ? 0x9E3779B9u : 0u);
        if (rng == 0) rng = 1;  /* xorshift fixed point */
        for (int n = 0; n < 4; n++) dsp_rng_u32(&rng);

        /* Diffusers: geometric length ranges, early stages tight, later
         * ones long, so density blooms without a pre-echo gap. */
        for (int s = 0; s < cs->stages; s++) {
            double lo_ms = 1.2 * pow(1.55, (double)s);
            double hi_ms = lo_ms * 2.1;
            if (hi_ms > 66.0) hi_ms = 66.0;
            double ms = lo_ms + frand(&rng) * (hi_ms - lo_ms);
            int len = (int)(ms * 0.001 * sr);
            if (len < ap_min) len = ap_min;
            if (len > ap_max) len = ap_max;
            st->ap_len[s] = len;
            st->ap_lfo_phase[s] = frand(&rng);
            double rate = cs->mod_rate * (0.5 + frand(&rng));
            st->ap_lfo_inc[s] = rate / sr;
        }
        /* Late lines: stratified random lengths (one draw per equal
         * sub-range) so no two lines cluster into a flam. */
        double lo_ms = 40.0 + 30.0 * cs->scale;
        double hi_ms = 70.0 + 160.0 * cs->scale;
        for (int i = 0; i < cs->lines; i++) {
            double t = ((double)i + 0.15 + 0.7 * frand(&rng)) / (double)cs->lines;
            double len = (lo_ms + t * (hi_ms - lo_ms)) * 0.001 * sr;
            if (len > line_max) len = line_max;
            if (len < line_min) len = line_min;
            st->line_len[i] = len;
            st->line_lfo_phase[i] = frand(&rng);
            double rate = cs->mod_rate * (0.6 + 0.8 * frand(&rng));
            st->line_lfo_inc[i] = rate / sr;
            for (int a = 0; a < LINE_APS; a++) {
                int alen = (int)((4.0 + frand(&rng) * 20.0) * 0.001 * sr);
                if (alen > c->lap_buf_len - 2) alen = c->lap_buf_len - 2;
                st->lap[i][a].len = alen;
            }
        }
        st->shim_phase[1] = 0.5;  /* sin² windows sum to unity */
    }
    compute_feedback(c);
}

static void update_derived(bk_cloud *c) {
    double pre = (double)c->params[BK_CLOUD_PREDELAY] * c->sample_rate;
    int pre_d = (int)(pre + 1e-6);  /* guard float rounding of exact counts */
    if (pre_d > c->pre_len - 2) pre_d = c->pre_len - 2;
    c->pre_d = pre_d;
    c->shim_g = (double)c->params[BK_CLOUD_SHIMMER] * 0.7;
    c->ratio = k_shim_ratios[(int)c->params[BK_CLOUD_INTERVAL]];
}

bk_status bk_cloud_init(bk_cloud *c, float sample_rate, void *memory, size_t memory_size) {
    if (!c || !(sample_rate > 0.0f) || !memory) return BK_ERR_ARGUMENT;
    size_t need = bk_cloud_memory_size(sample_rate);
    if (memory_size < need) return BK_ERR_MEMORY_SIZE;
    memset(c, 0, sizeof(*c));
    c->sample_rate = sample_rate;
    c->memory = memory;
    c->memory_size = need;

    cloud_lens L = lens_at(sample_rate);
    c->pre_len = L.pre;
    c->ap_buf_len = L.ap;
    c->line_buf_len = L.line;
    c->lap_buf_len = L.lap;
    c->shim_len = L.shim;
    c->shim_win = SHIM_WIN * (double)sample_rate / BK_REF_RATE;
    c->shim_lp_a = bk_onepole_hz(8500.0, sample_rate);
    c->shim_hp_a = 1.0 / (1.0 + BK_TWO_PI * 120.0 / (double)sample_rate);

    for (int i = 0; i < BK_CLOUD_NUM_PARAMS; i++) c->params[i] = k_params[i].def;
    c->set = (int)c->params[BK_CLOUD_SET];
    update_derived(c);
    build(c);
    return BK_OK;
}

void bk_cloud_reset(bk_cloud *c) {
    build(c);
}

void bk_cloud_set_param(bk_cloud *c, int param, float value) {
    if (param < 0 || param >= BK_CLOUD_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == c->params[param]) return;
    c->params[param] = v;
    if (param == BK_CLOUD_SET) {
        int set = (int)c->params[BK_CLOUD_SET];
        if (set != c->set) {
            c->set = set;
            build(c);
        }
    } else if (param == BK_CLOUD_DECAY) {
        compute_feedback(c);
    }
    update_derived(c);
}

float bk_cloud_get_param(const bk_cloud *c, int param) {
    if (param < 0 || param >= BK_CLOUD_NUM_PARAMS) return 0.0f;
    return c->params[param];
}

/* ── Processing ───────────────────────────────────────────────────── */

static double cloud_channel(bk_cloud *c, bk_cloud_channel *st, double in) {
    const cloud_set *cs = &k_sets[c->set];

    /* Input highpass then lowpass. */
    double hp = c->hp_a * (st->in_hp_y + in - st->in_hp_x);
    st->in_hp_x = in;
    st->in_hp_y = hp;
    st->in_lp += c->lp_a * (hp - st->in_lp);
    double x = st->in_lp;

    /* Drive with makeup: tanh(d·x)/tanh(d) is unity at peaks, so hotter
     * sets read as denser, not louder. */
    if (cs->drive > 0.0) x = tanh(x * cs->drive) / tanh(cs->drive);

    /* Predelay, write-then-read so 0 is a clean passthrough. */
    dsp_line_push(&st->pre, x);
    x = dsp_line_tap(&st->pre, c->pre_d + 1);

    /* Last sample's shimmer return re-enters before the diffusers. */
    x += st->shim_ret;

    for (int s = 0; s < cs->stages; s++) {
        double ph = st->ap_lfo_phase[s];
        double lfo = sin(BK_TWO_PI * ph) * c->mod_depth * 0.35;
        ph += st->ap_lfo_inc[s];
        if (ph >= 1.0) ph -= 1.0;
        st->ap_lfo_phase[s] = ph;
        x = dsp_line_ap_mod(&st->ap[s], x, cs->ap_g, (double)st->ap_len[s] + lfo);
    }

    double acc = 0.0;
    for (int i = 0; i < cs->lines; i++) {
        double ph = st->line_lfo_phase[i];
        double lfo = sin(BK_TWO_PI * ph) * c->mod_depth;
        ph += st->line_lfo_inc[i];
        if (ph >= 1.0) ph -= 1.0;
        st->line_lfo_phase[i] = ph;

        double tap = dsp_line_read(&st->line[i], st->line_len[i] + lfo);
        st->line_lp[i] += c->damp_a * (tap - st->line_lp[i]);
        double v = st->line_lp[i];
        /* tanh(s·v)/s: unity for small signals (RT60 holds), compresses
         * loud recirculations so dense material blooms. */
        if (cs->loop_sat > 0.0) v = tanh(v * cs->loop_sat) / cs->loop_sat;
        acc += (i & 1) ? -v : v;

        double fbv = v * st->line_fb[i];
        for (int a = 0; a < LINE_APS; a++)
            fbv = dsp_line_ap(&st->lap[i][a], fbv, 0.5);
        dsp_line_push(&st->line[i], x + fbv);
    }
    double wet = acc * (0.5 / sqrt((double)cs->lines));

    /* Shimmer: two taps walk the ring at `ratio`, each under a sin²
     * window that is zero where it splices, half a window apart so the
     * gains sum to one. */
    dsp_line_push(&st->shim, wet);
    if (c->shim_g > 0.0) {
        double sum = 0.0;
        for (int t = 0; t < 2; t++) {
            double phx = st->shim_phase[t];
            phx += (1.0 - c->ratio) / c->shim_win;
            phx -= floor(phx);
            st->shim_phase[t] = phx;
            double tapv = dsp_line_read(&st->shim, phx * c->shim_win + 1.0);
            double win = sin(BK_PI * phx);
            sum += tapv * win * win;
        }
        st->shim_lp += c->shim_lp_a * (sum - st->shim_lp);
        double hp2 = c->shim_hp_a * (st->shim_hp_y + st->shim_lp - st->shim_hp_x);
        st->shim_hp_x = st->shim_lp;
        st->shim_hp_y = hp2;
        st->shim_ret = tanh(hp2 * c->shim_g);
    } else {
        st->shim_ret = 0.0;
    }
    return wet;
}

void bk_cloud_tick(bk_cloud *c, float *l, float *r) {
    const double cross = k_sets[c->set].cross;
    double dry[2] = { (double)*l, (double)*r };
    double wet[2];
    for (int ch = 0; ch < 2; ch++) {
        double in = (1.0 - cross) * dry[ch] + cross * dry[1 - ch];
        wet[ch] = cloud_channel(c, &c->ch[ch], in);
    }
    double mix = c->params[BK_CLOUD_MIX];
    *l = (float)(dry[0] * (1.0 - mix) + wet[0] * mix);
    *r = (float)(dry[1] * (1.0 - mix) + wet[1] * mix);
}

void bk_cloud_process(bk_cloud *c, const float *in_l, const float *in_r,
                      float *out_l, float *out_r, int frames) {
    for (int i = 0; i < frames; i++) {
        float l = in_l[i], r = in_r[i];
        bk_cloud_tick(c, &l, &r);
        out_l[i] = l;
        out_r[i] = r;
    }
}

/* ── Generic interface ────────────────────────────────────────────── */

static size_t g_memory_size(const bk_unit_class *cls, float sr) { (void)cls; return bk_cloud_memory_size(sr); }
static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    return bk_cloud_init((bk_cloud *)u, sr, mem, size);
}
static void  g_reset(void *u) { bk_cloud_reset((bk_cloud *)u); }
static void  g_set(void *u, int p, float v) { bk_cloud_set_param((bk_cloud *)u, p, v); }
static float g_get(const void *u, int p) { return bk_cloud_get_param((const bk_cloud *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_cloud_process((bk_cloud *)u, in[0], in[1], out[0], out[1], n);
}

const bk_unit_class bk_cloud_class = {
    .id = "cloud",
    .name = "Cloud Reverb",
    .category = "reverb",
    .description = "Endless, lush wash reverb: slow-blooming density with a faintly "
        "chorused tail that never sits still, eight voiced spaces from light to deep, "
        "and an optional shimmer that pitch-shifts the tail as it feeds back.",
    .references = NULL,
    .num_inputs = 2,
    .num_outputs = 2,
    .num_params = BK_CLOUD_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_cloud),
    .memory_size = g_memory_size,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
