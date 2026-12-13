#include "../HftPollable.h"

@implementation HftPollable
veriObjC(steady_begin);
- (HftPollResult)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency) {
    (void)now;
    (void)budget;
    return vresult_err(HftPollResult, HFT_POLL_ERR_INVALID_STATE);
}
veriObjC(steady_end);
@end
