/*
 * bk_bowed_string — bowed-string physical model.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * A string kept sounding by a bow for as long as the note is held:
 * cello, viola and fiddle-like sustained tones, from airy and soft to
 * gritty and biting. Pressure sets how hard the bow grips; position
 * moves the contact point from right at the bridge (bright, glassy) to
 * mid-string (soft, hollow); damping goes from bright and resonant to
 * dark and muted. Bend retunes continuously, so vibrato and slides
 * sound natural. Velocity sets the bow speed, i.e. the level, without
 * changing the tone. Generator: no input, mono output; silent until
 * the first note.
 *
 * Topology: a digital waveguide string. Two delay lines (bow ↔ nut,
 * bow ↔ bridge) carry velocity waves; the nut reflects with −1, the
 * bridge with a loss g < 1 and a damping lowpass. At the bow, Smith's
 * friction table decides each sample how much the bow drags the string
 * towards its own speed (sticking) or lets it go (slipping), which
 * builds up Helmholtz stick-slip motion. The bow can never push the
 * string faster than itself and the loop loses energy every round
 * trip, so the output is bounded by design: peaks stay below about
 * ±1 at velocity 1 at every pitch and setting, with no DC drift and no
 * limiter. The output is the velocity wave arriving at the bridge.
 *
 * Notes: note_on starts bowing at the new pitch; on a note already
 * sounding it changes pitch legato, keeping the string's motion.
 * note_off eases the bow off over ~30 ms and the string is damped
 * (60 dB in 0.2 .. 0.35 s depending on damping). Through the generic
 * class, note_off acts only for the note now playing;
 * bk_bowed_string_note_off() lifts the bow whatever is playing.
 *
 * Memory: the delay lines live in memory you provide; ask
 * bk_bowed_string_memory_size() (about 33 KB at 44.1 kHz, enough for
 * notes down to about 11 Hz).
 *
 * References:
 *   M. E. McIntyre, R. T. Schumacher and J. Woodhouse, "On the
 *   oscillations of musical instruments", J. Acoust. Soc. Am. 74(5),
 *   1983.
 *   J. O. Smith, "Efficient simulation of the reed-bore and bow-string
 *   mechanisms", Proc. International Computer Music Conference, 1986.
 *   J. O. Smith, "Physical modeling using digital waveguides",
 *   Computer Music Journal 16(4), 1992.
 *
 * Example:
 *   size_t size = bk_bowed_string_memory_size(48000.0f);
 *   bk_bowed_string s;
 *   bk_bowed_string_init(&s, 48000.0f, malloc(size), size);
 *   bk_bowed_string_note_on(&s, bk_note_to_hz(43), 1.0f);
 *   bk_bowed_string_process(&s, out, n);
 *   bk_bowed_string_note_off(&s);
 */
#ifndef BEKKR_BOWED_STRING_H
#define BEKKR_BOWED_STRING_H

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_bowed_string_param {
    BK_BOWED_STRING_PRESSURE = 0,  /* 0 .. 1, default 0.5: bow force */
    BK_BOWED_STRING_POSITION,      /* 0 .. 1, default 0.3: contact point */
    BK_BOWED_STRING_DAMPING,       /* 0 .. 1, default 0.3: high-frequency loss */
    BK_BOWED_STRING_BEND,          /* semitones, -12 .. 12, default 0 */
    BK_BOWED_STRING_NUM_PARAMS
} bk_bowed_string_param;

/* Fractional delay line shared by the waveguide voices. Private. */
#ifndef BK_VOICE_DELAY_DEFINED
#define BK_VOICE_DELAY_DEFINED
typedef struct bk_voice_delay {
    float *buf;
    int    len;
    int    w;
} bk_voice_delay;
#endif

typedef struct bk_bowed_string {
    float  params[BK_BOWED_STRING_NUM_PARAMS];
    double sample_rate;
    /* derived */
    double slope, beta, harmonics, t60_free, bend_mult;
    double env_coef, gain_coef, onset_coef, dc_coef;
    double lp_coef, mute_coef, bow_scale;   /* per pitch */
    double neck_len, bridge_len;   /* delay-line lengths, samples */
    double gain_held, gain_free;   /* bridge loss per round trip */
    /* state */
    bk_voice_delay neck, bridge;
    double lp;             /* bridge lowpass */
    double mute;           /* output lowpass */
    double dc_x, dc_y;     /* output DC blocker */
    double note_freq;      /* 0 = no note yet */
    double bow_target;     /* velocity of the held note */
    double bow_norm;       /* friction curve scale: velocity, floored */
    double bow_speed;      /* smoothed, 0 .. 1 */
    double contact;        /* bow on the string, smoothed 0 .. 1 */
    double gain;           /* smoothed loop gain */
    double onset;          /* extra bite at note start, 1 → 0 */
    int    active;         /* note held */
    int    quiet;          /* consecutive near-silent samples after release */
} bk_bowed_string;

size_t bk_bowed_string_memory_size(float sample_rate);
bk_status bk_bowed_string_init(bk_bowed_string *s, float sample_rate,
                               void *memory, size_t memory_size);
/* Silence the string and forget the note. */
void  bk_bowed_string_reset(bk_bowed_string *s);
void  bk_bowed_string_set_param(bk_bowed_string *s, int param, float value);
float bk_bowed_string_get_param(const bk_bowed_string *s, int param);
/* Start bowing at `frequency` Hz (legato if a note is sounding).
 * `velocity` 0 .. 1 sets the bow speed, i.e. the level. */
void  bk_bowed_string_note_on(bk_bowed_string *s, float frequency, float velocity);
/* Lift the bow; the string is damped and falls silent. */
void  bk_bowed_string_note_off(bk_bowed_string *s);
float bk_bowed_string_tick(bk_bowed_string *s);
void  bk_bowed_string_process(bk_bowed_string *s, float *out, int frames);
/* Nonzero while the bow is on or the string is still ringing (until it
 * has stayed below -100 dB for a full trip round the delay lines). */
int   bk_bowed_string_active(const bk_bowed_string *s);

extern const bk_unit_class bk_bowed_string_class;

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_BOWED_STRING_H */
