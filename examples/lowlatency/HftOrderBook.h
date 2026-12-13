#pragma once
#include "hft_oo_types.h"

__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface HftOrderBook {
@private
    struct veriobjc_stack *backing_arena;
    HftOoOrderBlocklist    orders;
    HftOoQuoteTimerWheel   timers;
    uint64_t               traded_notional;
    uint32_t               capacity_rejected_adds;
    uint32_t               timer_refused_adds;
    uint32_t               duplicate_id_adds;
    uint32_t               unknown_modify_count;
    uint32_t               unknown_cancel_count;
    uint32_t               unknown_trade_count;
    uint16_t               expired_count;
}
- (bool)initWithArena:(struct veriobjc_stack *)arena
            startTick:(vticks)start_tick veriObjC(cold);

- (HftBookAddResult)addOrder:(struct hft_ev_add_payload)add
                        side:(uint16_t)side
                          at:(vticks)now veriObjC(nolatency);
- (HftBookOpResult)modifyOrder:(struct hft_ev_mod_payload)mod veriObjC(nolatency);
- (HftBookOpResult)cancelOrder:(struct hft_ev_cancel_payload)cancel veriObjC(nolatency);
- (HftBookOpResult)tradeOrder:(struct hft_ev_trade_payload)trade veriObjC(nolatency);
- (HftBookOpResult)expireOrderId:(uint64_t)order_id veriObjC(nolatency);
- (HftBookApplyResult)applyDecodedEvent:(HftDecodedEvent)ev
                                     at:(vticks)now veriObjC(nolatency);

- (uint32_t)rejectedAddCount veriObjC(pure, nolatency);
- (uint32_t)capacityRejectedAddCount veriObjC(pure, nolatency);
- (uint32_t)timerRefusedAddCount veriObjC(pure, nolatency);
- (uint32_t)duplicateIdAddCount veriObjC(pure, nolatency);
- (uint32_t)unknownModifyCount veriObjC(pure, nolatency);
- (uint32_t)unknownCancelCount veriObjC(pure, nolatency);
- (uint32_t)unknownTradeCount veriObjC(pure, nolatency);

- (bool)pollExpiredAt:(vticks)now
          outOrderIds:(uint64_t *)out_ids
           maxExpired:(uint32_t)cap
             outCount:(uint32_t *)out_expired veriObjC(nolatency);
- (bool)computeSnapshot:(struct hft_book_snapshot_v1 *)out_snap veriObjC(nolatency);
- (bool)buildPersistedState:(struct hft_oo_persisted_state *)out_state veriObjC(nolatency);

// Offline replay-only checkpoint restore: intentionally leaves `timer_slot = HFT_TIMER_NONE`
// disarmed because offline replay consumes recorded `HFT_JSRC_TIMER_EXPIRE` journal entries
// rather than re-arming live TTL deadlines (live failover restart requires a v2 expiry schema).
- (bool)restoreFromPersistedState:(const struct hft_oo_persisted_state *)state
                           atTick:(vticks)tick veriObjC(cold);

// Compat-V1 hooks only — delete with `feed_book_pipeline_compat_v1.h` in Tasks 7f.8 / 7f.9:
- (uint32_t)slotCountUsed veriObjC(nolatency);
- (bool)readOrderSlotAt:(uint32_t)idx
               outOrder:(struct hft_book_order *)out_order veriObjC(nolatency);
- (bool)restoreRawOrderSlot:(struct hft_book_order)ord
             tradedNotional:(uint64_t)notional
               expiredCount:(uint16_t)expired veriObjC(cold);
@end
