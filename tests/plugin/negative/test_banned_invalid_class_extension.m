// Negative Plugin Test (Task 7u.8.1 / VOBJC-DYN-020 / LG-015):
// Structural invariants on closed-world anonymous class extensions (@interface Cls ()):
//   1. Out-of-FileID header class extension (invalid_class_extension_header_7u8.h)
//   2. Orphan class extension without @implementation in the TU
//   3. Layout-drifting ivar or protocol conformance added inside @interface Cls ()
//   4. Missing @implementation definition for a declared private extension method
//   5. Redeclaring/shadowing a primary @interface, superclass, or protocol selector
//      inside an anonymous class extension

#include "invalid_class_extension_header_7u8.h"

@implementation HeaderSplitExtCls
- (uint32_t)secretHeaderHelper:(uint32_t)delta {
    return self->count + delta;
}
- (uint32_t)bumpBy:(uint32_t)delta veriObjC(nolatency) {
    self->count = [self secretHeaderHelper:delta];
    return self->count;
}
@end

// 2. Orphan class extension with no @implementation in this TU
veriObjC(sealed, final) __attribute__((objc_root_class))
@interface OrphanNoImplExtCls {
@private
    uint32_t tag;
}
- (uint32_t)currentTag veriObjC(pure, nolatency);
@end

@interface OrphanNoImplExtCls ()
- (uint32_t)orphanSecretHelper veriObjC(pure, nolatency);
@end

// 3. Layout-drifting ivar and hidden protocol conformance inside @interface Cls ()
veriObjC(sealed)
@protocol ExtHiddenProto
- (uint32_t)protoTick veriObjC(pure, nolatency);
@end

veriObjC(sealed, final) __attribute__((objc_root_class))
@interface IvarAndProtoExtCls {
@private
    uint32_t base_slot;
}
- (uint32_t)readSlot veriObjC(pure, nolatency);
@end

@interface IvarAndProtoExtCls () <ExtHiddenProto>
- (uint32_t)privCompute veriObjC(pure, nolatency);
@end

@implementation IvarAndProtoExtCls
- (uint32_t)protoTick veriObjC(pure, nolatency) {
    return self->base_slot;
}
- (uint32_t)privCompute {
    return self->base_slot + 1u;
}
- (uint32_t)readSlot veriObjC(pure, nolatency) {
    return [self privCompute];
}
@end

// 4. Declared private extension method missing from @implementation
veriObjC(sealed, final) __attribute__((objc_root_class))
@interface UnimplMethodExtCls {
@private
    uint32_t val;
}
- (uint32_t)value veriObjC(pure, nolatency);
@end

@interface UnimplMethodExtCls ()
- (uint32_t)missingBodyHelper:(uint32_t)x veriObjC(pure, nolatency);
@end

@implementation UnimplMethodExtCls
- (uint32_t)value veriObjC(pure, nolatency) {
    return self->val;
}
@end

// 5. Shadowing/redeclaring a superclass or primary @interface selector in @interface Cls ()
veriObjC(sealed) __attribute__((objc_root_class))
@interface ShadowBaseExtCls {
@private
    uint32_t scale;
}
- (uint32_t)evalStep:(uint32_t)x veriObjC(pure, nolatency);
@end

veriObjC(sealed, final)
@interface ShadowSubExtCls : ShadowBaseExtCls {
@private
    uint32_t bias;
}
- (uint32_t)ownPublicStep:(uint32_t)x veriObjC(pure, nolatency);
@end

@interface ShadowSubExtCls ()
- (uint32_t)evalStep:(uint32_t)x veriObjC(pure, nolatency);
- (uint32_t)ownPublicStep:(uint32_t)x veriObjC(pure, nolatency);
@end

@implementation ShadowBaseExtCls
- (uint32_t)evalStep:(uint32_t)x veriObjC(pure, nolatency) {
    return x + self->scale;
}
@end

@implementation ShadowSubExtCls
- (uint32_t)evalStep:(uint32_t)x veriObjC(pure, nolatency) {
    return x + self->bias;
}
- (uint32_t)ownPublicStep:(uint32_t)x veriObjC(pure, nolatency) {
    return x + self->bias + 1u;
}
@end
