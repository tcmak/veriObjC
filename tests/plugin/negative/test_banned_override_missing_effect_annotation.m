// Negative plugin test (Task 7f.4 Step 0 — VOBJC-DYN-019):
// Fail-closed override restatement & Liskov effect non-widening rule:
//   1. Subclass @interface / @implementation overriding an annotated base method
//      must explicitly restate the base method's constraint annotations.
//   2. Subclass @implementation-only override omitting `@interface` redeclaration
//      must also explicitly restate the base method's constraint annotations.
//   3. Overrides cannot widen effects (e.g. adding `effect_io` or `cold` absent on base).
//   4. Classes conforming to a @sealed @protocol must restate protocol method annotations.

#include "veriobjc_runtime.h"

veriObjC(sealed)
@protocol PureMetricProtocol
- (uint32_t)computeMetric veriObjC(pure);
@end

__attribute__((objc_root_class))
veriObjC(sealed)
@interface AnnotatedPollableBase {
@public
    uint32_t tag_id;
}
- (uint32_t)poll veriObjC(nolatency);
- (void)tick;
@end

@implementation AnnotatedPollableBase
- (uint32_t)poll veriObjC(nolatency) {
    return self->tag_id;
}
- (void)tick {}
@end

// 1. Subclass redeclares -poll in @interface and @implementation WITHOUT veriObjC(nolatency)
veriObjC(sealed, final)
@interface SilentUnannotatedOverride : AnnotatedPollableBase
- (uint32_t)poll;
@end

@implementation SilentUnannotatedOverride
- (uint32_t)poll {
    return self->tag_id + 1u;
}
@end

// 2. Subclass defines -poll ONLY in @implementation WITHOUT veriObjC(nolatency)
veriObjC(sealed, final)
@interface ImplOnlyUnannotatedOverride : AnnotatedPollableBase
@end

@implementation ImplOnlyUnannotatedOverride
- (uint32_t)poll {
    return self->tag_id + 2u;
}
@end

// 3. Subclass widens base contract by adding `effect_io` on `-poll` and `cold` on `-tick`
veriObjC(sealed, final)
@interface WidenedEffectOverride : AnnotatedPollableBase
- (uint32_t)poll veriObjC(nolatency, effect_io);
- (void)tick veriObjC(cold);
@end

@implementation WidenedEffectOverride
- (uint32_t)poll veriObjC(nolatency, effect_io) {
    return self->tag_id;
}
- (void)tick veriObjC(cold) {}
@end

// 4. Conforming class omits veriObjC(pure) required by PureMetricProtocol
__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface UnannotatedProtocolNode <PureMetricProtocol> {
@public
    uint32_t val;
}
- (uint32_t)computeMetric;
@end

@implementation UnannotatedProtocolNode
- (uint32_t)computeMetric {
    return self->val;
}
@end
