#include "../abstract_sealed_family.h"

@interface SumThresholdPolicy ()
- (uint32_t)clampByte:(uint8_t)b veriObjC(pure, nolatency);
@end

@implementation SumThresholdPolicy

- (void)initWithBias:(uint32_t)bias veriObjC(cold) {
    self->floor_bias = bias;
}

veriObjC(steady_begin);

- (uint32_t)clampByte:(uint8_t)b {
    return ((uint32_t)b > 200u) ? 200u : (uint32_t)b;
}

- (uint32_t)scorePayload:(const uint8_t *)bytes
                     len:(uint32_t)len veriObjC(pure, nolatency) {
    if (!bytes) return self->floor_bias;
    uint32_t acc = self->floor_bias;
    for (uint32_t i = 0u; i < len && i < 64u; ++i) {
        acc += [self clampByte:bytes[i]];
    }
    return acc;
}

veriObjC(steady_end);

@end

@implementation XorFoldPolicy

- (void)initWithSeed:(uint32_t)seed veriObjC(cold) {
    self->seed_mask = seed;
}

veriObjC(steady_begin);

- (uint32_t)scorePayload:(const uint8_t *)bytes
                     len:(uint32_t)len veriObjC(pure, nolatency) {
    if (!bytes) return self->seed_mask;
    uint32_t acc = self->seed_mask;
    for (uint32_t i = 0u; i < len && i < 64u; ++i) {
        acc = ((acc << 1u) | (acc >> 31u)) ^ (uint32_t)bytes[i];
    }
    return acc;
}

veriObjC(steady_end);

@end
