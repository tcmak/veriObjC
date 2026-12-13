// multi_tu_sealed_impl.m — Task 7f.6b companion implementation TU
// Compiled as a standalone -O2 object file (`multi_tu_sealed_impl.o`) and linked with
// `examples/multi_tu_sealed_dispatch.o` without `-lobjc` or unity-#include workarounds.

#include "../multi_tu_sealed_family.h"

@implementation TelemetryCodecStage
- (void)initBaseSeed:(uint32_t)seed veriObjC(cold) {
    self->channel_seed = seed;
}

veriObjC(steady_begin);
- (uint32_t)encodeSample:(uint32_t)raw veriObjC(nolatency) {
    return raw ^ self->channel_seed;
}
veriObjC(steady_end);
@end

@implementation DeltaCodecStage
- (void)initWithSeed:(uint32_t)seed baseline:(uint32_t)base_sample veriObjC(cold) {
    [self initBaseSeed:seed];
    self->last_sample = base_sample;
}

veriObjC(steady_begin);
- (uint32_t)encodeSample:(uint32_t)raw veriObjC(nolatency) {
    uint32_t delta = raw - self->last_sample;
    self->last_sample = raw;
    return delta + self->channel_seed;
}
veriObjC(steady_end);
@end

@implementation XorChecksumCodecStage
- (void)initWithSeed:(uint32_t)seed veriObjC(cold) {
    [self initBaseSeed:seed];
    self->rolling_digest = seed;
}

veriObjC(steady_begin);
- (uint32_t)encodeSample:(uint32_t)raw veriObjC(nolatency) {
    uint32_t encoded = (raw ^ self->channel_seed) + 7u;
    self->rolling_digest = (self->rolling_digest << 1u) ^ encoded;
    return encoded;
}

- (uint32_t)finalDigest veriObjC(pure, nolatency) {
    return self->rolling_digest;
}
veriObjC(steady_end);
@end
