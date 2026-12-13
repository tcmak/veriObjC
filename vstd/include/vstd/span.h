#pragma once
#include "veriobjc_runtime.h"

#ifdef __cplusplus
extern "C" {
#endif

// ---------------------------------------------------------------------------
// @vstd-header: <vstd/span.h>
// @vstd-purpose: Non-owning bounds-checked contiguous slice views (`vspan_def`) tracked by VeriObjC's scope-escape analysis (`VOBJC-MEM-001`, `VOBJC-MEM-028`).
// @vstd-tier: Stable
// @vstd-errors: Tier 1 (total primitives): `vspan_at` returns a `_Nullable` element pointer (`NULL` when out of bounds); `vspan_subspan` clamps to an empty slice when `offset >= len`.
// @vstd-example-begin
// #include <veriobjc_runtime.h>
// #include <vstd/span.h>
//
// vspan_def(ConstByteSpan, const uint8_t);
//
// veriObjC(pure)
// static uint32_t sum_first_two(void) {
//     const uint8_t wire[4] = { 10u, 20u, 30u, 40u };
//     ConstByteSpan full = vspan_from_array(ConstByteSpan, wire);
//     ConstByteSpan head = vspan_subspan(ConstByteSpan, full, 0u, 2u);
//     const uint8_t *a = vspan_at(&head, 0u);
//     const uint8_t *b = vspan_at(&head, 1u);
//     return (a && b) ? ((uint32_t)*a + (uint32_t)*b) : 0u;
// }
// @vstd-example-end
// ---------------------------------------------------------------------------

/// Defines a typed non-owning contiguous slice struct `{ ElemType *data; size_t len; }`.
#define vspan_def(SpanName, ElemType) \
    typedef struct { \
        ElemType *data; \
        size_t    len; \
    } SpanName

static inline void __vspan_init_raw(void **out_data, size_t *out_len, void *ptr, size_t count) {
    if (!ptr) {
        *out_data = NULL;
        *out_len = 0u;
        return;
    }
    *out_data = ptr;
    *out_len = count;
}

static inline void *__vspan_at_raw(const void *span_obj, void *data, size_t len, size_t elem_size, size_t idx) {
    if (!span_obj || idx >= len) {
        return NULL;
    }
    return (void *)((uint8_t *)data + idx * elem_size);
}

static inline void *__vspan_subspan_data(void *data, size_t len, size_t elem_size, size_t offset) {
    if (offset >= len) {
        return NULL;
    }
    return (void *)((uint8_t *)data + offset * elem_size);
}

static inline size_t __vspan_subspan_len(size_t len, size_t offset, size_t count) {
    if (offset >= len) {
        return 0u;
    }
    size_t avail = len - offset;
    return (count <= avail) ? count : avail;
}

/// Initializes `*span_ptr` to point at `(ptr, count)` (or `(NULL, 0)` when `ptr` is `NULL`).
#define vspan_init(span_ptr, ptr, count) \
    __vspan_init_raw((void **)&(span_ptr)->data, &(span_ptr)->len, (void *)(ptr), (size_t)(count))

/// Constructs a `SpanName` slice covering fixed-size C array `arr` without pointer-decay length loss.
#define vspan_from_array(SpanName, arr) \
    ((SpanName){ .data = &(arr)[0], .len = sizeof(arr) / sizeof((arr)[0]) })

/// Returns a `_Nullable` pointer to element `idx` of `span_ptr`, or `NULL` when `idx >= len`.
#define vspan_at(span_ptr, idx) \
    ((__typeof__((span_ptr)->data))__vspan_at_raw( \
        (span_ptr), \
        (span_ptr) ? (void *)(span_ptr)->data : NULL, \
        (span_ptr) ? (span_ptr)->len : 0u, \
        sizeof(*(span_ptr)->data), \
        (size_t)(idx)))

/// Returns a clamped sub-slice of `span_val` starting at `offset` with at most `count` elements.
#define vspan_subspan(SpanName, span_val, offset, count) \
    ((SpanName){ \
        .data = (__typeof__((span_val).data))__vspan_subspan_data( \
            (void *)(span_val).data, (span_val).len, sizeof(*(span_val).data), (size_t)(offset)), \
        .len  = __vspan_subspan_len((span_val).len, (size_t)(offset), (size_t)(count)) \
    })

#ifdef __cplusplus
}
#endif
