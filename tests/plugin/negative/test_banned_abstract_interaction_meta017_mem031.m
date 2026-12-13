// Negative Composed Interaction Test (Task 7u.8.2 / VOBJC-DYN-021 + VOBJC-META-017 + VOBJC-MEM-031):
//   Interaction 1 (VOBJC-META-017 + VOBJC-DYN-021): Out-of-file .m subclass of a header-defined
//     veriObjC(abstract) @sealed root is caught by VOBJC-META-017 AND missing override by VOBJC-DYN-021.
//   Interaction 2 (VOBJC-MEM-031 + veriobjc_alloc_sealed):
//     - Direct veriobjc_alloc_sealed(InteractionAbstractRoot, &arena) rejected by VOBJC-DYN-021
//     - Dispatching [base runTick:] inside @nolatency catches @blocking usleep() inside concrete
//       InteractionBlockingLeaf under VOBJC-MEM-031 without false-positive @unannotated-extern on
//       bodyless InteractionAbstractRoot.

#include "abstract_interaction_family_7u8.h"
#include <stdalign.h>
#include <unistd.h>

@implementation InteractionCleanLeaf
- (void)initOffset:(uint32_t)off veriObjC(cold) {
    self->offset = off;
}
- (uint32_t)runTick:(uint32_t)tick veriObjC(nolatency) {
    return tick + self->offset;
}
@end

@implementation InteractionBlockingLeaf
- (void)initDelay:(uint32_t)d veriObjC(cold) {
    self->delay_us = d;
}
- (uint32_t)runTick:(uint32_t)tick veriObjC(nolatency) {
    // Concrete override illegally calls blocking POSIX usleep() -> VOBJC-MEM-010 & VOBJC-MEM-031
    (void)usleep(self->delay_us);
    return tick;
}
@end

// Composed Interaction #1: Out-of-header subclass of abstract @sealed root omitting override
veriObjC(sealed, final)
@interface RogueOutOfHeaderAbstractSub : InteractionAbstractRoot {
@private
    uint32_t rogue_tag;
}
- (uint32_t)tagValue veriObjC(pure, nolatency);
@end

@implementation RogueOutOfHeaderAbstractSub
- (uint32_t)tagValue veriObjC(pure, nolatency) {
    return self->rogue_tag;
}
@end

// Composed Interaction #2a: Sealed allocation path rejects abstract base instantiation
veriObjC(cold)
InteractionAbstractRoot *illegal_alloc_interaction_abstract_root(struct veriobjc_stack *arena) {
    if (!arena) return (InteractionAbstractRoot *)0;
    return veriobjc_alloc_sealed(InteractionAbstractRoot, arena);
}

// Composed Interaction #2b: VOBJC-MEM-031 closed-world effect audit across abstract base send
veriObjC(nolatency)
uint32_t illegal_dispatch_abstract_base_with_blocking_leaf(InteractionAbstractRoot *stage, uint32_t t) {
    if (!stage) return 0u;
    return [stage runTick:t];
}
