// Negative test: Objective-C categories violate closed-world dispatch and are banned
#include "veriobjc_runtime.h"
__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface PacketFrame
- (int)length;
@end

@interface PacketFrame (ExtraMutations)
- (int)mutatedLength;
@end
