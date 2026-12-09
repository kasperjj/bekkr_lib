/*
 * bk_markov — see include/bekkr/markov.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Constrained walks: reach[k] is the set (a bit mask) of states that can
 * get to `end` in exactly k moves; each step chooses among moves into
 * reach[steps left].
 */
#include <string.h>

#include "dsp_rng.h"
#include "bekkr/markov.h"

/* Seeds that differ by one give unrelated streams. */
static uint32_t scramble(uint32_t s) {
    s ^= s >> 16; s *= 0x7FEB352Du; s ^= s >> 15; s *= 0x846CA68Bu; s ^= s >> 16;
    return s ? s : 0x9E3779B9u;
}

bk_status bk_markov_init(bk_markov *m, int n) {
    if (!m || n < 1 || n > BK_MARKOV_MAX_STATES) return BK_ERR_ARGUMENT;
    memset(m, 0, sizeof(*m));
    m->n = n;
    return BK_OK;
}

static int valid(const bk_markov *m, int s) { return m && s >= 0 && s < m->n; }

void bk_markov_set(bk_markov *m, int from, int to, float weight) {
    if (!valid(m, from) || !valid(m, to) || !(weight >= 0.0f) || weight > 1e30f) return;
    m->w[from][to] = weight;
}

void bk_markov_learn(bk_markov *m, const int *states, int len, float amount) {
    if (!m || !states || !(amount > 0.0f)) return;
    for (int i = 1; i < len; i++)
        if (valid(m, states[i - 1]) && valid(m, states[i])) m->w[states[i - 1]][states[i]] += amount;
}

void bk_markov_harmony(bk_markov *m) {
    /* often 3, sometimes 1.5, less often 0.5 */
    static const float t[7][7] = {
        /*  I     ii    iii   IV    V     vi    vii */
        { 0.0f, 0.5f, 0.5f, 3.0f, 3.0f, 1.5f, 0.0f },   /* I   */
        { 0.5f, 0.0f, 0.5f, 0.0f, 3.0f, 1.5f, 0.5f },   /* ii  */
        { 0.0f, 0.5f, 0.0f, 1.5f, 0.5f, 3.0f, 0.0f },   /* iii */
        { 1.5f, 1.5f, 0.5f, 0.0f, 3.0f, 0.5f, 0.5f },   /* IV  */
        { 3.0f, 0.5f, 0.5f, 1.5f, 0.0f, 1.5f, 0.0f },   /* V   */
        { 0.5f, 3.0f, 1.5f, 1.5f, 3.0f, 0.0f, 0.0f },   /* vi  */
        { 3.0f, 0.0f, 1.5f, 0.0f, 0.0f, 0.5f, 0.0f },   /* vii */
    };
    bk_markov_init(m, 7);
    for (int i = 0; i < 7; i++)
        for (int j = 0; j < 7; j++) m->w[i][j] = t[i][j];
}

/* By weight among moves from `from` into `allowed`. */
static int choose(const bk_markov *m, int from, uint32_t allowed, uint32_t *rng) {
    double total = 0.0;
    for (int j = 0; j < m->n; j++)
        if ((allowed >> j) & 1u) total += m->w[from][j];
    if (!(total > 0.0)) return -1;
    if (*rng == 0) *rng = scramble(0);
    double x = dsp_rng_unit(rng) * total;
    int last = -1;
    for (int j = 0; j < m->n; j++) {
        if (!((allowed >> j) & 1u) || !(m->w[from][j] > 0.0f)) continue;
        last = j;
        x -= m->w[from][j];
        if (x < 0.0) return j;
    }
    return last;   /* rounding */
}

static uint32_t all_states(const bk_markov *m) {
    return m->n >= 32 ? 0xFFFFFFFFu : (1u << m->n) - 1u;
}

int bk_markov_next(const bk_markov *m, int from, uint32_t *rng) {
    if (!valid(m, from) || !rng) return -1;
    return choose(m, from, all_states(m), rng);
}

int bk_markov_walk(const bk_markov *m, int start, int len, int end, int *out, uint32_t seed) {
    if (!valid(m, start) || !out || len < 1 || len > BK_MARKOV_MAX_WALK || (end >= 0 && !valid(m, end)))
        return 0;
    uint32_t rng = scramble(seed);
    if (end < 0) {
        out[0] = start;
        for (int i = 1; i < len; i++)
            if ((out[i] = choose(m, out[i - 1], all_states(m), &rng)) < 0) return 0;
        return len;
    }
    /* reach[k]: states that get to `end` in exactly k moves */
    uint32_t reach[BK_MARKOV_MAX_WALK];
    reach[0] = 1u << end;
    for (int k = 1; k < len; k++) {
        uint32_t r = 0;
        for (int s = 0; s < m->n; s++)
            for (int t = 0; t < m->n; t++)
                if (((reach[k - 1] >> t) & 1u) && m->w[s][t] > 0.0f) { r |= 1u << s; break; }
        reach[k] = r;
    }
    if (!((reach[len - 1] >> start) & 1u)) return 0;
    out[0] = start;
    for (int i = 1; i < len; i++)
        if ((out[i] = choose(m, out[i - 1], reach[len - 1 - i], &rng)) < 0) return 0;
    return len;
}
