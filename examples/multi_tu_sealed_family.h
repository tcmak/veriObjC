#pragma once
#include "veriobjc_runtime.h"
#include <rt/dispatch.h>

// Header-closed @sealed telemetry codec hierarchy (Task 7f.6b / LG-016):
// All @interface declarations in the TelemetryCodecStage family live in this single FileID,
// while @implementation bodies live in a separate translation unit
// (`examples/multi_tu/multi_tu_sealed_impl.m`) and callers live in
// `examples/multi_tu_sealed_dispatch.m`.

__attribute__((objc_root_class))
veriObjC(sealed)
@interface TelemetryCodecStage {
@protected
    uint32_t channel_seed;
}
- (void)initBaseSeed:(uint32_t)seed veriObjC(cold);
- (uint32_t)encodeSample:(uint32_t)raw veriObjC(nolatency);
@end

veriObjC(sealed, final)
@interface DeltaCodecStage : TelemetryCodecStage {
@private
    uint32_t last_sample;
}
- (void)initWithSeed:(uint32_t)seed baseline:(uint32_t)base_sample veriObjC(cold);
- (uint32_t)encodeSample:(uint32_t)raw veriObjC(nolatency);
@end

veriObjC(sealed, final)
@interface XorChecksumCodecStage : TelemetryCodecStage {
@private
    uint32_t rolling_digest;
}
- (void)initWithSeed:(uint32_t)seed veriObjC(cold);
- (uint32_t)encodeSample:(uint32_t)raw veriObjC(nolatency);
- (uint32_t)finalDigest veriObjC(pure, nolatency);
@end
