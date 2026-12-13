// Negative Plugin Test (Task 7u.8.2 / VOBJC-DYN-021 / LG-014):
// Compile-time enforcement of veriObjC(abstract) on @sealed base classes:
//   1. Concrete @final subclass omitting an inherited veriObjC(abstract) method
//   2. Concrete @final subclass declaring override on @interface but omitting @implementation body
//   3. Base @implementation providing a body for a method declared veriObjC(abstract)
//   4. Misplaced veriObjC(abstract) on @final class, unsealed class, class extension, or C function
//   5. Direct veriobjc_alloc_sealed instantiation of an abstract base or unimplemented intermediate

#include "rt/dispatch.h"
#include "veriobjc_runtime.h"
#include <stdalign.h>
#include <stdint.h>

// 1 & 2 & 5: Valid abstract base + broken subclasses & illegal base allocations
veriObjC(sealed) __attribute__((objc_root_class))
@interface AbsStageRoot
- (uint32_t)evalStage:(uint32_t)x veriObjC(abstract, pure, nolatency);
@end

// Intermediate @sealed subclass leaving -evalStage: unimplemented (still abstract!)
veriObjC(sealed)
@interface AbsIntermediateStage : AbsStageRoot {
@protected
    uint32_t bias;
}
- (uint32_t)readBias veriObjC(pure, nolatency);
@end

@implementation AbsIntermediateStage
- (uint32_t)readBias veriObjC(pure, nolatency) {
    return self->bias;
}
@end

// ILLEGAL #1: @final leaf omits inherited abstract -evalStage:
veriObjC(sealed, final)
@interface MissingOverrideLeaf : AbsIntermediateStage {
@private
    uint32_t scale;
}
- (void)initScale:(uint32_t)s veriObjC(cold);
@end

@implementation MissingOverrideLeaf
- (void)initScale:(uint32_t)s veriObjC(cold) {
    self->bias = 1u;
    self->scale = s;
}
@end

// ILLEGAL #2: @final leaf declares -evalStage: on @interface but omits body in @implementation
veriObjC(sealed, final)
@interface MissingImplBodyLeaf : AbsStageRoot {
@private
    uint32_t addend;
}
- (void)initAddend:(uint32_t)a veriObjC(cold);
- (uint32_t)evalStage:(uint32_t)x veriObjC(pure, nolatency);
@end

@implementation MissingImplBodyLeaf
- (void)initAddend:(uint32_t)a veriObjC(cold) {
    self->addend = a;
}
@end

// ILLEGAL #3: Base @implementation defines a body for veriObjC(abstract) method
veriObjC(sealed) __attribute__((objc_root_class))
@interface AbsBaseWithIllegalBody
- (uint32_t)mustNotHaveBody:(uint32_t)x veriObjC(abstract, pure, nolatency);
@end

@implementation AbsBaseWithIllegalBody
- (uint32_t)mustNotHaveBody:(uint32_t)x veriObjC(pure, nolatency) {
    return x;
}
@end

// ILLEGAL #4a: veriObjC(abstract) on a veriObjC(final) class
veriObjC(sealed, final) __attribute__((objc_root_class))
@interface FinalWithAbstractCls
- (uint32_t)impossibleOverride veriObjC(abstract, pure, nolatency);
@end

// ILLEGAL #4b: veriObjC(abstract) on an unsealed class
__attribute__((objc_root_class))
@interface UnsealedWithAbstractCls
- (uint32_t)unsealedAbstract veriObjC(abstract, pure, nolatency);
@end

// ILLEGAL #4c: veriObjC(abstract) on a private class extension method
veriObjC(sealed) __attribute__((objc_root_class))
@interface ExtWithAbstractCls
- (uint32_t)pubVal veriObjC(pure, nolatency);
@end

@interface ExtWithAbstractCls ()
- (uint32_t)privAbstractHelper veriObjC(abstract, pure, nolatency);
@end

@implementation ExtWithAbstractCls
- (uint32_t)pubVal veriObjC(pure, nolatency) {
    return 1u;
}
@end

// ILLEGAL #4d: veriObjC(abstract) on a C function
veriObjC(abstract, pure, nolatency)
uint32_t illegal_abstract_c_function(uint32_t x) {
    return x;
}

// ILLEGAL #5: Direct veriobjc_alloc_sealed instantiation of abstract root & abstract intermediate
veriObjC(cold)
uint32_t illegal_allocate_abstract_classes(void) {
    alignas(64) uint8_t buf[256];
    struct veriobjc_stack arena;
    veriobjc_stack_init(&arena, buf, sizeof(buf));
    VERIOBJC_SCOPED_STACK(&arena);

    AbsStageRoot *bad_root = veriobjc_alloc_sealed(AbsStageRoot, &arena);
    AbsIntermediateStage *bad_mid = veriobjc_alloc_sealed(AbsIntermediateStage, &arena);
    return (bad_root != (AbsStageRoot *)0 || bad_mid != (AbsIntermediateStage *)0) ? 1u : 0u;
}
