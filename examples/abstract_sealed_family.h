#ifndef VERIOBJC_EXAMPLE_ABSTRACT_SEALED_FAMILY_H
#define VERIOBJC_EXAMPLE_ABSTRACT_SEALED_FAMILY_H

#include "rt/dispatch.h"
#include "veriobjc_runtime.h"
#include <stdint.h>

// Header-closed @sealed family with a purely abstract root (Task 7u.8.2 / LG-014 + VOBJC-META-017):
// AbstractPacketPolicy has NO @implementation anywhere; separately compiled .m TUs emit
// ODR-identical LinkOnceODRLinkage __veriobjc_dispatch_AbstractPacketPolicy__scorePayload_len_
// tag-switches with zero undefined _i_AbstractPacketPolicy__* symbol references.

veriObjC(sealed) __attribute__((objc_root_class))
@interface AbstractPacketPolicy
- (uint32_t)scorePayload:(const uint8_t *)bytes
                     len:(uint32_t)len veriObjC(abstract, pure, nolatency);
@end

veriObjC(sealed, final)
@interface SumThresholdPolicy : AbstractPacketPolicy {
@private
    uint32_t floor_bias;
}
- (void)initWithBias:(uint32_t)bias veriObjC(cold);
- (uint32_t)scorePayload:(const uint8_t *)bytes
                     len:(uint32_t)len veriObjC(pure, nolatency);
@end

veriObjC(sealed, final)
@interface XorFoldPolicy : AbstractPacketPolicy {
@private
    uint32_t seed_mask;
}
- (void)initWithSeed:(uint32_t)seed veriObjC(cold);
- (uint32_t)scorePayload:(const uint8_t *)bytes
                     len:(uint32_t)len veriObjC(pure, nolatency);
@end

#endif /* VERIOBJC_EXAMPLE_ABSTRACT_SEALED_FAMILY_H */
