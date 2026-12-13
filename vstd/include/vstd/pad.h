#pragma once
#include "veriobjc_runtime.h"

#ifdef __cplusplus
extern "C" {
#endif

// ---------------------------------------------------------------------------
// @vstd-header: <vstd/pad.h>
// @vstd-purpose: 64-byte cache-line alignment and false-sharing isolation primitives (`vcacheline_slot_def`, `veriobjc_partitioned`) checked by `VOBJC-MEM-030`.
// @vstd-tier: Stable
// @vstd-errors: Tier 1 (total predicates): `vpad_is_cacheline_aligned` and `vpad_cacheline_stride_ok` are total functions returning `bool`.
// @vstd-example-begin
// #include <veriobjc_runtime.h>
// #include <vstd/pad.h>
//
// vcacheline_slot_def(WorkerHitsSlot, uint64_t);
//
// struct veriobjc_partitioned WorkerCounterBank4 {
//     WorkerHitsSlot lanes[4];
// };
//
// static bool bank_lane_aligned(const struct WorkerCounterBank4 *bank) {
//     return vpad_is_cacheline_aligned(&bank->lanes[0]);
// }
// @vstd-example-end
// ---------------------------------------------------------------------------

#ifndef VERIOBJC_CACHELINE_BYTES
/// Hardware cache-line size in bytes (`64` by default; must be a power of two `>= 16`).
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

/// Aligns a field or struct declaration to `VERIOBJC_CACHELINE_BYTES` (64 bytes).
#define valign_cacheline __attribute__((aligned(VERIOBJC_CACHELINE_BYTES)))
/// Marks a cross-worker struct for compile-time false-sharing inspection (`VOBJC-MEM-030`, alias for `veriObjC(partitioned)`).
#define veriobjc_partitioned veriObjC(partitioned)

/// Wraps `InnerType` in a 64-byte-aligned, 64-byte-strided slot struct `.value` preventing cross-core false sharing.
#define vcacheline_slot_def(Name, InnerType) \
    typedef struct valign_cacheline Name { \
        InnerType value; \
    } Name; \
    VPAD_STATIC_ASSERT((sizeof(Name) % VERIOBJC_CACHELINE_BYTES) == 0u, \
                       "vcacheline_slot_def size must be a multiple of VERIOBJC_CACHELINE_BYTES"); \
    VPAD_STATIC_ASSERT(__alignof__(Name) >= VERIOBJC_CACHELINE_BYTES, \
                       "vcacheline_slot_def alignment must be >= VERIOBJC_CACHELINE_BYTES")

/// Returns `true` when `ptr` is non-`NULL` and aligned to `VERIOBJC_CACHELINE_BYTES`.
static inline bool vpad_is_cacheline_aligned(const void *ptr) {
    if (!ptr) {
        return false;
    }
    return (((uintptr_t)ptr) & ((uintptr_t)VERIOBJC_CACHELINE_BYTES - 1u)) == 0u;
}

/// Returns `true` when `elem_size` is a non-zero multiple of `VERIOBJC_CACHELINE_BYTES` and `elem_align >= VERIOBJC_CACHELINE_BYTES`.
static inline bool vpad_cacheline_stride_ok(size_t elem_size, size_t elem_align) {
    if (elem_size == 0u || elem_align < (size_t)VERIOBJC_CACHELINE_BYTES) {
        return false;
    }
    return (elem_size & ((size_t)VERIOBJC_CACHELINE_BYTES - 1u)) == 0u;
}

#ifdef __cplusplus
}
#endif
