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
    &bk_formant_osc_class,
    &bk_noise_class,
    &bk_osc_class,
    &bk_phase_distortion_class,
    &bk_pulse_osc_class,
    &bk_sub_osc_class,
    &bk_saw_stack_class,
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
    &bk_spectral_drift_class,
    &bk_stereo_spread_class,
    &bk_stereo_width_class,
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

/* ── Heap helpers ─────────────────────────────────────────────────── */

/* A small header in front of the unit struct remembers the external
 * memory block so bk_unit_free can release both. */
typedef struct {
    void *memory;
    double align_pad;  /* keep the unit that follows 8+-byte aligned */
} bk_heap_header;

void *bk_unit_new(const bk_unit_class *cls, float sample_rate) {
    if (!cls) return NULL;
    size_t mem_size = cls->memory_size ? cls->memory_size(sample_rate) : 0;
    bk_heap_header *h = (bk_heap_header *)calloc(1, sizeof(bk_heap_header) + cls->state_size);
    if (!h) return NULL;
    if (mem_size) {
        h->memory = calloc(1, mem_size);
        if (!h->memory) { free(h); return NULL; }
    }
    void *unit = (void *)(h + 1);
    if (cls->init(unit, sample_rate, h->memory, mem_size) != BK_OK) {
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
