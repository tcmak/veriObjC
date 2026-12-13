#pragma once
#include "veriobjc_runtime.h"

#ifdef __cplusplus
extern "C" {
#endif

// ---------------------------------------------------------------------------
// @vstd-header: <vstd/contracts.h>
// @vstd-purpose: Pure side-effect-free contract predicate helpers (`veriObjC(pure)`) accompanying Z3-verified `veriObjC(pre("..."), post("..."))` obligations.
// @vstd-tier: Stable
// @vstd-errors: Tier 1 (total pure predicates): every `vcontract_*` helper is a total `veriObjC(pure)` function returning `bool`.
// @vstd-example-begin
// #include <veriobjc_runtime.h>
// #include <vstd/contracts.h>
//
// veriObjC(pure, pre("x >= 0 && x <= 100"), post("result >= 1 && result <= 101"))
// static int32_t checked_increment(int32_t x) {
//     if (!vcontract_in_range_i64(x, 0, 100)) {
//         return 1;
//     }
//     return x + 1;
// }
// @vstd-example-end
// ---------------------------------------------------------------------------

/// Returns `true` when `val` lies within the inclusive signed interval `[lo_incl, hi_incl]`.
veriObjC(pure)
static inline bool vcontract_in_range_i64(int64_t val, int64_t lo_incl, int64_t hi_incl) {
    return (val >= lo_incl) && (val <= hi_incl);
}

/// Returns `true` when `ptr` is non-`NULL`.
veriObjC(pure)
static inline bool vcontract_non_null(const void *ptr) {
    return ptr != NULL;
}

/// Returns `true` when `n` is a non-zero power of two.
veriObjC(pure)
static inline bool vcontract_is_pow2_u64(uint64_t n) {
    return (n != 0ULL) && ((n & (n - 1ULL)) == 0ULL);
}

/// Returns `true` when `ptr` is non-`NULL` and aligned to power-of-two byte boundary `align_pow2`.
veriObjC(pure)
static inline bool vcontract_aligned_ptr(const void *ptr, size_t align_pow2) {
    if (!ptr) {
        return false;
    }
    return (((uintptr_t)ptr) & (align_pow2 - 1u)) == 0u;
}

/// Evaluates logical implication (`antecedent => consequent`).
veriObjC(pure)
static inline bool vcontract_implies(bool antecedent, bool consequent) {
    return (!antecedent) || consequent;
}

/// Returns `true` when `actual == expected` for 64-bit signed contract assertions.
veriObjC(pure)
static inline bool vcontract_ensures_eq_i64(int64_t actual, int64_t expected) {
    return actual == expected;
}

#ifdef __cplusplus
}
#endif
