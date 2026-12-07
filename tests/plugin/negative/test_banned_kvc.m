// Negative test: Key-Value Coding / Observation (setValue:forKey:, valueForKey:, addObserver:) is banned
#include "veriobjc_runtime.h"
__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface ConfigRecord
- (void)setValue:(const char *)val forKey:(const char *)key;
@end

void mutate_via_kvc(ConfigRecord * _Nonnull rec) {
    [rec setValue:"100" forKey:"gain"];
}
