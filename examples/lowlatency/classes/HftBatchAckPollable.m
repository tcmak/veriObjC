#include "../HftBatchAckPollable.h"

@implementation HftBatchAckPollable

- (bool)initWithAudit:(HftAuditChannel *)audit_obj ledger:(HftLedger *)ledger_obj veriObjC(cold) {
    if (!audit_obj || !ledger_obj) {
        self->audit  = (HftAuditChannel *)NULL;
        self->ledger = (HftLedger *)NULL;
        return false;
    }
    self->ledger = ledger_obj;
    self->audit  = audit_obj;
    return true;
}

veriObjC(steady_begin);

- (HftPollResult)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency) {
    if (!self->audit || !self->ledger) {
        return vresult_err(HftPollResult, HFT_POLL_ERR_INVALID_STATE);
    }
    uint32_t cap = (budget <= HFT_OO_ACK_POLL_BUDGET) ? budget : HFT_OO_ACK_POLL_BUDGET;
    uint32_t pending = [self->audit pendingCompletionCount];
    if (cap == 0u || pending == 0u) {
        return vresult_ok(HftPollResult, 0u);
    }
    if (![self->ledger hasRoomForRecords:1u]) {
        return hft_poll_err_journal_full(0u);
    }
    uint32_t target = (pending <= cap) ? pending : cap;
    if (!vresult_is_ok([self->ledger recordBatchAcks:target at:now])) {
        return hft_poll_err_journal_full(0u);
    }
    struct hft_audit_ack acks[HFT_OO_ACK_POLL_BUDGET];
    uint32_t drained = 0u;
    if (![self->audit pollSteadyCompletions:acks maxItems:target outDrained:&drained]) {
        return vresult_err(HftPollResult, HFT_POLL_ERR_INVALID_STATE);
    }
    return vresult_ok(HftPollResult, drained);
}

veriObjC(steady_end);

@end
