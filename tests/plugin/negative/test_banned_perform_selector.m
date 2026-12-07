// Negative test: performSelector: / performSelector:afterDelay: deferred dynamic dispatch is banned
#include "veriobjc_runtime.h"
__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface CommandActor
- (void)performSelector:(SEL)aSelector;
@end

void deferred_call(CommandActor * _Nonnull actor, SEL sel) {
    [actor performSelector:sel];
}
