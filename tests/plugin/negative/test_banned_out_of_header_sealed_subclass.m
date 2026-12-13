// Negative plugin test for Task 7f.6b (VOBJC-META-017 — Same-FileID @sealed families):
//   Case 1: Out-of-header .h subclass (`RogueCrossHeaderLeaf : ClosedHeaderRoot`)
//   Case 2: TU-local .m subclass of header-declared @sealed base (`RogueTuLocalLeaf : ClosedHeaderRoot`)
//   Case 3: Chained @sealed out-of-header subclass (`RogueChainedLeaf : ChainedHeaderMid`)
//   Case 4: Method-bearing subclass (`MethodBearingMarkerSub : MarkerRoot7f6b`) revoking the
//           compiler-derived zero-method marker exemption.

#include "sealed_family_rogue_sub_7f6b.h"

// Legal control: zero-method marker subclass of zero-method marker root would be exempt if no
// class in the MarkerRoot7f6b hierarchy declared any method; Case 4 below adds a method,
// revoking the exemption for the hierarchy!
veriObjC(sealed, final)
@interface RogueTuLocalLeaf : ClosedHeaderRoot {
@private
    uint32_t sneaky_factor;
}
- (uint32_t)evalSample:(uint32_t)x veriObjC(nolatency);
@end

veriObjC(sealed, final)
@interface MethodBearingMarkerSub : MarkerRoot7f6b {
@private
    uint32_t tag_val;
}
- (uint32_t)sneakyEval veriObjC(nolatency);
@end
