/*
 * Shared test helpers. Every test file includes this.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * A batch test file defines `void test_<batch>(void)` and can be run on
 * its own by compiling it with -DBK_TEST_STANDALONE=test_<batch> together
 * with tests/generic.c and every file in src/, e.g.
 *
 *   cc -std=c99 -Iinclude -Isrc -DBK_TEST_STANDALONE=test_filters \
 *      src/[all .c files] tests/generic.c tests/test_filters.c -lm
 */
#ifndef BEKKR_TEST_H
#define BEKKR_TEST_H

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bekkr/bekkr.h"

extern int g_failures;
extern int g_checks;

#define CHECK(cond, ...)                                              \
    do {                                                              \
        g_checks++;                                                   \
        if (!(cond)) {                                                \
            g_failures++;                                             \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);               \
            printf(__VA_ARGS__);                                      \
            printf("\n");                                             \
        }                                                             \
    } while (0)

/* Deterministic white noise in [-1, 1]. */
float bk_test_noise(void);

/* Generic contract checks for one unit class at several sample rates:
 * metadata consistency, defaults, clamping, stability at param corners,
 * silence after reset, memory error handling, note input. Every new
 * unit must pass this. */
void bk_test_unit_class(const bk_unit_class *cls);

#ifdef BK_TEST_STANDALONE
void BK_TEST_STANDALONE(void);
int g_failures = 0;
int g_checks = 0;
int main(void) {
    BK_TEST_STANDALONE();
    printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
#endif

#endif /* BEKKR_TEST_H */
