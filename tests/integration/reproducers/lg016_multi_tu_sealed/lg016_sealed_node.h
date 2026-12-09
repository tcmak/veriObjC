#ifndef VERIOBJC_TEST_LG016_SEALED_NODE_H
#define VERIOBJC_TEST_LG016_SEALED_NODE_H

#include <stdint.h>
#include "veriobjc_runtime.h"
#include "rt/dispatch.h"

veriObjC(sealed)
@interface Lg016BaseNode {
@private
    uint32_t base_bias;
}
- (void)initBase:(uint32_t)bias veriObjC(cold);
- (uint32_t)evalPoly:(uint32_t)x veriObjC(nolatency);
@end

veriObjC(sealed, final)
@interface Lg016LeafNode : Lg016BaseNode {
@private
    uint32_t scale;
}
- (void)initWithBias:(uint32_t)bias scale:(uint32_t)s veriObjC(cold);
- (uint32_t)evalDirect:(uint32_t)x veriObjC(nolatency);
- (uint32_t)evalPoly:(uint32_t)x veriObjC(nolatency);
@end

#endif /* VERIOBJC_TEST_LG016_SEALED_NODE_H */
