#pragma once
#include "HftPollable.h"

vspan_def(HftPollableSpan, HftPollable *);

__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface HftPollableRunloop {
@private
    HftPollable *slots[HFT_OO_POLLABLE_COUNT];
    uint32_t     budgets[HFT_OO_POLLABLE_COUNT];
    uint32_t     count;
    vticks       last_step_tick;
    uint64_t     step_seq;
}
- (void)initAtTick:(vticks)start_tick veriObjC(cold);
- (bool)registerPollable:(HftPollable *)pollable budget:(uint32_t)budget veriObjC(cold);
- (HftStepResult)stepAt:(vticks)now
                  trace:(struct vrunloop_step_result *)out_trace veriObjC(nolatency);
@end
