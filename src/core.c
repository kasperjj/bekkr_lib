/*
 * Registry, heap helpers and small conversions.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include <stdlib.h>
#include <string.h>

#include "internal.h"
#include "bekkr/bekkr.h"

/* Every unit, in the order the registry presents them. Add new units
 * here (and to bekkr.h). */
static const bk_unit_class *const k_units[] = {
    &bk_additive_class,
    &bk_fm_osc_class,
    &bk_formant_osc_class,
    &bk_morph_osc_class,
    &bk_noise_class,
    &bk_osc_class,
    &bk_phase_distortion_class,
    &bk_pulse_osc_class,
    &bk_sampler_class,
    &bk_saw_stack_class,
    &bk_sub_osc_class,
    &bk_blown_pipe_class,
    &bk_bowed_string_class,
    &bk_fm_voice_class,
    &bk_plucked_string_class,
    &bk_clap_class,
    &bk_hat_class,
    &bk_kick_class,
    &bk_rim_class,
    &bk_snare_class,
    &bk_comb_resonator_class,
    &bk_dj_filter_class,
    &bk_filter_bank_class,
    &bk_formant_filter_class,
    &bk_ladder_class,
    &bk_lowpass_gate_class,
    &bk_resonator_class,
    &bk_svf_class,
    &bk_vocoder_class,
    &bk_parametric_eq_class,
    &bk_parametric_eq_stereo_class,
    &bk_tilt_eq_class,
    &bk_compressor_class,
    &bk_ducker_class,
    &bk_dynamic_eq_class,
    &bk_glue_compressor_class,
    &bk_maximizer_class,
    &bk_multiband_compressor_class,
    &bk_step_gate_class,
    &bk_transient_shaper_class,
    &bk_vca_class,
    &bk_air_exciter_class,
    &bk_bitcrusher_class,
    &bk_bus_color_class,
    &bk_bus_drive_class,
    &bk_distort_class,
    &bk_saturate_class,
    &bk_tape_class,
    &bk_wavefolder_class,
    &bk_chorus_class,
    &bk_flanger_class,
    &bk_phaser_class,
    &bk_ring_modulator_class,
    &bk_rotary_class,
    &bk_wobble_dust_class,
    &bk_pitch_shift_class,
    &bk_delay_class,
    &bk_multitap_delay_class,
    &bk_reverse_class,
    &bk_swell_echo_class,
    &bk_tape_echo_class,
    &bk_cloud_class,
    &bk_hall_class,
    &bk_plate_class,
    &bk_room_class,
    &bk_rumble_class,
    &bk_spring_class,
    &bk_granular_blur_class,
    &bk_granular_class,
    &bk_granular_freeze_class,
    &bk_granular_scrub_class,
    &bk_stutter_class,
    &bk_tape_loop_class,
    &bk_multiband_imager_class,
    &bk_pan_class,
    &bk_spectral_drift_class,
    &bk_stereo_spread_class,
    &bk_stereo_width_class,
    &bk_combine_class,
    &bk_env_ad_class,
    &bk_env_adsr_class,
    &bk_env_ahd_class,
    &bk_env_follower_class,
    &bk_gusts_class,
    &bk_lfo_class,
    &bk_lorenz_class,
    &bk_macro_class,
    &bk_mod_delay_class,
    &bk_mod_invert_class,
    &bk_noise_walk_class,
    &bk_pitch_sequencer_class,
    &bk_random_lfo_class,
    &bk_sample_hold_class,
    &bk_slew_class,
    &bk_step_sequencer_class,
    &bk_tides_class,
    &bk_channel_class,
    &bk_gain_class,
    &bk_level_meter_class,
    &bk_loudness_meter_class,
    &bk_trim_class,
};

#define K_NUM_UNITS ((int)(sizeof(k_units) / sizeof(k_units[0])))

int bk_unit_count(void) { return K_NUM_UNITS; }

const bk_unit_class *bk_unit_at(int index) {
    if (index < 0 || index >= K_NUM_UNITS) return NULL;
    return k_units[index];
}

const bk_unit_class *bk_unit_find(const char *id) {
    if (!id) return NULL;
    for (int i = 0; i < K_NUM_UNITS; i++)
        if (strcmp(k_units[i]->id, id) == 0) return k_units[i];
    return NULL;
}

int bk_param_find(const bk_unit_class *cls, const char *param_id) {
    if (!cls || !param_id) return -1;
    for (int i = 0; i < cls->num_params; i++)
        if (strcmp(cls->params[i].id, param_id) == 0) return i;
    return -1;
}

float bk_param_sanitize(const bk_param_info *info, float v) {
    if (v != v) v = info->def;  /* NaN → default */
    if (info->type != BK_PARAM_FLOAT) v = floorf(v + 0.5f);
    if (v < info->min) v = info->min;
    if (v > info->max) v = info->max;
    return v;
}

/* ── Ports ────────────────────────────────────────────────────────── */

static const bk_port_info k_audio_mono_in   = { "in",  "In",  "", "Audio input.", BK_PORT_AUDIO, -1.0f, 1.0f };
static const bk_port_info k_audio_mono_out  = { "out", "Out", "", "Audio output.", BK_PORT_AUDIO, -1.0f, 1.0f };
static const bk_port_info k_audio_in_lr[2]  = {
    { "in_left",  "In L", "", "Left audio input.",  BK_PORT_AUDIO, -1.0f, 1.0f },
    { "in_right", "In R", "", "Right audio input.", BK_PORT_AUDIO, -1.0f, 1.0f },
};
static const bk_port_info k_audio_out_lr[2] = {
    { "out_left",  "Out L", "", "Left audio output.",  BK_PORT_AUDIO, -1.0f, 1.0f },
    { "out_right", "Out R", "", "Right audio output.", BK_PORT_AUDIO, -1.0f, 1.0f },
};

const bk_port_info *bk_unit_input(const bk_unit_class *cls, int index) {
    if (!cls || index < 0 || index >= cls->num_inputs) return NULL;
    if (cls->inputs) return &cls->inputs[index];
    if (cls->num_inputs == 2 && index < 2) return &k_audio_in_lr[index];
    return &k_audio_mono_in;
}

const bk_port_info *bk_unit_output(const bk_unit_class *cls, int index) {
    if (!cls || index < 0 || index >= cls->num_outputs) return NULL;
    if (cls->outputs) return &cls->outputs[index];
    if (cls->num_outputs == 2 && index < 2) return &k_audio_out_lr[index];
    return &k_audio_mono_out;
}

/* ── Param scaling ────────────────────────────────────────────────── */

/* Log params whose range starts at 0 (e.g. a glide time) treat values
 * below max·1e-4 as the bottom of the scale. */
static double log_floor(const bk_param_info *info) {
    double lo = info->min;
    double floor_v = (double)info->max * 1e-4;
    return lo > floor_v ? lo : floor_v;
}

float bk_param_to_normalized(const bk_param_info *info, float value) {
    if (!info || !(info->max > info->min)) return 0.0f;
    value = bk_param_sanitize(info, value);
    double n;
    if (info->curve == BK_CURVE_LOG && info->max > 0.0f) {
        double lo = log_floor(info);
        if (value <= lo) return 0.0f;
        n = log((double)value / lo) / log((double)info->max / lo);
    } else {
        n = ((double)value - info->min) / ((double)info->max - info->min);
    }
    return (float)bk_clampd(n, 0.0, 1.0);
}

float bk_param_from_normalized(const bk_param_info *info, float normalized) {
    if (!info) return 0.0f;
    double n = bk_clampd(normalized != normalized ? 0.0 : normalized, 0.0, 1.0);
    double v;
    if (info->curve == BK_CURVE_LOG && info->max > 0.0f) {
        double lo = log_floor(info);
        if (n <= 0.0) return info->min;
        v = lo * pow((double)info->max / lo, n);
    } else {
        v = info->min + n * ((double)info->max - info->min);
    }
    return bk_param_sanitize(info, (float)v);
}

float bk_param_modulate(const bk_param_info *info, float base, float amount) {
    if (!info) return base;
    if (amount == 0.0f) return bk_param_sanitize(info, base);
    return bk_param_from_normalized(info, bk_param_to_normalized(info, base) + amount);
}

/* ── Heap helpers ─────────────────────────────────────────────────── */

/* A small header in front of the unit struct remembers the external
 * memory block so bk_unit_free can release both. */
typedef struct {
    void *memory;
    double align_pad;  /* keep the unit that follows 8+-byte aligned */
} bk_heap_header;

void *bk_unit_new(const bk_unit_class *cls, float sample_rate) {
    if (!cls) return NULL;
    size_t mem_size = cls->memory_size ? cls->memory_size(cls, sample_rate) : 0;
    bk_heap_header *h = (bk_heap_header *)calloc(1, sizeof(bk_heap_header) + cls->state_size);
    if (!h) return NULL;
    if (mem_size) {
        h->memory = calloc(1, mem_size);
        if (!h->memory) { free(h); return NULL; }
    }
    void *unit = (void *)(h + 1);
    if (cls->init(cls, unit, sample_rate, h->memory, mem_size) != BK_OK) {
        free(h->memory);
        free(h);
        return NULL;
    }
    return unit;
}

void bk_unit_free(void *unit) {
    if (!unit) return;
    bk_heap_header *h = (bk_heap_header *)unit - 1;
    free(h->memory);
    free(h);
}

/* ── Conversions ──────────────────────────────────────────────────── */

float bk_note_to_hz(float note) {
    return 440.0f * powf(2.0f, (note - 69.0f) / 12.0f);
}

float bk_beats_to_seconds(float beats, float bpm) {
    if (bpm <= 0.0f) return 0.0f;
    return beats * 60.0f / bpm;
}

float bk_db_to_gain(float db) { return powf(10.0f, db / 20.0f); }

float bk_gain_to_db(float gain) {
    if (gain <= 0.0f) return -INFINITY;
    return 20.0f * log10f(gain);
}

/* ── Events and transport ─────────────────────────────────────────── */

void bk_transport_advance(bk_transport *t, int frames, float sample_rate) {
    if (!t || !t->playing || frames <= 0 || !(sample_rate > 0.0f) || !(t->tempo > 0.0)) return;
    t->beat += (double)frames * t->tempo / 60.0 / (double)sample_rate;
}

void bk_unit_event(const bk_unit_class *cls, void *unit, const bk_event *e) {
    if (!cls || !unit || !e) return;
    if (cls->event) { cls->event(unit, e); return; }
    switch (e->type) {
    case BK_EVENT_NOTE_ON:
        if (cls->note_on) cls->note_on(unit, e->value, e->velocity);
        break;
    case BK_EVENT_NOTE_OFF:
        if (cls->note_off) cls->note_off(unit, e->value);
        break;
    case BK_EVENT_PARAM:
        if (e->param >= 0 && e->param < cls->num_params) cls->set_param(unit, e->param, e->value);
        break;
    default:
        break;
    }
}

static int clamp_frame(int32_t f, int frames) {
    if (f < 0) return 0;
    return f >= frames ? (frames > 0 ? frames - 1 : 0) : (int)f;
}

void bk_unit_process_events(const bk_unit_class *cls, void *unit,
                            const float *const *in, float *const *out, int frames,
                            const bk_event *events, int num_events,
                            const bk_transport *transport) {
    if (!cls || !unit) return;
    if (transport && cls->transport) cls->transport(unit, transport);
    if (!events) num_events = 0;
    if (num_events <= 0 || frames <= 0 ||
        cls->num_inputs > BK_MAX_SPLIT_PORTS || cls->num_outputs > BK_MAX_SPLIT_PORTS) {
        for (int e = 0; e < num_events; e++) bk_unit_event(cls, unit, &events[e]);
        if (frames > 0) cls->process(unit, in, out, frames);
        return;
    }
    const float *ip[BK_MAX_SPLIT_PORTS];
    float *op[BK_MAX_SPLIT_PORTS];
    int pos = 0, e = 0;
    while (pos < frames) {
        while (e < num_events && clamp_frame(events[e].frame, frames) <= pos)
            bk_unit_event(cls, unit, &events[e++]);
        int end = e < num_events ? clamp_frame(events[e].frame, frames) : frames;
        for (int c = 0; c < cls->num_inputs; c++) ip[c] = in ? in[c] + pos : NULL;
        for (int c = 0; c < cls->num_outputs; c++) op[c] = out[c] + pos;
        cls->process(unit, in ? (const float *const *)ip : NULL, op, end - pos);
        pos = end;
    }
}

int bk_unit_main_inputs(const bk_unit_class *cls) {
    if (!cls) return 0;
    for (int i = 0; i < cls->num_inputs; i++) {
        const bk_port_info *p = bk_unit_input(cls, i);
        if (p && p->kind == BK_PORT_KEY) return i;
    }
    return cls->num_inputs;
}
