#pragma once
#include "veriobjc_runtime.h"

#ifdef __cplusplus
extern "C" {
#endif

// ---------------------------------------------------------------------------
// @vstd-header: <vstd/stream.h>
// @vstd-purpose: Fixed-width bit wires (`vbits_def`), static-lane hardware streams (`vstream_def`), 1-cycle token shift registers, and `ContextCap`-bounded KV arenas (`VOBJC-HW-001`, `VOBJC-HW-002`).
// @vstd-tier: Experimental
// @vstd-errors: Tier 1 (total primitives): `vstream_kv_append` returns `bool` (`false` if `token_idx >= ContextCap`); `vstream_kv_at` returns `_Nullable` `const int32_t *` (`NULL` if out of bounds).
// @vstd-example-begin
// #include <veriobjc_runtime.h>
// #include <vstd/stream.h>
//
// vstream_token_shift_def(Shift4, int32_t, 4);
// vstream_kv_arena_def(KvArena8, int32_t, 2, 8);
//
// static int32_t step_and_store_kv(void) {
//     Shift4 sh;
//     vstream_token_shift_init(&sh);
//     int32_t cur[4] = { 10, 20, 30, 40 }, mixed[4] = { 0, 0, 0, 0 };
//     vstream_token_shift_step(&sh, cur, mixed);
//     KvArena8 kv;
//     vstream_kv_arena_init(&kv);
//     int32_t pair[2] = { mixed[2], mixed[3] };
//     if (!vstream_kv_append(&kv, 0u, pair)) { return 0; }
//     const int32_t *hit = vstream_kv_at(&kv, 0u);
//     return hit ? hit[0] : 0;
// }
// @vstd-example-end
// ---------------------------------------------------------------------------

/// Defines a flat `Width`-bit masked hardware wire struct `BitsName`.
#define vbits_def(BitsName, Width) \
    typedef struct __attribute__((annotate("objc_vbits:" #Width), annotate("objc_flat"))) { \
        uint64_t bits; \
    } BitsName

static inline uint64_t __vbits_mask(uint32_t width, uint64_t raw_val) {
    uint64_t mask = (1ULL << width) - 1ULL;
    return raw_val & mask;
}

/// Constructs a `BitsName` value masked to its lower `Width` bits.
#define vbits_make(BitsName, Width, val) \
    ((BitsName){ .bits = __vbits_mask((uint32_t)(Width), (uint64_t)(val)) })

#ifndef vstream_def
/// Defines a flat `Lanes`-wide stream struct `StreamName` width-checked by `vstream_zip` (`VOBJC-HW-001`).
#define vstream_def(StreamName, ElemType, Lanes) \
    typedef struct __attribute__((annotate("objc_vstream:" #Lanes), annotate("objc_flat"))) { \
        ElemType lanes[Lanes]; \
    } StreamName
#endif

/// Defines a 1-cycle token-shift delay register of width `Dim` mixing prior lower-half and current upper-half lanes.
#define vstream_token_shift_def(ShiftName, ElemType, Dim) \
    typedef struct __attribute__((annotate("objc_token_shift:" #Dim), annotate("objc_flat"))) { \
        ElemType prev_token[Dim]; \
    } ShiftName

static inline void __vstream_token_shift_init_raw(void *shift_obj, int32_t *prev_buf, uint32_t dim) {
    if (!shift_obj) {
        return;
    }
    for (uint32_t i = 0u; i < dim; ++i) {
        prev_buf[i] = 0;
    }
}

static inline void __vstream_token_shift_step_raw(
    void *shift_obj,
    int32_t *prev_buf,
    uint32_t dim,
    const int32_t *curr_token,
    int32_t *out_mixed
) {
    if (!shift_obj) {
        return;
    }
    uint32_t half = dim >> 1u;
    for (uint32_t i = 0u; i < dim; ++i) {
        out_mixed[i] = (i < half) ? prev_buf[i] : curr_token[i];
        prev_buf[i] = curr_token[i];
    }
}

/// Zeroes the delayed token register in `shift_ptr`.
#define vstream_token_shift_init(shift_ptr) \
    __vstream_token_shift_init_raw( \
        (shift_ptr), \
        (shift_ptr) ? (shift_ptr)->prev_token : (int32_t *)NULL, \
        (uint32_t)(sizeof((shift_ptr)->prev_token) / sizeof((shift_ptr)->prev_token[0])))

/// Mixes the lower half of `shift_ptr->prev_token` with the upper half of `curr_arr` into `out_arr`, then latches `curr_arr`.
#define vstream_token_shift_step(shift_ptr, curr_arr, out_arr) \
    __vstream_token_shift_step_raw( \
        (shift_ptr), \
        (shift_ptr) ? (shift_ptr)->prev_token : (int32_t *)NULL, \
        (uint32_t)(sizeof((shift_ptr)->prev_token) / sizeof((shift_ptr)->prev_token[0])), \
        (curr_arr), \
        (out_arr))

/// Defines a flat pre-banked KV cache arena with static `ContextCap` enforced at compile time (`VOBJC-HW-002`).
#define vstream_kv_arena_def(ArenaName, ElemType, HeadDim, ContextCap) \
    typedef struct __attribute__((annotate("objc_kv_arena:" #ContextCap), annotate("objc_flat"))) { \
        uint32_t count; \
        uint32_t context_cap; \
        uint32_t head_dim; \
        ElemType slots[ContextCap][HeadDim]; \
    } ArenaName

static inline void __vstream_kv_arena_init_raw(
    void *arena_obj,
    uint32_t *count_ptr,
    uint32_t *cap_ptr,
    uint32_t *dim_ptr,
    uint32_t cap_val,
    uint32_t dim_val
) {
    if (!arena_obj) {
        return;
    }
    *count_ptr = 0u;
    *cap_ptr = cap_val;
    *dim_ptr = dim_val;
}

static inline bool __vstream_kv_append_raw(
    void *arena_obj,
    uint32_t *count_ptr,
    uint32_t cap_val,
    uint32_t dim_val,
    int32_t *slots_ptr,
    uint32_t token_idx,
    const int32_t *kv_pair
) {
    if (!arena_obj || !kv_pair || token_idx >= cap_val) {
        return false;
    }
    int32_t *dst = slots_ptr + (size_t)token_idx * (size_t)dim_val;
    for (uint32_t i = 0u; i < dim_val; ++i) {
        dst[i] = kv_pair[i];
    }
    *count_ptr = token_idx + 1u;
    return true;
}

static inline const int32_t *__vstream_kv_at_raw(
    const void *arena_obj,
    uint32_t count_val,
    uint32_t dim_val,
    const int32_t *slots_ptr,
    uint32_t token_idx
) {
    if (!arena_obj || token_idx >= count_val) {
        return NULL;
    }
    return slots_ptr + (size_t)token_idx * (size_t)dim_val;
}

/// Resets `arena_ptr` token `count` to `0` and binds its static `context_cap` and `head_dim`.
#define vstream_kv_arena_init(arena_ptr) \
    __vstream_kv_arena_init_raw( \
        (arena_ptr), \
        (arena_ptr) ? &(arena_ptr)->count : (uint32_t *)NULL, \
        (arena_ptr) ? &(arena_ptr)->context_cap : (uint32_t *)NULL, \
        (arena_ptr) ? &(arena_ptr)->head_dim : (uint32_t *)NULL, \
        (uint32_t)(sizeof((arena_ptr)->slots) / sizeof((arena_ptr)->slots[0])), \
        (uint32_t)(sizeof((arena_ptr)->slots[0]) / sizeof((arena_ptr)->slots[0][0])))

/// Stores `kv_ptr` at `token_idx` in `arena_ptr`, returning `false` if `token_idx >= context_cap` (`VOBJC-HW-002`).
#define vstream_kv_append(arena_ptr, token_idx, kv_ptr) \
    __vstream_kv_append_raw( \
        (arena_ptr), \
        (arena_ptr) ? &(arena_ptr)->count : (uint32_t *)NULL, \
        (arena_ptr) ? (arena_ptr)->context_cap : 0u, \
        (arena_ptr) ? (arena_ptr)->head_dim : 0u, \
        (arena_ptr) ? &(arena_ptr)->slots[0][0] : (int32_t *)NULL, \
        (uint32_t)(token_idx), \
        (kv_ptr))

/// Returns a `_Nullable` `const int32_t *` to the `HeadDim` vector stored at `token_idx`, or `NULL` if unwritten.
#define vstream_kv_at(arena_ptr, token_idx) \
    __vstream_kv_at_raw( \
        (arena_ptr), \
        (arena_ptr) ? (arena_ptr)->count : 0u, \
        (arena_ptr) ? (arena_ptr)->head_dim : 0u, \
        (arena_ptr) ? &(arena_ptr)->slots[0][0] : (const int32_t *)NULL, \
        (uint32_t)(token_idx))

#ifdef __cplusplus
}
#endif
