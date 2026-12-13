#pragma once
#include "veriobjc_runtime.h"

#ifdef __cplusplus
extern "C" {
#endif

// ---------------------------------------------------------------------------
// @vstd-header: <vstd/strong.h>
// @vstd-purpose: Zero-cost nominal single-field newtype wrappers (`vstrong_def` in `rt/` + `vstrong_make`/`vstrong_eq`/`vstrong_lt`) preventing accidental unit/ID mixing (`VOBJC-MEM-026`).
// @vstd-tier: Stable
// @vstd-errors: Tier 1 (total value operations): construction, unwrap, and same-type comparisons are total zero-overhead value expressions.
// @vstd-example-begin
// #include <veriobjc_runtime.h>
// #include <vstd/strong.h>
//
// vstrong_def(OrderId, uint64_t);
//
// veriObjC(pure)
// static bool order_precedes(uint64_t a_raw, uint64_t b_raw) {
//     OrderId a = vstrong_make(OrderId, a_raw);
//     OrderId b = vstrong_make(OrderId, b_raw);
//     return vstrong_lt(a, b) && !vstrong_eq(a, b);
// }
// @vstd-example-end
// ---------------------------------------------------------------------------

/// Wraps scalar `val` in nominal strong type `StrongType` (`{ .raw = val }`).
#define vstrong_make(StrongType, val) \
    ((StrongType){ .raw = (val) })

/// Extracts the underlying `.raw` scalar from nominal wrapper `strong_val`.
#define vstrong_unwrap(strong_val) \
    ((strong_val).raw)

static inline bool __vstrong_cmp_id(bool cmp_val) {
    return cmp_val;
}

/// Compares two lvalues `a` and `b` of the same nominal `StrongType` for equality (rejecting cross-type mixing at compile time).
#define vstrong_eq(a, b) \
    ((void)(&(a) == &(b)), __vstrong_cmp_id((a).raw == (b).raw))

/// Compares two lvalues `a` and `b` of the same nominal `StrongType` with `<` (rejecting cross-type mixing at compile time).
#define vstrong_lt(a, b) \
    ((void)(&(a) == &(b)), __vstrong_cmp_id((a).raw < (b).raw))

#ifdef __cplusplus
}
#endif
