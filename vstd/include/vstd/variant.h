#pragma once
#include "veriobjc_runtime.h"

#ifdef __cplusplus
extern "C" {
#endif

// ---------------------------------------------------------------------------
// @vstd-header: <vstd/variant.h>
// @vstd-purpose: Closed algebraic tagged unions (`vvariant_def`) with compile-time exhaustive `vmatch` dispatch (`VOBJC-META-009`).
// @vstd-tier: Stable
// @vstd-errors: Tier 1 (total value sum types): `vvariant_make` and `vvariant_tag` are total value operations; `vmatch` enforces compile-time tag exhaustiveness (`VOBJC-META-009`).
// @vstd-example-begin
// #include <veriobjc_runtime.h>
// #include <vstd/variant.h>
//
// typedef enum : uint32_t { EVT_ADD = 0u, EVT_CANCEL = 1u } OrderTag;
// vvariant_def(OrderEvent, OrderTag, { uint32_t add_qty; uint32_t cancel_id; });
//
// veriObjC(pure)
// static uint32_t inspect_event_qty(void) {
//     OrderEvent ev = vvariant_make(OrderEvent, EVT_ADD, add_qty, 25u);
//     vmatch(ev) {
//         case EVT_ADD:    return ev.payload.add_qty;
//         case EVT_CANCEL: return 0u;
//     }
//     return 0u;
// }
// @vstd-example-end
// ---------------------------------------------------------------------------

/// Defines a flat tagged-union struct `VariantName` pairing `TagEnumType tag` with inline `union UnionBody payload`.
#define vvariant_def(VariantName, TagEnumType, UnionBody) \
    typedef struct __attribute__((annotate("objc_variant"), annotate("objc_flat"))) { \
        TagEnumType tag; \
        union UnionBody payload; \
    } VariantName

static inline uint32_t __vvariant_tag_id(uint32_t tag_val) {
    return tag_val;
}

/// Constructs a `VariantName` value initialized with discriminant `tag_val` and union arm `.field_name = field_val`.
#define vvariant_make(VariantName, tag_val, field_name, field_val) \
    ((VariantName){ .tag = (tag_val), .payload = { .field_name = (field_val) } })

/// Reads the discriminant tag of `var_val` for `vmatch` dispatch.
#define vvariant_tag(var_val) \
    __vvariant_tag_id((uint32_t)(var_val).tag)

#undef vmatch
/// Opens an exhaustiveness-checked `switch` over `var_val`'s `TagEnumType` discriminant (`VOBJC-META-009`).
#define vmatch(var_val) \
    switch (vvariant_tag(var_val))

#ifdef __cplusplus
}
#endif
