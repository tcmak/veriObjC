// Negative plugin test (Task 7f.3 — VOBJC-META-013):
// Reject non-canonical VeriObjC annotation spellings outside rt/include/veriobjc_runtime.h:
//   1. Raw __attribute__((objc_*))
//   2. Raw __attribute__((annotate("objc_*")))
//   3. Direct private _VERIOBJC_* plumbing macros
//   4. User-defined wrapper macros bypassing veriObjC(...)
//   5. Raw [[clang::annotate_type("objc_*")]] and direct _VERIOBJC_TY_* type plumbing

#include "veriobjc_runtime.h"

// 1. Raw __attribute__((objc_sealed)) instead of veriObjC(sealed)
__attribute__((objc_root_class))
__attribute__((objc_sealed))
@interface RawSealedClass {
@public
    uint32_t tag;
}
- (uint32_t)readTag;
@end

@implementation RawSealedClass
- (uint32_t)readTag {
    return self->tag;
}
@end

// 2. Raw __attribute__((annotate("objc_nolatency"))) instead of veriObjC(nolatency)
__attribute__((annotate("objc_nolatency")))
uint32_t raw_annotate_hot_fn(uint32_t x) {
    return x + 1u;
}

// 3. Direct reference to private _VERIOBJC_ATTR_* runtime plumbing
_VERIOBJC_ATTR_pure
uint32_t direct_private_plumbing_fn(uint32_t x) {
    return x + 2u;
}

// 4. User-defined local alias macro wrapping veriObjC(...) or raw annotate(...)
#define LOCAL_CUSTOM_COLD_MACRO __attribute__((annotate("objc_cold")))
LOCAL_CUSTOM_COLD_MACRO
void local_alias_cold_fn(void) {}

// 5. Raw [[clang::annotate_type("objc_nolatency")]] and private _VERIOBJC_TY_* on 7c.1 fn-ptr types
typedef uint32_t (*raw_type_attr_cb_t)(uint32_t) [[clang::annotate_type("objc_nolatency")]];
typedef uint32_t (*priv_type_attr_cb_t)(uint32_t) _VERIOBJC_TY_pure;
typedef uint32_t (*unknown_type_attr_cb_t)(uint32_t) [[clang::annotate_type("objc_unknown_fn_ty")]];

void probe_unknown_type_attr_peel(unknown_type_attr_cb_t cb) {
    unknown_type_attr_cb_t copy = cb;
    (void)copy;
}
