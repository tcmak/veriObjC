#pragma once
#include "sealed_family_root_7f6b.h"

// Case 1: Out-of-header .h subclass of ClosedHeaderRoot (different FileID!)
veriObjC(sealed, final)
@interface RogueCrossHeaderLeaf : ClosedHeaderRoot
- (uint32_t)evalSample:(uint32_t)x veriObjC(nolatency);
@end

// Case 3: Chained @sealed escape outside ChainedHeaderRoot's FileID!
veriObjC(sealed, final)
@interface RogueChainedLeaf : ChainedHeaderMid
- (uint32_t)stepValue:(uint32_t)v veriObjC(nolatency);
@end
