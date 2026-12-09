#include "lg016_sealed_node.h"

@implementation Lg016BaseNode
- (void)initBase:(uint32_t)bias veriObjC(cold) {
    self->base_bias = bias;
}
- (uint32_t)evalPoly:(uint32_t)x veriObjC(nolatency) {
    return x + self->base_bias;
}
@end

@implementation Lg016LeafNode
- (void)initWithBias:(uint32_t)bias scale:(uint32_t)s veriObjC(cold) {
    [self initBase:bias];
    self->scale = s;
}
- (uint32_t)evalDirect:(uint32_t)x veriObjC(nolatency) {
    return (x * self->scale);
}
- (uint32_t)evalPoly:(uint32_t)x veriObjC(nolatency) {
    return (x * self->scale) + 1u;
}
@end
