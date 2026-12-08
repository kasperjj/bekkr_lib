/*
 * Shared pieces of the meters: the cross-thread fence. Internal.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#ifndef BEKKR_METER_COMMON_H
#define BEKKR_METER_COMMON_H

#if defined(__GNUC__) || defined(__clang__)
#define METER_FENCE() __atomic_thread_fence(__ATOMIC_SEQ_CST)
#elif defined(_MSC_VER)
#include <intrin.h>
#define METER_FENCE() _ReadWriteBarrier()   /* x86/x64: stores are ordered */
#else
#define METER_FENCE() ((void)0)
#endif

#endif /* BEKKR_METER_COMMON_H */
