#pragma once
#include "veriobjc_runtime.h"

#ifdef __cplusplus
extern "C" {
#endif

// ---------------------------------------------------------------------------
// @vstd-header: <vstd/simd.h>
// @vstd-purpose: Portable 4-lane `int32_t` SIMD vector operations (`vsimd_i32x4`) replacing banned vendor intrinsics in `@nolatency` code (`VOBJC-MEM-023`).
// @vstd-tier: Stable
// @vstd-errors: Tier 1 (total value operations): all `vsimd_*` operations are total (`vsimd_load_i32x4(NULL)` returns a zero vector; `vsimd_store_i32x4(NULL, ...)` is a safe no-op).
// @vstd-example-begin
// #include <veriobjc_runtime.h>
// #include <vstd/simd.h>
//
// veriObjC(nolatency)
// static int32_t sum_clamped_quad(const int32_t a[4], const int32_t b[4]) {
//     vsimd_i32x4 va = vsimd_load_i32x4(a);
//     vsimd_i32x4 vb = vsimd_load_i32x4(b);
//     return vsimd_reduce_add_i32x4(vsimd_add_i32x4(va, vb));
// }
// @vstd-example-end
// ---------------------------------------------------------------------------

/// 16-byte-aligned flat 4-lane 32-bit signed integer SIMD vector value.
typedef struct veriObjC(aligned(16), flat) {
    int32_t lanes[4];
} vsimd_i32x4;

/// Loads 4 contiguous `int32_t` values from `src4` (or returns `{0, 0, 0, 0}` if `src4` is `NULL`).
static inline vsimd_i32x4 vsimd_load_i32x4(const int32_t *src4) {
    if (!src4) {
        vsimd_i32x4 z = { .lanes = {0, 0, 0, 0} };
        return z;
    }
    vsimd_i32x4 v = { .lanes = {src4[0], src4[1], src4[2], src4[3]} };
    return v;
}

/// Stores the 4 lanes of `v` into `dst4` (no-op if `dst4` is `NULL`).
static inline void vsimd_store_i32x4(int32_t *dst4, vsimd_i32x4 v) {
    if (!dst4) {
        return;
    }
    for (int i = 0; i < 4; ++i) {
        dst4[i] = v.lanes[i];
    }
}

/// Lane-wise 4-wide signed 32-bit integer addition (`a + b`).
static inline vsimd_i32x4 vsimd_add_i32x4(vsimd_i32x4 a, vsimd_i32x4 b) {
    vsimd_i32x4 r;
    for (int i = 0; i < 4; ++i) {
        r.lanes[i] = a.lanes[i] + b.lanes[i];
    }
    return r;
}

/// Lane-wise 4-wide signed 32-bit integer multiplication (`a * b`).
static inline vsimd_i32x4 vsimd_mul_i32x4(vsimd_i32x4 a, vsimd_i32x4 b) {
    vsimd_i32x4 r;
    for (int i = 0; i < 4; ++i) {
        r.lanes[i] = a.lanes[i] * b.lanes[i];
    }
    return r;
}

/// Branchless lane-wise mux selecting `on_true[i]` where `cmp_lhs[i] > cmp_rhs[i]`, else `on_false[i]`.
static inline vsimd_i32x4 vsimd_select_gt_i32x4(
    vsimd_i32x4 cmp_lhs,
    vsimd_i32x4 cmp_rhs,
    vsimd_i32x4 on_true,
    vsimd_i32x4 on_false
) {
    vsimd_i32x4 r;
    for (int i = 0; i < 4; ++i) {
        r.lanes[i] = (cmp_lhs.lanes[i] > cmp_rhs.lanes[i]) ? on_true.lanes[i] : on_false.lanes[i];
    }
    return r;
}

/// Horizontally sums all 4 lanes of `v` in balanced tree order `(v0 + v1) + (v2 + v3)`.
static inline int32_t vsimd_reduce_add_i32x4(vsimd_i32x4 v) {
    return (v.lanes[0] + v.lanes[1]) + (v.lanes[2] + v.lanes[3]);
}

#ifdef __cplusplus
}
#endif
