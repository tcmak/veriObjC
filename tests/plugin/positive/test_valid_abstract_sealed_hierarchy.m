// Positive Plugin Test (Task 7u.8.2 / LG-014):
// Compile-time veriObjC(abstract) methods on @sealed base classes:
//   - Bodyless @sealed abstract root (no @implementation required for purely abstract root)
//   - Multi-level hierarchy (abstract root -> partially concrete intermediate -> @final leaves)
//   - Single-leaf abstract base dispatch
//   - Composed with @interface Cls () private methods (7u.8.1), steady_begin..steady_end,
//     and --opaque-report / --effects-report zero-hazard verification

#include "rt/dispatch.h"
#include "veriobjc_runtime.h"
#include <stdalign.h>
#include <stdint.h>

// 1. Purely abstract @sealed root with zero @implementation block
veriObjC(sealed) __attribute__((objc_root_class))
@interface AbsMetricNode
- (uint32_t)evalMetric:(uint32_t)sample veriObjC(abstract, pure, nolatency);
@end

// Intermediate @sealed class providing shared concrete helper while keeping -evalMetric: abstract
veriObjC(sealed)
@interface AbsScaledMetricNode : AbsMetricNode {
@protected
    uint32_t shift_bits;
}
- (uint32_t)applyShift:(uint32_t)v veriObjC(pure, nolatency);
@end

@implementation AbsScaledMetricNode
- (uint32_t)applyShift:(uint32_t)v veriObjC(pure, nolatency) {
    return v << (self->shift_bits & 7u);
}
@end

veriObjC(sealed, final)
@interface AddScaledMetricLeaf : AbsScaledMetricNode {
@private
    uint32_t bias;
}
- (void)initShift:(uint32_t)sh bias:(uint32_t)b veriObjC(cold);
- (uint32_t)evalMetric:(uint32_t)sample veriObjC(pure, nolatency);
@end

veriObjC(sealed, final)
@interface XorMetricLeaf : AbsMetricNode {
@private
    uint32_t mask;
}
- (void)initMask:(uint32_t)m veriObjC(cold);
- (uint32_t)evalMetric:(uint32_t)sample veriObjC(pure, nolatency);
@end

@interface AddScaledMetricLeaf ()
- (uint32_t)clampBias:(uint32_t)b veriObjC(pure, nolatency);
@end

@implementation AddScaledMetricLeaf
- (uint32_t)clampBias:(uint32_t)b {
    return (b > 1000u) ? 1000u : b;
}
- (void)initShift:(uint32_t)sh bias:(uint32_t)b veriObjC(cold) {
    self->shift_bits = sh;
    self->bias = [self clampBias:b];
}
veriObjC(steady_begin);
- (uint32_t)evalMetric:(uint32_t)sample veriObjC(pure, nolatency) {
    return [self applyShift:sample] + self->bias;
}
veriObjC(steady_end);
@end

@implementation XorMetricLeaf
- (void)initMask:(uint32_t)m veriObjC(cold) {
    self->mask = m;
}
veriObjC(steady_begin);
- (uint32_t)evalMetric:(uint32_t)sample veriObjC(pure, nolatency) {
    return sample ^ self->mask;
}
veriObjC(steady_end);
@end

// 2. Single-leaf abstract @sealed base (verifies UniqueSyms == 1 && BaseDefaultSym.empty() lowering)
veriObjC(sealed) __attribute__((objc_root_class))
@interface SingleLeafAbsCodec
- (uint32_t)decodeWord:(uint32_t)w veriObjC(abstract, pure, nolatency);
@end

veriObjC(sealed, final)
@interface OnlyConcreteCodec : SingleLeafAbsCodec {
@private
    uint32_t key;
}
- (void)initKey:(uint32_t)k veriObjC(cold);
- (uint32_t)decodeWord:(uint32_t)w veriObjC(pure, nolatency);
@end

@implementation OnlyConcreteCodec
- (void)initKey:(uint32_t)k veriObjC(cold) {
    self->key = k;
}
- (uint32_t)decodeWord:(uint32_t)w veriObjC(pure, nolatency) {
    return w ^ self->key;
}
@end

veriObjC(steady_begin);
veriObjC(pure, nolatency)
uint32_t eval_abstract_pair_steady(
    AbsMetricNode *n0,
    AbsMetricNode *n1,
    SingleLeafAbsCodec *codec,
    uint32_t raw
) {
    if (!n0 || !n1 || !codec) return 0u;
    uint32_t decoded = [codec decodeWord:raw];
    return [n0 evalMetric:decoded] + [n1 evalMetric:decoded];
}
veriObjC(steady_end);

veriObjC(cold)
uint32_t run_abstract_hierarchy_probe(void) {
    alignas(64) uint8_t buf[512];
    struct veriobjc_stack arena;
    veriobjc_stack_init(&arena, buf, sizeof(buf));
    VERIOBJC_SCOPED_STACK(&arena);

    AddScaledMetricLeaf *a = veriobjc_alloc_sealed(AddScaledMetricLeaf, &arena);
    XorMetricLeaf *b = veriobjc_alloc_sealed(XorMetricLeaf, &arena);
    OnlyConcreteCodec *c = veriobjc_alloc_sealed(OnlyConcreteCodec, &arena);
    if (!a || !b || !c) return 0u;

    [a initShift:1u bias:5u];
    [b initMask:0x0Fu];
    [c initKey:0x03u];

    return eval_abstract_pair_steady(a, b, c, 0x0Bu);
}
