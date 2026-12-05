#pragma once
#include "veriobjc_runtime.h"

#ifdef __cplusplus
extern "C" {
#endif

// ---------------------------------------------------------------------------
// <vstd/pad.h> — Mechanical Cache-Line Isolation & False-Sharing Discipline
//                (Task 7e.2; Savine Ch. 3.5 parallel partitioned state)
// Layer: vstd (depends on: rt ONLY — 100% freestanding, zero OS/libc headers)
// ---------------------------------------------------------------------------

#ifndef VERIOBJC_CACHELINE_BYTES
#define VERIOBJC_CACHELINE_BYTES 64u
#endif

#ifdef __cplusplus
#define VPAD_STATIC_ASSERT(cond, msg) static_assert((cond), msg)
#else
#define VPAD_STATIC_ASSERT(cond, msg) _Static_assert((cond), msg)
#endif

VPAD_STATIC_ASSERT((VERIOBJC_CACHELINE_BYTES >= 16u) &&
                       ((VERIOBJC_CACHELINE_BYTES & (VERIOBJC_CACHELINE_BYTES - 1u)) == 0u),
                   "VERIOBJC_CACHELINE_BYTES must be a power of two >= 16");

#define valign_cacheline __attribute__((aligned(VERIOBJC_CACHELINE_BYTES)))
#define veriobjc_partitioned __attribute__((annotate("objc_partitioned"), aligned(VERIOBJC_CACHELINE_BYTES)))

#define vcacheline_slot_def(Name, InnerType) \
    typedef struct valign_cacheline Name { \
        InnerType value; \
    } Name; \
    VPAD_STATIC_ASSERT((sizeof(Name) % VERIOBJC_CACHELINE_BYTES) == 0u, \
                       "vcacheline_slot_def size must be a multiple of VERIOBJC_CACHELINE_BYTES"); \
    VPAD_STATIC_ASSERT(__alignof__(Name) >= VERIOBJC_CACHELINE_BYTES, \
                       "vcacheline_slot_def alignment must be >= VERIOBJC_CACHELINE_BYTES")

static inline bool vpad_is_cacheline_aligned(const void *ptr) {
    if (!ptr) {
        return false;
    }
    return (((uintptr_t)ptr) & ((uintptr_t)VERIOBJC_CACHELINE_BYTES - 1u)) == 0u;
}

static inline bool vpad_cacheline_stride_ok(size_t elem_size, size_t elem_align) {
    if (elem_size == 0u || elem_align < (size_t)VERIOBJC_CACHELINE_BYTES) {
        return false;
    }
    return (elem_size & ((size_t)VERIOBJC_CACHELINE_BYTES - 1u)) == 0u;
}

#ifdef __cplusplus
}
#endif
