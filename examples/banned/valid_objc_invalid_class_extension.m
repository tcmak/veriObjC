// Valid Objective-C Corpus (Task 7u.8.1 / VOBJC-DYN-020 / LG-015):
// Stock Objective-C permits anonymous class extensions (@interface Cls ()) to attach
// hidden protocol conformances and allows functions outside @implementation Cls
// in the same translation unit to message private extension methods.
// VeriObjC permits @interface Cls () strictly for .m-private methods paired with
// @implementation Cls, rejecting hidden extension conformances and external callers (VOBJC-DYN-020).

#include "rt/dispatch.h"
#include "veriobjc_runtime.h"
#include <stdint.h>

veriObjC(sealed)
@protocol CorpusHiddenTrackerProto
- (uint32_t)hiddenProtoTag veriObjC(pure, nolatency);
@end

veriObjC(sealed, final) __attribute__((objc_root_class))
@interface CorpusPrivOrderTracker {
@private
    uint32_t active_lots;
}
- (void)initWithLots:(uint32_t)lots veriObjC(cold);
- (uint32_t)addLots:(uint32_t)delta veriObjC(nolatency);
@end

@interface CorpusPrivOrderTracker () <CorpusHiddenTrackerProto>
- (uint32_t)clampInternalLots:(uint32_t)raw veriObjC(pure, nolatency);
@end

@implementation CorpusPrivOrderTracker
- (uint32_t)hiddenProtoTag veriObjC(pure, nolatency) {
    return 7u;
}
- (uint32_t)clampInternalLots:(uint32_t)raw {
    uint32_t cap = 1000u;
    return (raw > cap) ? cap : raw;
}
- (void)initWithLots:(uint32_t)lots veriObjC(cold) {
    self->active_lots = [self clampInternalLots:lots];
}
- (uint32_t)addLots:(uint32_t)delta veriObjC(nolatency) {
    self->active_lots = [self clampInternalLots:(self->active_lots + delta)];
    return self->active_lots;
}
@end

veriObjC(nolatency)
uint32_t corpus_leak_private_extension_call(CorpusPrivOrderTracker *tracker, uint32_t raw) {
    if (!tracker) {
        return 0u;
    }
    return [tracker clampInternalLots:raw];
}
