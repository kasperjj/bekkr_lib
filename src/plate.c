/*
 * bk_plate — see include/bekkr/plate.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Lengths below are in samples at 44.1 kHz: Dattorro's figures (given at
 * 29.761 kHz) multiplied by ~1.4818, and rescaled again at init for the
 * actual sample rate. One deliberate deviation: the two modulated
 * allpasses use the paper's sample counts (672, 908) without the 44.1k
 * rescale — that is the voicing this plate was tuned with.
 */
#include <string.h>

#include "internal.h"
#include "bekkr/plate.h"

/* Buffer lengths at 44.1 kHz. For plain allpasses and delays the buffer
 * length is the delay; modulated allpasses read at MOD_BASE ± LFO inside
 * a larger buffer. */
static const int k_diff_len[4] = { 211, 159, 562, 411 };
static const double k_diff_g[4] = { 0.75, 0.75, 0.625, 0.625 };
#define MAP1_LEN 1010
#define TDL1_LEN 6610
#define AP2_LEN  2670
#define TDL2_LEN 5515
#define MAP3_LEN 1355
#define TDL3_LEN 6250
#define AP4_LEN  3940
#define TDL4_LEN 4690
#define MOD_BASE1 672.0
#define MOD_BASE2 908.0
#define LFO_DEPTH 8.0    /* samples */
#define LFO_HZ    1.0

/* Output taps (paper's Table 2), samples at 44.1 kHz. Order per channel:
 * the line each tap reads is fixed in tick(). */
static const int k_taps_l[7] = { 394, 4407, 2835, 2958, 2949, 277, 1580 };
static const int k_taps_r[7] = { 523, 5374, 1820, 3961, 3128, 496, 179 };

static const bk_param_info k_params[BK_PLATE_NUM_PARAMS] = {
    { "decay", "Decay", "",
      "Tail length, from a short splash to a long shimmering wash.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.7f, 0, NULL },
    { "damping", "Damping", "",
      "How quickly high frequencies die away inside the tail. Higher is "
      "darker and more natural; 0 keeps the metallic sheen.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.35f, 0, NULL },
    { "bandwidth", "Bandwidth", "",
      "Brightness of what enters the plate. 1 is bright and vintage, "
      "lower values are mellow.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.7f, 0, NULL },
    { "mix", "Mix", "",
      "Dry/wet balance: 0 is dry only, 1 is reverb only.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.3f, 0, NULL },
};

/* ── Delay-line primitives ────────────────────────────────────────── */

/* Schroeder allpass whose delay is the full buffer length. */
static inline double line_ap(bk_plate_line *ln, double in, double g) {
    double v = (double)ln->buf[ln->pos];
    double w = in + g * v;
    ln->buf[ln->pos] = (float)w;
    if (++ln->pos >= ln->len) ln->pos = 0;
    return -g * w + v;
}

/* Allpass reading at a modulated, linearly interpolated delay. */
static inline double line_ap_mod(bk_plate_line *ln, double in, double g, double delay) {
    double tap = (double)ln->pos - delay;
    while (tap < 0.0) tap += (double)ln->len;
    while (tap >= (double)ln->len) tap -= (double)ln->len;
    int i0 = (int)tap;
    int i1 = i0 + 1; if (i1 >= ln->len) i1 = 0;
    double f = tap - (double)i0;
    double v = (1.0 - f) * (double)ln->buf[i0] + f * (double)ln->buf[i1];
    double w = in + g * v;
    ln->buf[ln->pos] = (float)w;
    if (++ln->pos >= ln->len) ln->pos = 0;
    return -g * w + v;
}

/* Plain delay of the full buffer length. */
static inline double line_delay(bk_plate_line *ln, double in) {
    double out = (double)ln->buf[ln->pos];
    ln->buf[ln->pos] = (float)in;
    if (++ln->pos >= ln->len) ln->pos = 0;
    return out;
}

/* Value written `back` samples before the next write position. */
static inline double line_tap(const bk_plate_line *ln, int back) {
    int i = ln->pos - back;
    while (i < 0) i += ln->len;
    return (double)ln->buf[i];
}

/* ── Setup ─────────────────────────────────────────────────────────── */

/* Every line in allocation order, with its 44.1 kHz length. */
#define NUM_LINES 12
static bk_plate_line *line_at(bk_plate *p, int i, int *len_ref) {
    static const int lens[NUM_LINES] = {
        0, 0, 0, 0,
        MAP1_LEN, TDL1_LEN, AP2_LEN, TDL2_LEN,
        MAP3_LEN, TDL3_LEN, AP4_LEN, TDL4_LEN,
    };
    if (i < 4) { *len_ref = k_diff_len[i]; return &p->diff[i]; }
    *len_ref = lens[i];
    switch (i) {
    case 4:  return &p->map1;
    case 5:  return &p->tdl1;
    case 6:  return &p->ap2;
    case 7:  return &p->tdl2;
    case 8:  return &p->map3;
    case 9:  return &p->tdl3;
    case 10: return &p->ap4;
    default: return &p->tdl4;
    }
}

size_t bk_plate_memory_size(float sample_rate) {
    if (!(sample_rate > 0.0f)) return 0;
    bk_plate tmp;
    size_t total = 0;
    for (int i = 0; i < NUM_LINES; i++) {
        int ref;
        line_at(&tmp, i, &ref);
        total += bk_align16((size_t)bk_scale_len(ref, sample_rate) * sizeof(float));
    }
    return total;
}

static void update_derived(bk_plate *p) {
    double sr = p->sample_rate;
    p->decay = (double)p->params[BK_PLATE_DECAY] * 0.85;
    /* The damping/bandwidth mappings are one-pole coefficients voiced at
     * 44.1 kHz; rescale so their cutoffs hold at other rates. */
    p->damp_coef = bk_onepole_rescale(1.0 - (double)p->params[BK_PLATE_DAMPING] * 0.6, sr);
    p->bw_coef = bk_onepole_rescale(0.5 + (double)p->params[BK_PLATE_BANDWIDTH] * 0.45, sr);
}

bk_status bk_plate_init(bk_plate *p, float sample_rate, void *memory, size_t memory_size) {
    if (!p || !(sample_rate > 0.0f) || !memory) return BK_ERR_ARGUMENT;
    if (memory_size < bk_plate_memory_size(sample_rate)) return BK_ERR_MEMORY_SIZE;
    memset(p, 0, sizeof(*p));
    p->sample_rate = sample_rate;

    bk_arena arena = { (unsigned char *)memory, memory_size };
    for (int i = 0; i < NUM_LINES; i++) {
        int ref;
        bk_plate_line *ln = line_at(p, i, &ref);
        ln->len = bk_scale_len(ref, sample_rate);
        ln->buf = (float *)bk_arena_take(&arena, (size_t)ln->len * sizeof(float));
    }

    double k = sample_rate / BK_REF_RATE;
    p->mod_base1 = MOD_BASE1 * k;
    p->mod_base2 = MOD_BASE2 * k;
    p->lfo_depth = LFO_DEPTH * k;
    p->lfo_inc = LFO_HZ / sample_rate;
    for (int i = 0; i < 7; i++) {
        p->taps_l[i] = bk_scale_len(k_taps_l[i], sample_rate);
        p->taps_r[i] = bk_scale_len(k_taps_r[i], sample_rate);
    }

    for (int i = 0; i < BK_PLATE_NUM_PARAMS; i++) p->params[i] = k_params[i].def;
    update_derived(p);
    bk_plate_reset(p);
    return BK_OK;
}

void bk_plate_reset(bk_plate *p) {
    for (int i = 0; i < NUM_LINES; i++) {
        int ref;
        bk_plate_line *ln = line_at(p, i, &ref);
        memset(ln->buf, 0, (size_t)ln->len * sizeof(float));
        ln->pos = 0;
    }
    p->lp_in = p->lp_damp1 = p->lp_damp2 = 0.0;
    p->fb1 = p->fb2 = 0.0;
    p->lfo_phase = 0.0;
}

void bk_plate_set_param(bk_plate *p, int param, float value) {
    if (param < 0 || param >= BK_PLATE_NUM_PARAMS) return;
    p->params[param] = bk_param_sanitize(&k_params[param], value);
    update_derived(p);
}

float bk_plate_get_param(const bk_plate *p, int param) {
    if (param < 0 || param >= BK_PLATE_NUM_PARAMS) return 0.0f;
    return p->params[param];
}

/* ── Processing ───────────────────────────────────────────────────── */

void bk_plate_tick(bk_plate *p, float *l, float *r) {
    const double decay = p->decay;

    /* Mono into the tank, pre-attenuated so full-scale stereo can't push
     * it past unity. */
    double in = ((double)*l + (double)*r) * 0.5;
    p->lp_in += p->bw_coef * (in - p->lp_in);
    double x = p->lp_in;

    for (int i = 0; i < 4; i++) x = line_ap(&p->diff[i], x, k_diff_g[i]);

    /* One slow LFO drives both modulated allpasses in opposite phase. */
    double lfo = sin(BK_TWO_PI * p->lfo_phase) * p->lfo_depth;
    p->lfo_phase += p->lfo_inc;
    if (p->lfo_phase >= 1.0) p->lfo_phase -= 1.0;

    /* Both loops read the previous sample's cross-feedback. */
    double fb1 = p->fb1, fb2 = p->fb2;

    double a = x + fb2;
    a = line_ap_mod(&p->map1, a, -0.7, p->mod_base1 + lfo);
    a = line_delay(&p->tdl1, a);
    p->lp_damp1 += p->damp_coef * (a - p->lp_damp1);
    a = p->lp_damp1 * decay;
    a = line_ap(&p->ap2, a, 0.5);
    a = line_delay(&p->tdl2, a);

    double b = x + fb1;
    b = line_ap_mod(&p->map3, b, -0.7, p->mod_base2 - lfo);
    b = line_delay(&p->tdl3, b);
    p->lp_damp2 += p->damp_coef * (b - p->lp_damp2);
    b = p->lp_damp2 * decay;
    b = line_ap(&p->ap4, b, 0.5);
    b = line_delay(&p->tdl4, b);

    p->fb1 = a * decay;
    p->fb2 = b * decay;

    /* Seven taps per channel: mostly from the opposite loop, a few from
     * the near one, for a dense, decorrelated early field. */
    const int *tl = p->taps_l, *tr = p->taps_r;
    double wet_l = 0.6 * (  line_tap(&p->tdl3, tl[0])
                          + line_tap(&p->tdl3, tl[1])
                          - line_tap(&p->ap4,  tl[2])
                          + line_tap(&p->tdl4, tl[3])
                          - line_tap(&p->tdl1, tl[4])
                          - line_tap(&p->ap2,  tl[5])
                          - line_tap(&p->tdl2, tl[6]));
    double wet_r = 0.6 * (  line_tap(&p->tdl1, tr[0])
                          + line_tap(&p->tdl1, tr[1])
                          - line_tap(&p->ap2,  tr[2])
                          + line_tap(&p->tdl2, tr[3])
                          - line_tap(&p->tdl3, tr[4])
                          - line_tap(&p->ap4,  tr[5])
                          - line_tap(&p->tdl4, tr[6]));

    double mix = p->params[BK_PLATE_MIX];
    *l = (float)((double)*l * (1.0 - mix) + wet_l * mix);
    *r = (float)((double)*r * (1.0 - mix) + wet_r * mix);
}

void bk_plate_process(bk_plate *p, const float *in_l, const float *in_r,
                      float *out_l, float *out_r, int frames) {
    for (int i = 0; i < frames; i++) {
        float l = in_l[i], r = in_r[i];
        bk_plate_tick(p, &l, &r);
        out_l[i] = l;
        out_r[i] = r;
    }
}

/* ── Generic interface ────────────────────────────────────────────── */

static bk_status g_init(void *u, float sr, void *mem, size_t size) {
    return bk_plate_init((bk_plate *)u, sr, mem, size);
}
static void  g_reset(void *u) { bk_plate_reset((bk_plate *)u); }
static void  g_set(void *u, int p, float v) { bk_plate_set_param((bk_plate *)u, p, v); }
static float g_get(const void *u, int p) { return bk_plate_get_param((const bk_plate *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    bk_plate_process((bk_plate *)u, in[0], in[1], out[0], out[1], n);
}

const bk_unit_class bk_plate_class = {
    .id = "plate",
    .name = "Plate Reverb",
    .category = "reverb",
    .description = "The classic studio plate: instant dense bloom, bright sheen, more "
        "splash than space. Flatters drums and percussive material.",
    .references = "J. Dattorro, \"Effect Design, Part 1: Reverberator and Other Filters\", "
        "J. Audio Eng. Soc. 45(9), 1997.",
    .num_inputs = 2,
    .num_outputs = 2,
    .num_params = BK_PLATE_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_plate),
    .memory_size = bk_plate_memory_size,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
};
