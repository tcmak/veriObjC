// Negative test: inheritance hierarchy without veriObjC(sealed) is banned
#include "veriobjc_runtime.h"
__attribute__((objc_root_class))
@interface OpenAudioNode
- (void)process;
@end

@interface UnsealedOscillator : OpenAudioNode
- (void)process;
@end
