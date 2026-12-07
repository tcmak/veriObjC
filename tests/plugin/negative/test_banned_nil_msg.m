// Negative test: messaging nil or an unproven __nullable pointer is banned
#include "veriobjc_runtime.h"
__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface SensorNode
- (int)readSample;
@end

int dispatch_on_nullable(SensorNode * _Nullable maybe_node) {
    return [maybe_node readSample];
}
