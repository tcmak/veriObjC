// Valid Objective-C Corpus (Task 7u.8.2 / VOBJC-DYN-021 / LG-014):
// Stock Objective-C does not enforce abstract base methods at compile time, allowing
// direct allocation of a bodyless base class and concrete @final subclasses that omit
// required overrides. VeriObjC rejects both under VOBJC-DYN-021.

#include "rt/dispatch.h"
#include "veriobjc_runtime.h"
#include <stdalign.h>
#include <stdint.h>

veriObjC(sealed) __attribute__((objc_root_class))
@interface CorpusAbstractPollStage
- (uint32_t)pollBudget:(uint32_t)budget veriObjC(abstract, nolatency);
@end

veriObjC(sealed, final)
@interface CorpusIncompletePollLeaf : CorpusAbstractPollStage {
@private
    uint32_t configured_limit;
}
- (void)initLimit:(uint32_t)lim veriObjC(cold);
@end

@implementation CorpusIncompletePollLeaf
- (void)initLimit:(uint32_t)lim veriObjC(cold) {
    self->configured_limit = lim;
}
@end

veriObjC(cold)
uint32_t corpus_try_alloc_abstract_poll_stage(void) {
    alignas(64) uint8_t buf[128];
    struct veriobjc_stack arena;
    veriobjc_stack_init(&arena, buf, sizeof(buf));
    VERIOBJC_SCOPED_STACK(&arena);

    CorpusAbstractPollStage *base = veriobjc_alloc_sealed(CorpusAbstractPollStage, &arena);
    return (base != (CorpusAbstractPollStage *)0) ? 1u : 0u;
}
