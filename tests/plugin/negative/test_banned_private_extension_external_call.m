// Negative Plugin Test (Task 7u.8.1 / VOBJC-DYN-020 + VOBJC-MEM-031 + VOBJC-MEM-001):
//   1. Messaging a private @interface Cls () method from a C function outside @implementation Cls
//   2. Messaging a private @interface Cls () method from another class's @implementation
//   3. Effect quarantine applies equally to private extension methods (@cold called in @nolatency)
//   4. Escape analysis applies equally to private extension methods (scoped stack escape to ivar)

#include "rt/dispatch.h"
#include "veriobjc_runtime.h"
#include <stdint.h>

veriObjC(sealed, final) __attribute__((objc_root_class))
@interface PrivEncapBox {
@private
    uint32_t acc;
    const uint32_t *stashed_ptr;
}
- (void)initCold:(uint32_t)seed veriObjC(cold);
- (uint32_t)stepSteady:(uint32_t)delta veriObjC(nolatency);
@end

@interface PrivEncapBox ()
- (uint32_t)secretAdjust:(uint32_t)delta veriObjC(pure, nolatency);
- (void)secretColdReset:(uint32_t)seed veriObjC(cold);
- (void)secretStashPtr:(const uint32_t *)ptr veriObjC(nolatency);
@end

@implementation PrivEncapBox
- (uint32_t)secretAdjust:(uint32_t)delta {
    return self->acc + delta;
}
- (void)secretColdReset:(uint32_t)seed {
    self->acc = seed;
    self->stashed_ptr = (const uint32_t *)0;
}
- (void)secretStashPtr:(const uint32_t *)ptr {
    self->stashed_ptr = ptr;
}
- (void)initCold:(uint32_t)seed veriObjC(cold) {
    [self secretColdReset:seed];
}
- (uint32_t)stepSteady:(uint32_t)delta veriObjC(nolatency) {
    // ILLEGAL #3 (VOBJC-MEM-031): calling @cold private method inside @nolatency
    [self secretColdReset:delta];
    return [self secretAdjust:delta];
}
- (void)illegalInternalScopedEscape:(struct veriobjc_stack *)parent_stack veriObjC(nolatency) {
    if (!parent_stack) return;
    VERIOBJC_SCOPED_STACK(parent_stack);
    uint32_t *inner_slot = (uint32_t *)veriobjc_stack_alloc(parent_stack, sizeof(uint32_t));
    if (inner_slot) {
        *inner_slot = 7u;
        // ILLEGAL #4 (VOBJC-MEM-001): escaping scoped allocation via private extension sink
        [self secretStashPtr:inner_slot];
    }
}
@end

// ILLEGAL #1 (VOBJC-DYN-020): messaging private extension method from C function outside @implementation
veriObjC(nolatency)
uint32_t illegal_external_c_caller(PrivEncapBox *box) {
    if (!box) return 0u;
    return [box secretAdjust:9u];
}

veriObjC(sealed, final) __attribute__((objc_root_class))
@interface OtherClassProbe {
@private
    uint32_t tag;
}
- (uint32_t)peekOther:(PrivEncapBox *)box veriObjC(nolatency);
@end

@implementation OtherClassProbe
- (uint32_t)peekOther:(PrivEncapBox *)box veriObjC(nolatency) {
    if (!box) return self->tag;
    // ILLEGAL #2 (VOBJC-DYN-020): messaging PrivEncapBox's private method from @implementation OtherClassProbe
    return self->tag + [box secretAdjust:3u];
}
@end
