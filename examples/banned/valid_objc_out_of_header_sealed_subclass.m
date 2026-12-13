// Ban Corpus Twin (VOBJC-META-017 / Task 7f.6b / LG-016):
// Valid stock GNU23 Objective-C under clang-23 -Werror, but rejected by VeriObjC because
// `CorpusTuLocalRogueCodec` extends header-declared `@sealed` root `CorpusHeaderCodecBase`
// outside `valid_objc_sealed_root_7f6b.h`, breaking multi-TU closed-world ODR visibility.

#include "valid_objc_sealed_root_7f6b.h"

veriObjC(sealed, final)
@interface CorpusTuLocalRogueCodec : CorpusHeaderCodecBase {
@private
    uint32_t salt;
}
- (uint32_t)encodeWord:(uint32_t)w veriObjC(nolatency);
@end

@implementation CorpusHeaderCodecBase
- (uint32_t)encodeWord:(uint32_t)w veriObjC(nolatency) {
    return w ^ self->seed;
}
@end

@implementation CorpusInHeaderCodec
- (uint32_t)encodeWord:(uint32_t)w veriObjC(nolatency) {
    return (w + self->seed) ^ 0x55u;
}
@end

@implementation CorpusTuLocalRogueCodec
- (uint32_t)encodeWord:(uint32_t)w veriObjC(nolatency) {
    return (w ^ self->seed) + self->salt;
}
@end
