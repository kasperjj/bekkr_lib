/*
 * Shared atomics for the cross-thread pieces (sequence handover, the
 * engine's command queue). Internal.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * GCC / Clang builtins, or MSVC intrinsics; without either, plain
 * accesses (single-threaded use only).
 */
#ifndef BEKKR_ATOMIC_COMMON_H
#define BEKKR_ATOMIC_COMMON_H

#include <stddef.h>

#if defined(__GNUC__) || defined(__clang__)
#define BK_XCHG_PTR(p, v)       __atomic_exchange_n((p), (v), __ATOMIC_ACQ_REL)
#define BK_LOAD_INT(p)          __atomic_load_n((p), __ATOMIC_ACQUIRE)
#define BK_STORE_INT(p, v)      __atomic_store_n((p), (v), __ATOMIC_RELEASE)
#define BK_LOAD_SIZE(p)         __atomic_load_n((p), __ATOMIC_ACQUIRE)
#define BK_STORE_SIZE(p, v)     __atomic_store_n((p), (v), __ATOMIC_RELEASE)
/* Compare-and-swap: if *p == *expected, *p = desired and nonzero;
 * else *expected = *p and zero. */
#define BK_CAS_SIZE(p, expected, desired) \
    __atomic_compare_exchange_n((p), (expected), (desired), 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)
#define BK_FENCE()              __atomic_thread_fence(__ATOMIC_SEQ_CST)
#define BK_ADD_INT(p, v)        ((void)__atomic_fetch_add((p), (v), __ATOMIC_RELAXED))
#elif defined(_MSC_VER)
#include <intrin.h>
#define BK_XCHG_PTR(p, v)       _InterlockedExchangePointer((void *volatile *)(p), (v))
static __inline int bk_load_int_(volatile int *p) { int v = *p; _ReadWriteBarrier(); return v; }
static __inline size_t bk_load_size_(volatile size_t *p) { size_t v = *p; _ReadWriteBarrier(); return v; }
#define BK_LOAD_INT(p)          bk_load_int_(p)
#define BK_STORE_INT(p, v)      do { _ReadWriteBarrier(); *(p) = (v); } while (0)
#define BK_LOAD_SIZE(p)         bk_load_size_(p)
#define BK_STORE_SIZE(p, v)     do { _ReadWriteBarrier(); *(p) = (v); } while (0)
static __inline int bk_cas_size_(volatile size_t *p, size_t *expected, size_t desired) {
#if defined(_WIN64)
    size_t old = (size_t)_InterlockedCompareExchange64((volatile __int64 *)p, (__int64)desired, (__int64)*expected);
#else
    size_t old = (size_t)_InterlockedCompareExchange((volatile long *)p, (long)desired, (long)*expected);
#endif
    if (old == *expected) return 1;
    *expected = old;
    return 0;
}
#define BK_CAS_SIZE(p, expected, desired) bk_cas_size_((p), (expected), (desired))
#define BK_FENCE()              _ReadWriteBarrier()   /* x86/x64: stores are ordered */
#define BK_ADD_INT(p, v)        ((void)_InterlockedExchangeAdd((volatile long *)(p), (long)(v)))
#else
static void *bk_xchg_ptr_(void **p, void *v) { void *o = *p; *p = v; return o; }
static int bk_cas_size_(size_t *p, size_t *expected, size_t desired) {
    if (*p == *expected) { *p = desired; return 1; }
    *expected = *p;
    return 0;
}
#define BK_XCHG_PTR(p, v)       bk_xchg_ptr_((void **)(p), (v))
#define BK_LOAD_INT(p)          (*(p))
#define BK_STORE_INT(p, v)      (*(p) = (v))
#define BK_LOAD_SIZE(p)         (*(p))
#define BK_STORE_SIZE(p, v)     (*(p) = (v))
#define BK_CAS_SIZE(p, expected, desired) bk_cas_size_((p), (expected), (desired))
#define BK_FENCE()              ((void)0)
#define BK_ADD_INT(p, v)        ((void)(*(p) += (v)))
#endif

#endif /* BEKKR_ATOMIC_COMMON_H */
