#pragma once
#include "veriobjc_runtime.h"

__attribute__((objc_root_class))
veriObjC(sealed)
@interface CorpusHeaderCodecBase {
@protected
    uint32_t seed;
}
- (uint32_t)encodeWord:(uint32_t)w veriObjC(nolatency);
@end

veriObjC(sealed, final)
@interface CorpusInHeaderCodec : CorpusHeaderCodecBase
- (uint32_t)encodeWord:(uint32_t)w veriObjC(nolatency);
@end
