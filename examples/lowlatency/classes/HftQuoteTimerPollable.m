#include "../HftQuoteTimerPollable.h"

@implementation HftQuoteTimerPollable

- (bool)initWithBook:(HftOrderBook *)book_obj ledger:(HftLedger *)ledger_obj veriObjC(cold) {
    if (!book_obj || !ledger_obj) {
        self->book   = (HftOrderBook *)NULL;
        self->ledger = (HftLedger *)NULL;
        return false;
    }
    self->ledger = ledger_obj;
    self->book   = book_obj;
    return true;
}

veriObjC(steady_begin);

- (HftPollResult)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency) {
    if (!self->book || !self->ledger) {
        return vresult_err(HftPollResult, HFT_POLL_ERR_INVALID_STATE);
    }
    uint32_t cap = (budget <= HFT_OO_TIMER_POLL_BUDGET) ? budget : HFT_OO_TIMER_POLL_BUDGET;
    if (cap == 0u) {
        return vresult_ok(HftPollResult, 0u);
    }
    uint64_t expired_order_ids[HFT_OO_TIMER_POLL_BUDGET];
    uint32_t expired_n = 0u;
    if (![self->book pollExpiredAt:now
                       outOrderIds:expired_order_ids
                        maxExpired:cap
                          outCount:&expired_n]) {
        return vresult_err(HftPollResult, HFT_POLL_ERR_INVALID_STATE);
    }
    if (expired_n == 0u) {
        return vresult_ok(HftPollResult, 0u);
    }
    if (![self->ledger hasRoomForRecords:expired_n]) {
        return hft_poll_err_journal_full(0u);
    }
    for (uint32_t i = 0u; i < expired_n; ++i) {
        HftLedgerResult jres = [self->ledger recordTimerExpiry:expired_order_ids[i] at:now];
        if (!vresult_is_ok(jres)) {
            return hft_poll_err_journal_full(i);
        }
        // Satisfy linear vresult consumption (VOBJC-MEM-025); record count (1) unused here.
        (void)vresult_unwrap_checked(jres);

        HftBookOpResult exp_res = [self->book expireOrderId:expired_order_ids[i]];
        if (!vresult_is_ok(exp_res)) {
            return (HftPollResult){ .is_ok = false, .value = i, .err = HFT_POLL_ERR_BOOK_ERROR };
        }
        // Satisfy linear vresult consumption (VOBJC-MEM-025); expiry sentinel (1) unused here.
        (void)vresult_unwrap_checked(exp_res);
    }
    return vresult_ok(HftPollResult, expired_n);
}

veriObjC(steady_end);

@end
