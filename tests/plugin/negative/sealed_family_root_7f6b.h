#pragma once
#include "veriobjc_runtime.h"

// Header-closed @sealed root + legal in-header leaf
__attribute__((objc_root_class))
veriObjC(sealed)
@interface ClosedHeaderRoot {
@protected
    uint32_t bias;
}
- (uint32_t)evalSample:(uint32_t)x veriObjC(nolatency);
@end

veriObjC(sealed, final)
@interface LegalInHeaderLeaf : ClosedHeaderRoot
- (uint32_t)evalSample:(uint32_t)x veriObjC(nolatency);
@end

// Chained @sealed root -> @sealed intermediate in the same header
__attribute__((objc_root_class))
veriObjC(sealed)
@interface ChainedHeaderRoot {
@protected
    uint32_t base_k;
}
- (uint32_t)stepValue:(uint32_t)v veriObjC(nolatency);
@end

veriObjC(sealed)
@interface ChainedHeaderMid : ChainedHeaderRoot {
@protected
    uint32_t mid_k;
}
- (uint32_t)stepValue:(uint32_t)v veriObjC(nolatency);
@end

// Zero-method structural marker root (exempt ONLY while the entire hierarchy has 0 methods)
__attribute__((objc_root_class))
veriObjC(sealed)
@interface MarkerRoot7f6b
@end
