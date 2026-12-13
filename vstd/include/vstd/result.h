#pragma once
#include "veriobjc_runtime.h"

#ifdef __cplusplus
extern "C" {
#endif

// ---------------------------------------------------------------------------
// @vstd-header: <vstd/result.h>
// @vstd-purpose: Flat value error unions (`vresult_def`) with CFG-enforced `.is_ok` branch dominance before `.value` reads (`VOBJC-MEM-014`).
// @vstd-tier: Stable
// @vstd-errors: Tier 2 (typed error-union carrier): carries `{ bool is_ok; ValueType value; ErrType err; }` by value without exceptions (`VOBJC-DYN-014`).
// @vstd-example-begin
// #include <veriobjc_runtime.h>
// #include <vstd/result.h>
//
// vresult_def(QtyParseRes, uint32_t, uint32_t);
//
// veriObjC(pure)
// static uint32_t parse_nonzero_qty(uint32_t raw) {
//     QtyParseRes r = (raw > 0u) ? vresult_ok(QtyParseRes, raw) : vresult_err(QtyParseRes, 1u);
//     if (!vresult_is_ok(r)) {
//         return 0u;
//     }
//     return vresult_unwrap_checked(r);
// }
// @vstd-example-end
// ---------------------------------------------------------------------------

/// Attribute tag marking a custom struct with VeriObjC's CFG `.is_ok` dominance contract (`VOBJC-MEM-014`).
#define veriobjc_vresult __attribute__((annotate("objc_vresult"), annotate("objc_flat")))

/// Defines a flat typed result union `ResultName` with fields `.is_ok`, `.value` (`ValueType`), and `.err` (`ErrType`).
#define vresult_def(ResultName, ValueType, ErrType) \
    typedef struct veriobjc_vresult { \
        bool      is_ok; \
        ValueType value; \
        ErrType   err; \
    } ResultName

/// Constructs a successful `ResultName` value (`is_ok = true`, `.value = val`).
#define vresult_ok(ResultName, val) \
    ((ResultName){ .is_ok = true, .value = (val), .err = 0 })

/// Constructs a failed `ResultName` value (`is_ok = false`, `.err = err_val`).
#define vresult_err(ResultName, err_val) \
    ((ResultName){ .is_ok = false, .value = 0, .err = (err_val) })

static inline bool __vresult_check_ok(bool is_ok) {
    return is_ok;
}

/// Tests `res_val.is_ok` in a branch condition recognized by `VOBJC-MEM-014`'s CFG dominance pass.
#define vresult_is_ok(res_val) \
    __vresult_check_ok((res_val).is_ok)

/// Reads `res_val.value` inside a branch dominated by `vresult_is_ok(res_val)` (`VOBJC-MEM-014`).
#define vresult_unwrap_checked(res_val) \
    ((res_val).value)

/// Returns `res_val.value` when `res_val.is_ok` holds, or `fallback_val` otherwise.
#define vresult_unwrap_or(res_val, fallback_val) \
    (__vresult_check_ok((res_val).is_ok) ? (res_val).value : (fallback_val))

/// Returns `res_val.err` when `!res_val.is_ok`, or `fallback_err` when `res_val.is_ok` holds.
#define vresult_unwrap_err_or(res_val, fallback_err) \
    (!__vresult_check_ok((res_val).is_ok) ? (res_val).err : (fallback_err))

#ifdef __cplusplus
}
#endif
