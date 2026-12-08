// Valid stock Objective-C (Task 7f.4 Step 0 — VOBJC-DYN-019 Dual-Direction Ban Corpus):
// Base class annotates `-poll` with `veriObjC(nolatency)`, while subclass override
// omits the annotation. Fail-closed inheritance semantics require explicit restatement.

#include "veriobjc_runtime.h"

__attribute__((objc_root_class))
veriObjC(sealed)
@interface CorpusAnnotatedBase {
@public
    uint32_t seq;
}
- (uint32_t)poll veriObjC(nolatency);
@end

@implementation CorpusAnnotatedBase
- (uint32_t)poll veriObjC(nolatency) {
    return self->seq;
}
@end

veriObjC(sealed, final)
@interface CorpusSilentOverride : CorpusAnnotatedBase
- (uint32_t)poll;
@end

@implementation CorpusSilentOverride
- (uint32_t)poll {
    return self->seq + 1u;
}
@end
