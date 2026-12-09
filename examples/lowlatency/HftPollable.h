#pragma once
#include "hft_oo_types.h"

__attribute__((objc_root_class))
veriObjC(sealed)
@interface HftPollable
- (HftPollResult)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency);
@end
