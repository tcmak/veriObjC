// Negative test: conforming to an unsealed @protocol is banned in closed-world dispatch
#include "veriobjc_runtime.h"
@protocol UnsealedStreamProtocol
- (void)flushStream;
@end

__attribute__((objc_root_class))
veriObjC(sealed)
@interface StreamNode <UnsealedStreamProtocol>
- (void)flushStream;
@end
