/*
 * Private: circular delay-line operations. Not installed.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Lines are bk_delay_line (declared in bekkr/core.h so unit structs can
 * embed them) over host memory carved with bk_arena. `pos` is the next
 * write position, so buf[pos] holds the sample written `len` steps ago.
 *
 *   dsp_line_init     attach a buffer and clear it
 *   dsp_line_clear    zero the buffer, rewind
 *   dsp_line_front    oldest sample: the output of a full-length delay
 *   dsp_line_push     write a sample and advance
 *   dsp_line_delay    full-length delay: front, then push
 *   dsp_line_tap      integer read `back` samples behind the write head
 *   dsp_line_read     linearly interpolated read at a fractional delay
 *   dsp_line_ap       Schroeder allpass over the full length
 *   dsp_line_ap_mod   allpass at a modulated, interpolated delay
 *   dsp_ring_lerp     linear read at an absolute fractional ring position
 *
 * bk_ring_hermite (internal.h) is the cubic counterpart for pitch-shifted
 * reads. Schroeder allpass: M. R. Schroeder, "Natural Sounding
 * Artificial Reverberation", J. Audio Eng. Soc. 10(3), 1962.
 */
#ifndef BEKKR_DSP_DELAY_H
#define BEKKR_DSP_DELAY_H

#include <string.h>

#include "internal.h"

static inline void dsp_line_clear(bk_delay_line *ln) {
    memset(ln->buf, 0, (size_t)ln->len * sizeof(float));
    ln->pos = 0;
}

static inline void dsp_line_init(bk_delay_line *ln, float *buf, int len) {
    ln->buf = buf;
    ln->len = len;
    dsp_line_clear(ln);
}

static inline double dsp_line_front(const bk_delay_line *ln) {
    return (double)ln->buf[ln->pos];
}

static inline void dsp_line_push(bk_delay_line *ln, double x) {
    ln->buf[ln->pos] = (float)x;
    if (++ln->pos >= ln->len) ln->pos = 0;
}

static inline double dsp_line_delay(bk_delay_line *ln, double in) {
    double out = dsp_line_front(ln);
    dsp_line_push(ln, in);
    return out;
}

/* Value written `back` samples before the next write (1 <= back <= len). */
static inline double dsp_line_tap(const bk_delay_line *ln, int back) {
    int i = ln->pos - back;
    while (i < 0) i += ln->len;
    return (double)ln->buf[i];
}

/* Linear read from a ring of `len` at position `pos` (0 <= pos < len). */
static inline double dsp_ring_lerp(const float *buf, int len, double pos) {
    int i0 = (int)pos;
    int i1 = i0 + 1; if (i1 >= len) i1 = 0;
    double f = pos - (double)i0;
    return (1.0 - f) * (double)buf[i0] + f * (double)buf[i1];
}

/* Linearly interpolated read `delay` samples behind the write head
 * (0 < delay <= len). */
static inline double dsp_line_read(const bk_delay_line *ln, double delay) {
    double r = (double)ln->pos - delay;
    while (r < 0.0) r += (double)ln->len;
    while (r >= (double)ln->len) r -= (double)ln->len;
    return dsp_ring_lerp(ln->buf, ln->len, r);
}

/* Schroeder allpass whose delay is the full line length. */
static inline double dsp_line_ap(bk_delay_line *ln, double in, double g) {
    double v = dsp_line_front(ln);
    double w = in + g * v;
    dsp_line_push(ln, w);
    return -g * w + v;
}

/* Allpass reading `delay` samples behind the write head, linearly
 * interpolated, so the delay can be modulated. */
static inline double dsp_line_ap_mod(bk_delay_line *ln, double in, double g, double delay) {
    double v = dsp_line_read(ln, delay);
    double w = in + g * v;
    dsp_line_push(ln, w);
    return -g * w + v;
}

#endif /* BEKKR_DSP_DELAY_H */
