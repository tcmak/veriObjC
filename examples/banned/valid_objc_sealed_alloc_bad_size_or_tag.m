// Valid stock Objective-C corpus file (Task 7f.6 #3 — VOBJC-DYN-018):
// Compiles cleanly under plain Clang 23 (-Werror), rejected by VeriObjC because
// direct `veriobjc_sealed_alloc` uses a literal byte size and mismatched type tag.
#include "veriobjc_runtime.h"
#include "rt/dispatch.h"

__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface CorpusSealedTarget {
@public
    uint64_t field_a;
    uint64_t field_b;
}
- (uint64_t)sumFields;
@end

@implementation CorpusSealedTarget
- (uint64_t)sumFields { return self->field_a + self->field_b; }
@end

uint64_t corpus_forged_sealed_alloc(struct veriobjc_stack *stack) {
    if (!stack) return 0u;
    VERIOBJC_SCOPED_STACK(stack);
    CorpusSealedTarget *p = (CorpusSealedTarget *)veriobjc_sealed_alloc(
        stack, 8u, (veriobjc_type_tag_t)0x1235u);
    return p ? [p sumFields] : 0u;
}
