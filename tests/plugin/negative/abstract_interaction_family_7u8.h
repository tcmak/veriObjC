#ifndef ABSTRACT_INTERACTION_FAMILY_7U8_H
#define ABSTRACT_INTERACTION_FAMILY_7U8_H

#include "rt/dispatch.h"
#include "veriobjc_runtime.h"
#include <stdint.h>

veriObjC(sealed) __attribute__((objc_root_class))
@interface InteractionAbstractRoot
- (uint32_t)runTick:(uint32_t)tick veriObjC(abstract, nolatency);
@end

veriObjC(sealed, final)
@interface InteractionCleanLeaf : InteractionAbstractRoot {
@private
    uint32_t offset;
}
- (void)initOffset:(uint32_t)off veriObjC(cold);
- (uint32_t)runTick:(uint32_t)tick veriObjC(nolatency);
@end

veriObjC(sealed, final)
@interface InteractionBlockingLeaf : InteractionAbstractRoot {
@private
    uint32_t delay_us;
}
- (void)initDelay:(uint32_t)d veriObjC(cold);
- (uint32_t)runTick:(uint32_t)tick veriObjC(nolatency);
@end

#endif /* ABSTRACT_INTERACTION_FAMILY_7U8_H */
