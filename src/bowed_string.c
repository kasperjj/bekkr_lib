/*
 * bk_bowed_string — see include/bekkr/bowed_string.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Digital waveguide bowed string (Smith 1986, 1992): two velocity-wave
 * delay loops, bow ↔ nut and bow ↔ bridge, meet at the bow. With v_h
 * the string velocity the two incoming waves give at the bow, the bow
 * adds
 *
 *     Δv · r(Δv),   Δv = v_bow − v_h,   r = min(1, (s·|Δv|/vel + 0.75)^−4)
 *
 * to both outgoing waves. r (Smith's bow table) is 1 while the bow
 * sticks, which drags the string to the bow's speed, and falls steeply
 * towards 0 as it slips. Because 0 ≤ r ≤ 1, the string at the bow can
 * never be pushed past the bow's own speed, and both terminations lose
 * energy (nut −1; bridge −g · lowpass with g < 1), so the loop gain is
 * below 1 by construction and the motion stays bounded by the bow speed:
 * it settles into Helmholtz stick-slip motion (McIntyre, Schumacher &
 * Woodhouse 1983) with no limiter needed. The friction curve is
 * normalised by the note velocity, so velocity scales the level without
 * changing the playable region.
 *
 * Voicing (all pitch-relative, so every note in range behaves alike).
 * The constants below were chosen by sweeping 41 Hz .. 2 kHz, 22.05 ..
 * 96 kHz and every param corner, keeping the string in Helmholtz
 * motion: in a waveguide bow model the alternatives are a locked
 * (silent) string when the bow is too heavy for its position, and
 * double slip, which sounds an octave up, when it is too light
 * (Schelleng's force limits).
 *  - pressure p: friction slope s = (4 − 3p) · (β / 0.2)^0.25. A lower
 *    slope widens the sticking region, i.e. a heavier bow; the β term
 *    adds force towards the bridge, where Helmholtz motion needs it.
 *  - position x: bow-to-bridge fraction β = 0.08 + 0.42x (at least two
 *    samples, so very high notes stay playable). Helmholtz amplitude
 *    grows as v_bow / β, so the bow speed is scaled by β to keep the
 *    level steady while the tone changes.
 *  - damping d: bridge loss g = 0.99 − 0.03d per round trip and a
 *    one-pole lowpass at 2^(3 − 1.5d) times the pitch (8 → 2.8
 *    harmonics), but never below 1.5/β harmonics: Helmholtz motion near
 *    the bridge needs those upper partials, and without them the bow
 *    locks and the string stops speaking. Damping also closes a "mute"
 *    lowpass on the output, 10 kHz → 310 Hz (never below 2 harmonics),
 *    outside the loop, followed by a 10 Hz DC blocker (the bow's mean
 *    push leaves a small offset on the string velocity, which a body
 *    would not radiate).
 *  - note_on: the bow bites harder for the first ~0.1 s (slope halved,
 *    relaxing back), which steers the attack into Helmholtz motion
 *    rather than double slip, much as a player starts a stroke.
 *  - note_off: bow speed and contact ease off over ~30 ms and the
 *    string loss switches to T60 = 0.35 s (0.2 s at full damping), like
 *    a player stopping the string rather than letting it ring open.
 *
 * Tuning: the delay lines total one period minus the lowpass's phase
 * delay, split β : 1 − β. Measured within ~15 cents everywhere (a few
 * cents sharp typically; most at mid-string, full pressure and damping).
 */
#include "voice_common.h"
#include "bekkr/bowed_string.h"

#define BOW_TAU       0.03    /* s: bow speed / contact attack and release */
#define GAIN_TAU      0.01    /* s: loop gain smoothing at note_on/off */
#define BOW_SPEED     0.55    /* bow speed at velocity 1, before the β scaling */
#define ONSET_BITE    0.5     /* extra bow force at note start (slope × 0.5) */
#define ONSET_TAU     0.1     /* s: decay of that extra force */
#define OUTPUT_GAIN   1.2     /* peaks stay below ~1 at velocity 1 */

static const bk_param_info k_params[BK_BOWED_STRING_NUM_PARAMS] = {
    { "pressure", "Pressure", "",
      "Bow force. Low is light and airy; high digs in for a denser, "
      "grittier tone.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.5f, 0, NULL },
    { "position", "Position", "",
      "Where the bow meets the string. 0 is right at the bridge (bright, "
      "glassy sul ponticello), 1 is mid-string (soft, hollow sul tasto "
      "with the even harmonics gone).",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.3f, 0, NULL },
    { "damping", "Damping", "",
      "String losses. 0 is bright and resonant, 1 dark and muted, as if "
      "played with a mute. Also shortens the ring after the note ends.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, 0.0f, 1.0f, 0.3f, 0, NULL },
    { "bend", "Bend", "st",
      "Pitch bend in semitones, tracked continuously. Modulate it for "
      "vibrato or slides.",
      BK_PARAM_FLOAT, BK_CURVE_LINEAR, -12.0f, 12.0f, 0.0f, 0, NULL },
};

size_t bk_bowed_string_memory_size(float sample_rate) {
    if (!(sample_rate > 0.0f)) return 0;
    return 2 * bk_align16((size_t)voice_delay_len(sample_rate) * sizeof(float));
}

/* Filter, delay lengths and release gain for the current pitch. */
static void retune(bk_bowed_string *s) {
    double hz = s->note_freq * s->bend_mult;
    if (!(hz > 0.0)) return;
    double sr = s->sample_rate;
    double period = sr / hz;
    double harmonics = s->harmonics;
    if (harmonics < 1.5 / s->beta) harmonics = 1.5 / s->beta;
    double fc = hz * harmonics;
    if (fc > 0.45 * sr) fc = 0.45 * sr;
    s->lp_coef = bk_onepole_hz(fc, sr);
    /* Compensate the lowpass's delay as seen by the 2nd harmonic: the
     * slip is timed by the sharp Helmholtz corner, i.e. by the upper
     * partials, and this tracks the measured pitch better than f0. */
    double lp_mag, lp_del;
    voice_onepole_response(s->lp_coef, 2.0 * hz, sr, &lp_mag, &lp_del);
    double line = period - lp_del;
    double beta = s->beta;
    if (beta * line < 2.0) beta = 2.0 / line;
    if (beta > 0.5) beta = 0.5;
    s->bridge_len = beta * line;
    s->neck_len = line - s->bridge_len;
    if (s->neck_len < 1.0) s->neck_len = 1.0;
    s->bow_scale = BOW_SPEED * beta;
    double mute = 10000.0 * pow(2.0, -5.0 * (double)s->params[BK_BOWED_STRING_DAMPING]);
    if (mute < 2.0 * hz) mute = 2.0 * hz;
    s->mute_coef = bk_onepole_hz(fmin(mute, 0.45 * sr), sr);
    s->gain_free = voice_t60_gain(period, s->t60_free, sr);
}

static void update_derived(bk_bowed_string *s, int param) {
    const int all = param < 0;
    double d = s->params[BK_BOWED_STRING_DAMPING];
    if (all || param == BK_BOWED_STRING_POSITION || param == BK_BOWED_STRING_PRESSURE) {
        s->beta = 0.08 + 0.42 * (double)s->params[BK_BOWED_STRING_POSITION];
        s->slope = (4.0 - 3.0 * (double)s->params[BK_BOWED_STRING_PRESSURE])
                 * pow(s->beta / 0.2, 0.25);
    }
    if (all || param == BK_BOWED_STRING_DAMPING) {
        s->harmonics = pow(2.0, 3.0 - 1.5 * d);
        s->gain_held = 0.99 - 0.03 * d;
        s->t60_free = 0.35 - 0.15 * d;
    }
    if (all || param == BK_BOWED_STRING_BEND)
        s->bend_mult = voice_semitones(s->params[BK_BOWED_STRING_BEND]);
    /* Pressure only shapes the bow's friction curve, not the tuning. */
    if (param != BK_BOWED_STRING_PRESSURE) retune(s);
}

bk_status bk_bowed_string_init(bk_bowed_string *s, float sample_rate,
                               void *memory, size_t memory_size) {
    if (!s || !(sample_rate > 0.0f) || !memory) return BK_ERR_ARGUMENT;
    if (memory_size < bk_bowed_string_memory_size(sample_rate)) return BK_ERR_MEMORY_SIZE;
    memset(s, 0, sizeof(*s));
    s->sample_rate = sample_rate;
    bk_arena arena = { (unsigned char *)memory, memory_size };
    int len = voice_delay_len(sample_rate);
    s->neck.buf = (float *)bk_arena_take(&arena, (size_t)len * sizeof(float));
    s->bridge.buf = (float *)bk_arena_take(&arena, (size_t)len * sizeof(float));
    s->neck.len = s->bridge.len = len;
    s->env_coef = bk_onepole_tau(BOW_TAU, sample_rate);
    s->onset_coef = exp(-1.0 / (ONSET_TAU * sample_rate));
    s->dc_coef = exp(-BK_TWO_PI * 10.0 / sample_rate);
    s->gain_coef = bk_onepole_tau(GAIN_TAU, sample_rate);
    for (int i = 0; i < BK_BOWED_STRING_NUM_PARAMS; i++) s->params[i] = k_params[i].def;
    update_derived(s, -1);
    bk_bowed_string_reset(s);
    return BK_OK;
}

void bk_bowed_string_reset(bk_bowed_string *s) {
    voice_delay_clear(&s->neck);
    voice_delay_clear(&s->bridge);
    s->lp = 0.0;
    s->mute = 0.0;
    s->dc_x = s->dc_y = 0.0;
    s->note_freq = 0.0;
    s->bow_target = 0.0;
    s->bow_speed = 0.0;
    s->contact = 0.0;
    s->onset = 0.0;
    s->gain = 0.0;
    s->active = 0;
}

void bk_bowed_string_set_param(bk_bowed_string *s, int param, float value) {
    if (param < 0 || param >= BK_BOWED_STRING_NUM_PARAMS) return;
    float v = bk_param_sanitize(&k_params[param], value);
    if (v == s->params[param]) return;
    s->params[param] = v;
    update_derived(s, param);
}

float bk_bowed_string_get_param(const bk_bowed_string *s, int param) {
    if (param < 0 || param >= BK_BOWED_STRING_NUM_PARAMS) return 0.0f;
    return s->params[param];
}

void bk_bowed_string_note_on(bk_bowed_string *s, float frequency, float velocity) {
    if (!(frequency > 0.0f)) return;
    if (!(velocity >= 0.0f)) velocity = 0.0f;
    if (velocity > 1.0f) velocity = 1.0f;
    int first = s->note_freq <= 0.0;
    s->note_freq = frequency;
    s->bow_target = velocity;
    s->bow_norm = velocity > 0.05f ? (double)velocity : 0.05;
    s->active = 1;
    s->onset = 1.0;
    retune(s);
    if (first) s->gain = s->gain_held;
}

void bk_bowed_string_note_off(bk_bowed_string *s) {
    s->active = 0;
}

/* Smith's bow reflection coefficient: 1 while sticking, falling off
 * steeply as the bow slips. */
static inline double bow_table(double dv, double slope) {
    double x = fabs(dv * slope) + 0.75;
    x = x * x;
    x = 1.0 / (x * x);
    return x > 1.0 ? 1.0 : x;
}

float bk_bowed_string_tick(bk_bowed_string *s) {
    if (s->note_freq <= 0.0) return 0.0f;

    double target = s->active ? s->bow_target : 0.0;
    s->bow_speed += s->env_coef * (target - s->bow_speed);
    s->contact += s->env_coef * ((s->active ? 1.0 : 0.0) - s->contact);
    double g = s->active ? s->gain_held : s->gain_free;
    s->gain += s->gain_coef * (g - s->gain);

    double at_bridge = voice_delay_read(&s->bridge, s->bridge_len);
    s->lp += s->lp_coef * (at_bridge - s->lp);
    double bridge_refl = -s->gain * s->lp;
    double nut_refl = -voice_delay_read(&s->neck, s->neck_len);

    double v_bow = s->bow_speed * s->bow_scale;
    double dv = v_bow - (bridge_refl + nut_refl);
    s->onset *= s->onset_coef;
    double slope = s->slope * (1.0 - ONSET_BITE * s->onset);
    double inject = s->contact * dv * bow_table(dv / s->bow_norm, slope);

    voice_delay_write(&s->neck, bridge_refl + inject);
    voice_delay_write(&s->bridge, nut_refl + inject);
    /* Idle once the bow has lifted and the string has rung out. */
    s->quiet = s->active ? 0
             : voice_quiet_update(s->quiet, fabs(at_bridge) + s->contact, s->bridge.len);
    s->mute += s->mute_coef * (at_bridge - s->mute);
    /* The body radiates no DC: the bow's mean push is blocked here, outside the loop. */
    double y = s->mute - s->dc_x + s->dc_coef * s->dc_y;
    s->dc_x = s->mute;
    s->dc_y = y;
    return (float)(y * OUTPUT_GAIN);
}

void bk_bowed_string_process(bk_bowed_string *s, float *out, int frames) {
    for (int i = 0; i < frames; i++) out[i] = bk_bowed_string_tick(s);
}

int bk_bowed_string_active(const bk_bowed_string *s) {
    return s->note_freq > 0.0 && (s->active || s->quiet < s->bridge.len);
}

/* ── Generic interface ────────────────────────────────────────────── */

static size_t g_memory_size(const bk_unit_class *cls, float sr) { (void)cls; return bk_bowed_string_memory_size(sr); }
static bk_status g_init(const bk_unit_class *cls, void *u, float sr, void *mem, size_t size) {
    (void)cls;
    return bk_bowed_string_init((bk_bowed_string *)u, sr, mem, size);
}
static void  g_reset(void *u) { bk_bowed_string_reset((bk_bowed_string *)u); }
static void  g_set(void *u, int p, float v) { bk_bowed_string_set_param((bk_bowed_string *)u, p, v); }
static float g_get(const void *u, int p) { return bk_bowed_string_get_param((const bk_bowed_string *)u, p); }
static void  g_process(void *u, const float *const *in, float *const *out, int n) {
    (void)in;
    bk_bowed_string_process((bk_bowed_string *)u, out[0], n);
}
static void  g_note_on(void *u, float hz, float vel) { bk_bowed_string_note_on((bk_bowed_string *)u, hz, vel); }
/* Note contract: release only for the note now playing, so a legato
 * note_on(new) followed by note_off(old) keeps sounding. */
static void  g_note_off(void *u, float hz) {
    bk_bowed_string *s = (bk_bowed_string *)u;
    if (bk_same_note(hz, s->note_freq)) bk_bowed_string_note_off(s);
}

static int   g_active(const void *u) { return bk_bowed_string_active((const bk_bowed_string *)u); }

const bk_unit_class bk_bowed_string_class = {
    .id = "bowed_string",
    .name = "Bowed String",
    .category = "voice",
    .description = "Bowed-string model: a waveguide string kept in stick-slip motion "
        "by a friction bow while the note is held, for cello, viola and fiddle-like "
        "sustained tones. Bend tracks live, so vibrato sounds natural.",
    .references = "M. E. McIntyre, R. T. Schumacher and J. Woodhouse, \"On the "
        "oscillations of musical instruments\", J. Acoust. Soc. Am. 74(5), 1983. "
        "J. O. Smith, \"Efficient simulation of the reed-bore and bow-string "
        "mechanisms\", Proc. ICMC, 1986. J. O. Smith, \"Physical modeling using "
        "digital waveguides\", Computer Music Journal 16(4), 1992.",
    .num_inputs = 0,
    .num_outputs = 1,
    .num_params = BK_BOWED_STRING_NUM_PARAMS,
    .params = k_params,
    .state_size = sizeof(bk_bowed_string),
    .memory_size = g_memory_size,
    .init = g_init,
    .reset = g_reset,
    .set_param = g_set,
    .get_param = g_get,
    .process = g_process,
    .note_on = g_note_on,
    .note_off = g_note_off,
    .active = g_active,
};
