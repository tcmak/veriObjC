#include "../HftPollableRunloop.h"

@implementation HftPollableRunloop

- (void)initAtTick:(vticks)start_tick veriObjC(cold) {
    for (uint32_t i = 0u; i < HFT_OO_POLLABLE_COUNT; ++i) {
        self->slots[i]   = (HftPollable *)NULL;
        self->budgets[i] = 0u;
    }
    self->count          = 0u;
    self->last_step_tick = start_tick;
    self->step_seq       = 0ULL;
}

- (bool)registerPollable:(HftPollable *)pollable budget:(uint32_t)budget veriObjC(cold) {
    if (!pollable || budget == 0u || budget > VRUNLOOP_LMAX_CAP ||
        self->count >= HFT_OO_POLLABLE_COUNT) {
        return false;
    }
    self->slots[self->count]   = pollable;
    self->budgets[self->count] = budget;
    self->count += 1u;
    return true;
}

- (HftStepResult)stepAt:(vticks)now
                  trace:(struct vrunloop_step_result *)out_trace veriObjC(nolatency) {
    if (vticks_lt(now, self->last_step_tick)) {
        return vresult_err(HftStepResult, HFT_STEP_ERR_CLOCK_REGRESSION);
    }

    HftPollableSpan pollables = vspan_from_array(HftPollableSpan, self->slots);
    uint32_t total_work = 0u;
    for (size_t i = 0u; i < (size_t)self->count && i < pollables.len; ++i) {
        HftPollable **p_slot = vspan_at(&pollables, i);
        uint32_t budget = self->budgets[i];
        HftPollResult res = [*p_slot poll:now budget:budget];
        if (vresult_is_ok(res)) {
            uint32_t work = vresult_unwrap_checked(res);
            if (work > budget) {
                return vresult_err(HftStepResult, HFT_STEP_ERR_BUDGET_EXCEEDED);
            }
            total_work += work;
        } else {
            return vresult_err(HftStepResult, res.err);
        }
    }

    self->last_step_tick = now;
    self->step_seq += 1ULL;
    if (out_trace) {
        *out_trace = (struct vrunloop_step_result){
            .tick           = now,
            .step_seq       = self->step_seq,
            .pollable_count = self->count,
            .total_work     = total_work
        };
    }
    return vresult_ok(HftStepResult, total_work);
}

@end
