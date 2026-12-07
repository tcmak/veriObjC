// Negative test: @dynamic properties are banned in closed-world VeriObjC
#include "veriobjc_runtime.h"
__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface DynamicTelemetry
@property (nonatomic, assign) int sampleRate;
@end

@implementation DynamicTelemetry
@dynamic sampleRate;
@end
