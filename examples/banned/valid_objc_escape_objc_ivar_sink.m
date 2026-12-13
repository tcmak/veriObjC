// Valid stock Objective-C corpus file (Task 7f.6 #7 / LG-012 — VOBJC-MEM-001):
// Compiles cleanly under plain Clang 23 (-Werror), rejected by VeriObjC because an
// inner `VERIOBJC_SCOPED_STACK` pointer escapes into `self->stashed` and `[self savePtr:]`.
#include "veriobjc_runtime.h"
#include "rt/dispatch.h"

__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface CorpusIvarSink {
@private
    int32_t *stashed;
}
- (void)savePtr:(int32_t *)p veriObjC(nolatency);
- (void)leakScoped:(struct veriobjc_stack *)stack veriObjC(nolatency);
@end

@implementation CorpusIvarSink

- (void)savePtr:(int32_t *)p veriObjC(nolatency) {
    self->stashed = p;
}

- (void)leakScoped:(struct veriobjc_stack *)stack veriObjC(nolatency) {
    if (!stack) return;
    VERIOBJC_SCOPED_STACK(stack);
    int32_t *scratch = (int32_t *)veriobjc_stack_alloc(stack, sizeof(int32_t));
    self->stashed = scratch;
    [self savePtr:scratch];
}

@end
