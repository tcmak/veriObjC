#pragma once
#include "veriobjc_runtime.h"

#ifdef __cplusplus
extern "C" {
#endif

// ---------------------------------------------------------------------------
// @vstd-header: <vstd/vector.h>
// @vstd-purpose: Inline fixed-capacity contiguous vector containers (`vvector_def`) with compile-time push-bound checking (`VOBJC-MEM-016`) and zero-copy in-place slot construction.
// @vstd-tier: Stable (vvector_def=Experimental; VVector_decl=Stable deprecated alias; VVector<T : VVectorItem *>=Stable vgeneric constraint showcase)
// @vstd-errors: Tier 1 (total primitives): `vvector_push` and `vvector_push_inplace` return `bool` (`false` when full or null); `vvector_at` returns a `_Nullable` element pointer (`NULL` when out of bounds).
// @vstd-example-begin
// #include <veriobjc_runtime.h>
// #include <vstd/vector.h>
//
// vvector_def(PriceVec4, int32_t, 4);
//
// veriObjC(nolatency)
// static int32_t sum_two_prices(int32_t p0, int32_t p1) {
//     PriceVec4 prices;
//     vvector_init(&prices);
//     if (!vvector_push(&prices, p0) || !vvector_push(&prices, p1)) {
//         return 0;
//     }
//     int32_t *a = vvector_at(&prices, 0u);
//     int32_t *b = vvector_at(&prices, 1u);
//     return (a && b) ? (*a + *b) : 0;
// }
// @vstd-example-end
//
// Single-Container Decision Rule (13 Dec 2026):
//   - Use `vvector_def(TypeName, ElemType, N)` (deprecated alias `VVector_decl`)
//     as the one general fixed-capacity vector for all value, struct, and pointer
//     element types of any capacity N > 0.
//   - Fixed-capacity-4 `VVector<T : VVectorItem *>` is retained solely to exercise
//     `vgeneric` sealed-bound constraints (`VG-001`..`VG-006`) and preserve the
//     `Stable` `<vstd/vector.h>` ABI.
// ---------------------------------------------------------------------------

#ifdef __cplusplus
#define __VERIOBJC_VVEC_STATIC_ASSERT(cond, msg) static_assert((cond), msg)
#else
#define __VERIOBJC_VVEC_STATIC_ASSERT(cond, msg) _Static_assert((cond), msg)
#endif

#define __VERIOBJC_VVEC_TAG(ElemIdent, Cap) \
    VERIOBJC_CONCAT(VERIOBJC_CONCAT(__veriobjc_vvec_, ElemIdent), VERIOBJC_CONCAT(_, Cap))

#define __VERIOBJC_VVEC_DECL_2(ElemIdent, Cap) \
    struct __attribute__((annotate("veriobjc_vvector"))) __VERIOBJC_VVEC_TAG(ElemIdent, Cap) { \
        __VERIOBJC_VVEC_STATIC_ASSERT((Cap) > 0, "VVector capacity N must be greater than zero"); \
        uint32_t count; \
        uint32_t cap; \
        ElemIdent buf[Cap]; \
    }

#define __VERIOBJC_VVEC_DECL_3(TypeName, ElemType, Cap) \
    typedef struct __attribute__((annotate("veriobjc_vvector"))) TypeName { \
        __VERIOBJC_VVEC_STATIC_ASSERT((Cap) > 0, "VVector capacity N must be greater than zero"); \
        uint32_t count; \
        uint32_t cap; \
        ElemType buf[Cap]; \
    } TypeName

#define __VERIOBJC_VVEC_GET_MACRO(_1, _2, _3, NAME, ...) NAME

/// Canonical macro defining an inline fixed-capacity vector type (`vvector_def(TypeName, ElemType, Cap)` or 2-arg `vvector_def(ElemIdent, Cap)`).
#define vvector_def(...) \
    __VERIOBJC_VVEC_GET_MACRO(__VA_ARGS__, __VERIOBJC_VVEC_DECL_3, __VERIOBJC_VVEC_DECL_2)(__VA_ARGS__)

/// Deprecated Stable alias for `vvector_def(...)` (scheduled for retirement at the first tagged release).
#define VVector_decl(...) \
    __VERIOBJC_VVEC_GET_MACRO(__VA_ARGS__, __VERIOBJC_VVEC_DECL_3, __VERIOBJC_VVEC_DECL_2)(__VA_ARGS__)

/// Names the struct tag declared by 2-argument `vvector_def(ElemIdent, Cap)` / `VVector_decl(ElemIdent, Cap)`.
#define VVector(ElemIdent, Cap) \
    struct __VERIOBJC_VVEC_TAG(ElemIdent, Cap)

/// Wraps a `veriObjC(flat, sealed, final)` Objective-C interface for stack/return-by-value storage (`VOBJC-MEM-017`).
#define vinterface_by_value(InterfaceName) \
    struct __attribute__((annotate("objc_interface_by_value:" #InterfaceName))) { \
        uint32_t __vobj_byval_slot; \
    }

static inline void __vvector_init_raw(void *vec_obj, uint32_t *count_ptr, uint32_t *cap_ptr, uint32_t cap_val) {
    if (!vec_obj) {
        return;
    }
    *count_ptr = 0u;
    *cap_ptr = cap_val;
}

static inline void *__vvector_alloc_slot_raw(
    void *vec_obj,
    uint32_t *count_ptr,
    uint32_t cap_val,
    void *buf_ptr,
    size_t elem_size
) {
    if (!vec_obj || *count_ptr >= cap_val) {
        return NULL;
    }
    void *slot = (void *)((uint8_t *)buf_ptr + (size_t)(*count_ptr) * elem_size);
    (*count_ptr)++;
    return slot;
}

static inline void *__vvector_at_raw(
    const void *vec_obj,
    uint32_t count_val,
    void *buf_ptr,
    size_t elem_size,
    uint32_t idx
) {
    if (!vec_obj || idx >= count_val) {
        return NULL;
    }
    return (void *)((uint8_t *)buf_ptr + (size_t)idx * elem_size);
}

static inline uint32_t __vvector_u32_or_zero(const void *vec_obj, const uint32_t *field_ptr) {
    if (!vec_obj) {
        return 0u;
    }
    return *field_ptr;
}

/// Resets vector `count` to `0` and binds `cap` to its static inline buffer capacity.
#define vvector_init(vec_ptr) \
    __vvector_init_raw( \
        (vec_ptr), \
        (vec_ptr) ? &(vec_ptr)->count : (uint32_t *)NULL, \
        (vec_ptr) ? &(vec_ptr)->cap : (uint32_t *)NULL, \
        (uint32_t)(sizeof((vec_ptr)->buf) / sizeof((vec_ptr)->buf[0])))

/// Appends `val` directly into the next inline slot, returning `false` when full (`VOBJC-MEM-016` checks static bounds).
#define vvector_push(vec_ptr, val) \
    ((__vvector_alloc_slot_raw( \
        (vec_ptr), \
        (vec_ptr) ? &(vec_ptr)->count : (uint32_t *)NULL, \
        (vec_ptr) ? (vec_ptr)->cap : 0u, \
        (vec_ptr) ? (void *)(vec_ptr)->buf : NULL, \
        sizeof((vec_ptr)->buf[0])) != NULL) \
        ? ((vec_ptr)->buf[(vec_ptr)->count - 1u] = (val), true) \
        : false)

/// Reserves the next inline slot and invokes `builder_fn(slot_ptr, arg_val)` in place without intermediate copies.
#define vvector_push_inplace(vec_ptr, builder_fn, arg_val) \
    ((__vvector_alloc_slot_raw( \
        (vec_ptr), \
        (vec_ptr) ? &(vec_ptr)->count : (uint32_t *)NULL, \
        (vec_ptr) ? (vec_ptr)->cap : 0u, \
        (vec_ptr) ? (void *)(vec_ptr)->buf : NULL, \
        sizeof((vec_ptr)->buf[0])) != NULL) \
        ? ((builder_fn)(&((vec_ptr)->buf[(vec_ptr)->count - 1u]), (arg_val)), true) \
        : false)

/// Returns a `_Nullable` pointer to element `idx`, or `NULL` when `vec_ptr` is null or `idx >= count`.
#define vvector_at(vec_ptr, idx) \
    ((__typeof__(&(vec_ptr)->buf[0]))__vvector_at_raw( \
        (vec_ptr), \
        (vec_ptr) ? (vec_ptr)->count : 0u, \
        (vec_ptr) ? (void *)(vec_ptr)->buf : NULL, \
        sizeof((vec_ptr)->buf[0]), \
        (uint32_t)(idx)))

/// Returns the current number of initialized elements in `vec_ptr` (`0` if null).
#define vvector_len(vec_ptr) \
    __vvector_u32_or_zero((vec_ptr), (vec_ptr) ? &(vec_ptr)->count : (const uint32_t *)NULL)

/// Returns the static element capacity of `vec_ptr` (`0` if null).
#define vvector_cap(vec_ptr) \
    __vvector_u32_or_zero((vec_ptr), (vec_ptr) ? &(vec_ptr)->cap : (const uint32_t *)NULL)

#ifdef __cplusplus
}
#endif

#ifdef __OBJC__
/// Fixed capacity (`4`) of the `VVector<T : VVectorItem *>` `vgeneric` constraint showcase class.
#define VVECTOR_GENERIC_CAPACITY 4u

/// Sealed marker base class bounding `VVector<T : VVectorItem *>` type arguments (`VOBJC-META-002`); prefer `vvector_def` for general containers.
__attribute__((objc_root_class))
veriObjC(sealed)
@interface VVectorItem {
@public
    uint32_t item_tag;
}
@end

/// Fixed-capacity-4 constrained `vgeneric` Objective-C class retained for `VG-001`..`VG-006` constraint coverage; use `vvector_def` for general containers.
__attribute__((objc_root_class))
veriObjC(sealed, final)
__attribute__((annotate("objc_vvector:4")))
@interface VVector<T : VVectorItem *> {
@public
    uint32_t count;
    uint32_t cap;
    T buf[VVECTOR_GENERIC_CAPACITY];
}
- (void)initVec;
- (bool)push:(T)item;
- (T)at:(uint32_t)idx;
- (uint32_t)len;
- (uint32_t)cap;
@end

static inline void __veriobjc_direct_VVector__initVec(VVector *self) {
    if (!self) return;
    self->count = 0u;
    self->cap = VVECTOR_GENERIC_CAPACITY;
    for (uint32_t i = 0u; i < VVECTOR_GENERIC_CAPACITY; ++i) {
        self->buf[i] = (VVectorItem *)0;
    }
}

static inline bool __veriobjc_direct_VVector__push_(VVector *self, VVectorItem *item) {
    if (!self || self->count >= VVECTOR_GENERIC_CAPACITY) {
        return false;
    }
    self->buf[self->count] = item;
    self->count++;
    return true;
}

static inline VVectorItem *__veriobjc_direct_VVector__at_(VVector *self, uint32_t idx) {
    if (!self || idx >= self->count) {
        return (VVectorItem *)0;
    }
    return self->buf[idx];
}

static inline uint32_t __veriobjc_direct_VVector__len(VVector *self) {
    return self ? self->count : 0u;
}

static inline uint32_t __veriobjc_direct_VVector__cap(VVector *self) {
    return self ? self->cap : 0u;
}
#endif
