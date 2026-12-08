/*
 * bk_blown_pipe — see include/bekkr/blown_pipe.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Waveguide flute in Cook's arrangement (bore delay, jet delay, jet and
 * end reflection coefficients of 0.5, breath noise riding on the jet),
 * with two changes that make it well-behaved everywhere:
 *
 *  - Jet: Cook uses the cubic x³ − x around a DC breath pressure, whose
 *    useful window is narrow (too little pressure and it never speaks,
 *    too much and it clips and chokes). Here the jet is
 *        A · (tanh(G · u / A + c) − tanh(c))
 *    with A the breath level and u the delayed jet disturbance: the
 *    breath scales the level, the small-signal slope G is the same at
 *    every breath, and the jet saturates at ±A, which bounds the loop.
 *    The offset c = 0.5 (1 − embouchure) makes it asymmetric, which is
 *    what puts even harmonics into a flute tone.
 *  - Gain: G is set per pitch from the loop's own losses (open-end gain
 *    g, damping lowpass, DC blocker, jet lowpass) as threshold × margin,
 *    margin = (1.3 + 2.7 e)(0.9 + 0.2 b), so the jet is always just as far
 *    above the oscillation threshold whatever the pitch or damping. Low
 *    notes get extra margin so they still speak within ~0.1 s.
 *
 * The jet lowpass (3 harmonics) keeps the jet from favouring upper
 * modes, so notes do not jump register. Delay lengths subtract each
 * filter's phase delay at the pitch, which keeps notes within ~15 cents
 * (the lowest notes, with their extra margin, sit slightly flat).
 * Damping d: harmonics 2^(5 − 3.5d) (32 → 2.8) for the end lowpass and
 * g = 0.99 − 0.06d. Breath b: level b · velocity, turbulence
 * (0.02 + 0.2b) of the level.
 */
#include "dsp_rng.h"
#include "voice_common.h"
#include "bekkr/blown_pipe.h"

#define BREATH_TAU   0.02    /* s: breath attack / release */
#define GAIN_TAU     0.01    /* s: loop gain smoothing at note_on/off */
#define DC_HZ        10.0    /* in-loop DC blocker corner */
#define JET_LP       3.0     /* jet lowpass corner, in harmonics of the pitch */
#define JET_REFL     0.5     /* bore wave fed back into the jet */
#define END_REFL     0.5     /* bore wave reflected straight back */
#define SPEAK_RATE   30.0    /* 1/s: slowest start-up growth (e-folds per second) */
#define OUTPUT_GAIN  0.38    /* peaks stay below ~1 at breath and velocity 1 */

static const bk_param_info k_params[BK_BLOWN_PIPE_NUM_PARAMS] = {
    { "breath", "Breath", "",
      "How hard you blow: louder, breathier and a little brighter. 0 is "
      "silent.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.6f, 0, NULL },
    { "embouchure", "Embouchure", "",
      "How the jet meets the edge. Low is soft and breathy, flute-like with "
      "even harmonics; high is hard and hollow, a reedy, clarinet-like tone "
      "of odd harmonics.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.4f, 0, NULL },
    { "damping", "Damping", "",
      "Losses in the pipe. 0 is bright and ringing, 1 dark and muffled. "
      "Also shortens the release.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.3f, 0, NULL },
};

size_t bk_blown_pipe_memory_size(float sample_rate) {
    if (!(sample_rate > 0.0f)) return 0;
    return 2 * bk_align16((size_t)voice_delay_len(sample_rate) * sizeof(float));
}

/* Jet gain for the current pitch: the embouchure's margin above the
 * slope at which the loop just sustains. */
static void update_jet_gain(bk_blown_pipe *p) {
    double hz = p->note_freq;
    if (!(hz > 0.0)) return;
    double loss = p->loss;
    /* Small-signal growth per round trip is about 1 + (margin − 1) ·
     * (1 − loss · END_REFL); low notes take few round trips per second,
     * so raise their margin until the tone builds at SPEAK_RATE. */
    double margin = 1.0 + SPEAK_RATE / (hz * (1.0 - loss * END_REFL));
    if (margin < p->margin) margin = p->margin;
    p->jet_gain = p->threshold * margin / (1.0 - p->jet_bias * p->jet_bias);
}

/* Delay lengths, filters and jet gain for the current pitch. */
static void retune(bk_blown_pipe *p) {
    double hz = p->note_freq;
    if (!(hz > 0.0)) return;
    double sr = p->sample_rate;
    double period = sr / hz;
    double lp_mag, lp_del, dc_mag, dc_del, jet_mag, jet_del;

    p->lp_coef = bk_onepole_hz(fmin(hz * p->harmonics, 0.45 * sr), sr);
    p->jlp_coef = bk_onepole_hz(fmin(hz * JET_LP, 0.45 * sr), sr);
    voice_onepole_response(p->lp_coef, hz, sr, &lp_mag, &lp_del);
    voice_onepole_response(p->jlp_coef, hz, sr, &jet_mag, &jet_del);
    voice_first_order(1.0, -1.0, -p->dc_coef, hz, sr, &dc_mag, &dc_del);

    /* Bore: one period round trip; jet: half a period. */
    p->bore_len = period - lp_del - dc_del;
    p->jet_len = 0.5 * period - jet_del;
    if (p->bore_len < 1.0) p->bore_len = 1.0;
    if (p->jet_len < 1.0) p->jet_len = 1.0;

    /* Jet slope at which the loop just sustains at the pitch. */
    p->loss = p->gain_held * lp_mag * dc_mag;
    p->threshold = (1.0 / p->loss - END_REFL) / (JET_REFL * jet_mag);
    p->gain_free = voice_t60_gain(period, p->t60_free, sr);
    update_jet_gain(p);
}

static void update_derived(bk_blown_pipe *p, int param) {
    double b = p->params[BK_BLOWN_PIPE_BREATH];
    double e = p->params[BK_BLOWN_PIPE_EMBOUCHURE];
    double d = p->params[BK_BLOWN_PIPE_DAMPING];
    p->noise_gain = 0.02 + 0.2 * b;
    p->margin = (1.3 + 2.7 * e) * (0.9 + 0.2 * b);
    if (param < 0 || param == BK_BLOWN_PIPE_EMBOUCHURE) {
        p->offset = 0.5 * (1.0 - e);
        p->jet_bias = tanh(p->offset);
    }
    if (param < 0 || param == BK_BLOWN_PIPE_DAMPING) {
        p->harmonics = pow(2.0, 5.0 - 3.5 * d);
        p->gain_held = 0.99 - 0.06 * d;
        p->t60_free = 0.3 - 0.15 * d;
        retune(p);
    } else {
        /* Breath and embouchure only move the jet gain, not the tuning. */
        update_jet_gain(p);
    }
}

bk_status bk_blown_pipe_init(bk_blown_pipe *p, float sample_rate,
                             void *memory, size_t memory_size) {
    if (!p || !(sample_rate > 0.0f) || !memory) return BK_ERR_ARGUMENT;
    if (memory_size < bk_blown_pipe_memory_size(sample_rate)) return BK_ERR_MEMORY_SIZE;
    memset(p, 0, sizeof(*p));
    p->sample_rate = sample_rate;
    bk_arena arena = { (unsigned char *)memory, memory_size };
    int len = voice_delay_len(sample_rate);
    p->bore.buf = (float *)bk_arena_take(&arena, (size_t)len * sizeof(float));
    p->jet.buf = (float *)bk_arena_take(&arena, (size_t)len * sizeof(float));
    p->bore.len = p->jet.len = len;
    p->env_coef = bk_onepole_tau(BREATH_TAU, sample_rate);
    p->gain_coef = bk_onepole_tau(GAIN_TAU, sample_rate);
    p->dc_coef = exp(-BK_TWO_PI * DC_HZ / sample_rate);
    for (int i = 0; i < BK_BLOWN_PIPE_NUM_PARAMS; i++) p->params[i] = k_params[i].def;
    update_derived(p, -1);
    bk_blown_pipe_reset(p);
    return BK_OK;
}

void bk_blown_pipe_reset(bk_blown_pipe *p) {
    voice_delay_clear(&p->bore);
    voice_delay_clear(&p->jet);
    p->rng = dsp_rng_seed(p->seed);
    p->lp = 0.0;
    p->jlp = 0.0;
    p->dc_x = p->dc_y = 0.0;
    p->note_freq = 0.0;
    p->velocity = 0.0;
    p->breath = 0.0;
    p->gain = 0.0;
    p->active = 0;
}

void bk_blown_pipe_seed(bk_blown_pipe *p, uint32_t seed) {
    p->seed = seed;
    p->rng = dsp_rng_seed(seed);
}

void bk_blown_pipe_set_param(bk_blown_pipe *p, int param, float value) {
    if (param < 0 || param >= BK_BLOWN_PIPE_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == p->params[param]) return;
    p->params[param] = v;
    update_derived(p, param);
}

float bk_blown_pipe_get_param(const bk_blown_pipe *p, int param) {
    if (param < 0 || param >= BK_BLOWN_PIPE_NUM_PARAMS) return 0.0f;
    return p->params[param];
}

void bk_blown_pipe_note_on(bk_blown_pipe *p, float frequency, float velocity) {
    if (!(frequency > 0.0f)) return;
    if (!(velocity >= 0.0f)) velocity = 0.0f;
    if (velocity > 1.0f) velocity = 1.0f;
    int first = p->note_freq <= 0.0;
    p->note_freq = frequency;
    p->velocity = velocity;
    p->active = 1;
    retune(p);
    if (first) p->gain = p->gain_held;
}

void bk_blown_pipe_note_off(bk_blown_pipe *p) {
    p->active = 0;
}

float bk_blown_pipe_tick(bk_blown_pipe *p) {
    if (p->note_freq <= 0.0) return 0.0f;

    double target = p->active ? p->params[BK_BLOWN_PIPE_BREATH] * p->velocity : 0.0;
    p->breath += p->env_coef * (target - p->breath);
    double g = p->active ? p->gain_held : p->gain_free;
    p->gain += p->gain_coef * (g - p->gain);
    double amp = p->breath;

    /* Open end: lowpass and loss, then the DC blocker. */
    double at_end = voice_delay_read(&p->bore, p->bore_len);
    p->lp += p->lp_coef * (at_end - p->lp);
    double refl = p->gain * p->lp;
    double y = refl - p->dc_x + p->dc_coef * p->dc_y;
    p->dc_x = refl;
    p->dc_y = y;
    refl = y;

    /* Jet: travels half a period, then is deflected in or out of the
     * pipe by a saturating, offset sigmoid. */
    p->jlp += p->jlp_coef * (voice_delay_read(&p->jet, p->jet_len) - p->jlp);
    double jet = 0.0;
    if (amp > 1e-9)
        jet = amp * (tanh(p->jet_gain * p->jlp / amp + p->offset) - p->jet_bias);
    double turbulence = amp * p->noise_gain * dsp_rng_bipolar(&p->rng);

    voice_delay_write(&p->jet, turbulence - JET_REFL * refl);
    voice_delay_write(&p->bore, jet + END_REFL * refl);
    /* Idle once the breath is gone and the bore has rung out. */
    p->quiet = p->active ? 0 : voice_quiet_update(p->quiet, fabs(at_end) + amp, p->bore.len);
    return (float)(refl * OUTPUT_GAIN);
}

void bk_blown_pipe_process(bk_blown_pipe *p, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_blown_pipe_tick(p);
}

int bk_blown_pipe_active(const bk_blown_pipe *p) {
    return p->note_freq > 0.0 && (p->active || p->quiet < p->bore.len);
}

/* ── Generic interface ────────────────────────────────────────────── */

static size_t g_memory_size(const bk_unit_class *cls, float sr) { (void)cls; return bk_blown_pipe_memory_size(sr); }
static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    return bk_blown_pipe_init((bk_blown_pipe *)u, sr, mem, size);
}
static void  g_reset(void *u) { bk_blown_pipe_reset((bk_blown_pipe *)u); }
static void  g_set(void *u, int p, float v) { bk_blown_pipe_set_param((bk_blown_pipe *)u, p, v); }
static float g_get(const void *u, int p) { return bk_blown_pipe_get_param((const bk_blown_pipe *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    (void)in;
    bk_blown_pipe_process((bk_blown_pipe *)u, out[0], n);
}
static void  g_note_on(void *u, float hz, float vel) { bk_blown_pipe_note_on((bk_blown_pipe *)u, hz, vel); }
/* Note contract: release only for the note now playing, so a legato
 * note_on(new) followed by note_off(old) keeps sounding. */
static void  g_note_off(void *u, float hz) {
    bk_blown_pipe *p = (bk_blown_pipe *)u;
    if (bk_same_note(hz, p->note_freq)) bk_blown_pipe_note_off(p);
}
static void  g_seed(void *u, uint32_t seed) { bk_blown_pipe_seed((bk_blown_pipe *)u, seed); }

static int   g_active(const void *u) { return bk_blown_pipe_active((const bk_blown_pipe *)u); }

const bk_unit_class bk_blown_pipe_class = {
    .id = "blown_pipe",
    .name = "Blown Pipe",
    .category = "voice",
    .description = "Wind-instrument model: an air jet blown across a pipe, with "
        "breath noise in the tone. From soft, breathy flute to hollow, reedy "
        "clarinet-like tones; sustains while the note is held.",
    .references = "P. R. Cook, \"Real Sound Synthesis for Interactive Applications\", "
        "A K Peters, 2002. J. O. Smith, \"Physical modeling using digital "
        "waveguides\", Computer Music Journal 16(4), 1992. N. H. Fletcher and "
        "T. D. Rossing, \"The Physics of Musical Instruments\", 2nd ed., "
        "Springer, 1998.",
    .num_inputs = 0,
    .num_outputs = 1,
    .num_params = BK_BLOWN_PIPE_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_blown_pipe),
    .memory_size = g_memory_size,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .note_on = g_note_on,
    .note_off = g_note_off,
    .active = g_active,
    .seed = g_seed,
};
