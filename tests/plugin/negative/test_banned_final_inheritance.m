// Negative test: inheriting from a class marked veriObjC(final) is banned
#include "veriobjc_runtime.h"
__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface FinalCodec
- (void)encode;
@end

veriObjC(sealed)
@interface IllegalSubCodec : FinalCodec
- (void)encode;
@end
