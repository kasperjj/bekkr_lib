/*
 * bk_markov — weighted choices from one state to the next, for chord
 * progressions, melodies, drum fills, or anything else that moves
 * through a small set of states.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * A first-order chain over up to 32 states (what the states mean is up
 * to you: scale degrees, chords, patterns): from each state, the next
 * is chosen with probability proportional to its weight. Set weights by
 * hand, learn them from examples, or start from bk_markov_harmony, the
 * usual root progressions of tonal harmony.
 *
 * Walks can be told where to end: a progression that must land on the
 * dominant at the end of a phrase (a half cadence) and on the tonic at
 * the end of the piece. Only paths that can get there are taken, still
 * by the weights.
 *
 * Example: eight bars of chords that end on V, then I.
 *   bk_markov m;
 *   bk_markov_harmony(&m);
 *   int bars[8];
 *   bk_markov_walk(&m, 0, 8, 4, bars, seed);   // I ... V
 *   bk_seq_progression(s, key, BK_SCALE_MAJOR, bars, 8, 3, 3, BK_VOICING_CLOSE, 1, &place);
 *
 * Plain C99 and allocation-free; usable on any thread.
 */
#ifndef BEKKR_MARKOV_H
#define BEKKR_MARKOV_H

#include <stdint.h>

#include "bekkr/core.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BK_MARKOV_MAX_STATES 32
#define BK_MARKOV_MAX_WALK   1024

typedef struct bk_markov {
    int   n;                                                /* states 0 .. n-1 */
    float w[BK_MARKOV_MAX_STATES][BK_MARKOV_MAX_STATES];    /* w[from][to] >= 0 */
} bk_markov;

/* n states (1 .. 32), no transitions yet. */
bk_status bk_markov_init(bk_markov *m, int n);
/* The weight of moving from `from` to `to` (>= 0; 0 never). */
void bk_markov_set(bk_markov *m, int from, int to, float weight);
/* Adds `amount` to the weight of every move in states[0 .. len), so a
 * chain can learn from example progressions or melodies. */
void bk_markov_learn(bk_markov *m, const int *states, int len, float amount);
/* The usual root progressions of tonal harmony, over the seven diatonic
 * degrees (0 = I .. 6 = vii): I goes to IV or V, ii to V, iii to vi, IV
 * to V, V to I, vi to ii or V, vii to I most often, with other moves
 * rarer. After W. Piston, Harmony (1941), the table of usual root
 * progressions. */
void bk_markov_harmony(bk_markov *m);

/* The next state from `from`, chosen by weight; `rng` is the walk's
 * state (any value to start; it is updated). -1 if `from` leads nowhere. */
int bk_markov_next(const bk_markov *m, int from, uint32_t *rng);
/* A walk of `len` states (1 .. BK_MARKOV_MAX_WALK) into out: out[0] =
 * start, each next chosen by weight. With end >= 0 the walk ends on
 * `end`, choosing only among moves that can still get there in the
 * steps left. Returns len, or 0 if no walk of that length exists (or
 * the walk runs into a state that leads nowhere). */
int bk_markov_walk(const bk_markov *m, int start, int len, int end, int *out, uint32_t seed);

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_MARKOV_H */
