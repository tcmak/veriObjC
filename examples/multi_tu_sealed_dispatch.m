// multi_tu_sealed_dispatch.m — Task 7f.6b (Header-Closed Multi-TU @sealed/@final Lowering)
// Demonstrates multi-translation-unit static dispatch across `examples/multi_tu_sealed_family.h`
// and `examples/multi_tu/multi_tu_sealed_impl.m`:
//   - `@final` sends (`[xor_stage finalDigest]`) lower to direct external `_i_*` symbol calls
//     retained across `-O2` object compilation without unity `.m` files.
//   - `@sealed` base-pointer sends (`[stage encodeSample:sample]`) synthesize an ODR-identical
//     `LinkOnceODRLinkage` `__veriobjc_dispatch_TelemetryCodecStage__encodeSample_` 16-bit
//     `type_tag` switch covering all header-closed subclasses across TUs (`0` `objc_msgSend`).

#include "multi_tu_sealed_family.h"

veriObjC(steady_begin);

veriObjC(nolatency)
uint32_t run_multi_tu_codec_step(
    TelemetryCodecStage *first_stage,
    TelemetryCodecStage *second_stage,
    XorChecksumCodecStage *digest_owner,
    uint32_t sample
) {
    if (!first_stage || !second_stage || !digest_owner) {
        return 0u;
    }
    uint32_t mid = [first_stage encodeSample:sample];
    uint32_t out = [second_stage encodeSample:mid];
    return out + [digest_owner finalDigest];
}

veriObjC(steady_end);

int run_multi_tu_sealed_demo(void) veriObjC(cold) {
    alignas(64) uint8_t backing[512];
    struct veriobjc_stack arena;
    veriobjc_stack_init(&arena, backing, sizeof(backing));

    DeltaCodecStage *delta = veriobjc_alloc_sealed(DeltaCodecStage, &arena);
    XorChecksumCodecStage *xor_stage = veriobjc_alloc_sealed(XorChecksumCodecStage, &arena);
    if (!delta || !xor_stage) {
        return 1;
    }
    [delta initWithSeed:10u baseline:100u];
    [xor_stage initWithSeed:3u];

    // Step 1: delta(112) = (112 - 100) + 10 = 22
    //         xor(22)    = (22 ^ 3) + 7 = 21 + 7 = 28; digest = (3 << 1) ^ 28 = 6 ^ 28 = 26
    //         sum1       = 28 + 26 = 54
    uint32_t sum1 = run_multi_tu_codec_step(delta, xor_stage, xor_stage, 112u);
    if (sum1 != 54u) {
        return 2;
    }

    // Step 2: delta(120) = (120 - 112) + 10 = 18
    //         xor(18)    = (18 ^ 3) + 7 = 17 + 7 = 24; digest = (26 << 1) ^ 24 = 52 ^ 24 = 44
    //         sum2       = 24 + 44 = 68
    uint32_t sum2 = run_multi_tu_codec_step(delta, xor_stage, xor_stage, 120u);
    return (sum2 == 68u) ? 0 : 3;
}

#ifdef VERIOBJC_EXAMPLE_MAIN
int main(void) veriObjC(cold) {
    return run_multi_tu_sealed_demo();
}
#endif
