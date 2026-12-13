#ifndef INVALID_CLASS_EXTENSION_HEADER_7U8_H
#define INVALID_CLASS_EXTENSION_HEADER_7U8_H

#include "rt/dispatch.h"
#include "veriobjc_runtime.h"
#include <stdint.h>

veriObjC(sealed, final) __attribute__((objc_root_class))
@interface HeaderSplitExtCls {
@private
    uint32_t count;
}
- (uint32_t)bumpBy:(uint32_t)delta veriObjC(nolatency);
@end

// ILLEGAL (VOBJC-DYN-020 #1): anonymous class extension declared in a header
// (different FileID from @implementation HeaderSplitExtCls in the .m file)
@interface HeaderSplitExtCls ()
- (uint32_t)secretHeaderHelper:(uint32_t)delta veriObjC(pure, nolatency);
@end

#endif /* INVALID_CLASS_EXTENSION_HEADER_7U8_H */
