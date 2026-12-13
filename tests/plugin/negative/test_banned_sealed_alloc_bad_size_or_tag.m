// Negative test (Task 7f.6 #3 — VOBJC-DYN-018):
// Direct `veriobjc_sealed_alloc` casts with literal byte size, wrong-class `sizeof`,
// wrong string type tag, wrong integer type tag, or runtime non-constant type tag
// must all fail closed.
#include "veriobjc_runtime.h"
#include "rt/dispatch.h"

__attribute__((objc_root_class))
veriObjC(sealed)
@interface ProbeAllocBase {
@public
    uint32_t base_word;
}
- (uint32_t)readWord;
@end

@implementation ProbeAllocBase
- (uint32_t)readWord { return self->base_word; }
@end

veriObjC(sealed, final)
@interface ProbeAllocTarget : ProbeAllocBase {
@public
    uint64_t big_a;
    uint64_t big_b;
}
- (uint32_t)readWord;
@end

@implementation ProbeAllocTarget
- (uint32_t)readWord { return self->base_word + (uint32_t)self->big_a + (uint32_t)self->big_b; }
@end

veriObjC(sealed, final)
@interface ProbeAllocDecoy : ProbeAllocBase {
@public
    uint32_t small_c;
}
- (uint32_t)readWord;
@end

@implementation ProbeAllocDecoy
- (uint32_t)readWord { return self->base_word + self->small_c; }
@end

// 1. Literal byte size (8u instead of sizeof(ProbeAllocTarget)) -> under-allocation!
uint32_t illegal_literal_size_sealed_alloc(struct veriobjc_stack *stack) {
    if (!stack) return 0u;
    VERIOBJC_SCOPED_STACK(stack);
    ProbeAllocTarget *p = (ProbeAllocTarget *)veriobjc_sealed_alloc(
        stack, 8u, veriobjc_type_tag_from_name("ProbeAllocTarget"));
    return p ? [p readWord] : 0u;
}

// 2. sizeof(WrongClass)
uint32_t illegal_wrong_sizeof_sealed_alloc(struct veriobjc_stack *stack) {
    if (!stack) return 0u;
    VERIOBJC_SCOPED_STACK(stack);
    ProbeAllocTarget *p = (ProbeAllocTarget *)veriobjc_sealed_alloc(
        stack, sizeof(ProbeAllocDecoy), veriobjc_type_tag_from_name("ProbeAllocTarget"));
    return p ? [p readWord] : 0u;
}

// 3. Mismatched class name in veriobjc_type_tag_from_name("ProbeAllocDecoy")
uint32_t illegal_mismatched_name_tag_sealed_alloc(struct veriobjc_stack *stack) {
    if (!stack) return 0u;
    VERIOBJC_SCOPED_STACK(stack);
    ProbeAllocTarget *p = (ProbeAllocTarget *)veriobjc_sealed_alloc(
        stack, sizeof(ProbeAllocTarget), veriobjc_type_tag_from_name("ProbeAllocDecoy"));
    return p ? [p readWord] : 0u;
}

// 4. Forged integer literal type tag
uint32_t illegal_forged_literal_tag_sealed_alloc(struct veriobjc_stack *stack) {
    if (!stack) return 0u;
    VERIOBJC_SCOPED_STACK(stack);
    ProbeAllocTarget *p = (ProbeAllocTarget *)veriobjc_sealed_alloc(
        stack, sizeof(ProbeAllocTarget), (veriobjc_type_tag_t)0x1235u);
    return p ? [p readWord] : 0u;
}

// 5. Runtime non-constant type tag variable
uint32_t illegal_dynamic_tag_sealed_alloc(
    struct veriobjc_stack *stack,
    veriobjc_type_tag_t dyn_tag
) {
    if (!stack) return 0u;
    VERIOBJC_SCOPED_STACK(stack);
    ProbeAllocTarget *p = (ProbeAllocTarget *)veriobjc_sealed_alloc(
        stack, sizeof(ProbeAllocTarget), dyn_tag);
    return p ? [p readWord] : 0u;
}
