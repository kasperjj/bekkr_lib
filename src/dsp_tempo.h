/*
 * Private: tempo helpers for tempo-locked units. Not installed.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 *   DSP_NUM_DIVISIONS     number of beat divisions
 *   DSP_DIVISION_LABELS   initializer for an enum param's choice labels
 *   dsp_division_beats    division index → length in beats
 */
#ifndef BEKKR_DSP_TEMPO_H
#define BEKKR_DSP_TEMPO_H

/* Beat divisions, longest first (dotted ".", triplet "T"). Index →
 * length in beats (quarter notes). */
#define DSP_NUM_DIVISIONS 10
#define DSP_DIVISION_LABELS \
    { "1/1", "1/2.", "1/2", "1/4.", "1/4T", "1/4", "1/8.", "1/8T", "1/8", "1/16" }

static inline double dsp_division_beats(int index) {
    /* In twelfths of a beat, so triplets stay exact. */
    static const double twelfths[DSP_NUM_DIVISIONS] = {
        48.0, 36.0, 24.0, 18.0, 16.0, 12.0, 9.0, 8.0, 6.0, 3.0
    };
    if (index < 0) index = 0;
    if (index >= DSP_NUM_DIVISIONS) index = DSP_NUM_DIVISIONS - 1;
    return twelfths[index] / 12.0;
}

#endif /* BEKKR_DSP_TEMPO_H */
