#pragma once
#include "HftOrderBook.h"
#include "HftLedger.h"
#include "HftAuditChannel.h"
#include "HftQuoteTimerPollable.h"
#include "HftMarketDataRxPollable.h"
#include "HftBatchAckPollable.h"
#include "HftPollableRunloop.h"

@class HftFeedPipeline;

struct hft_oo_pipeline_parts {
    HftFeedPipeline         *pipeline;
    struct veriobjc_stack   *steady_arena;
    HftOrderBook            *book;
    HftLedger               *ledger;
    HftAuditChannel         *audit;
    HftPollableRunloop      *runloop;
    HftQuoteTimerPollable   *timer_poll;
    HftMarketDataRxPollable *rx_poll;
    HftBatchAckPollable     *ack_poll;
};

__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface HftFeedPipeline {
@private
    VClock                    *clock_obj;
    struct sys0_clock_cal      clock_cal;
    vcore_set                  core_cap;
    varena_cap                 arena_cap;
    vmap_cap                   map_cap;

    HftOrderBook              *book;
    HftLedger                 *ledger;
    HftAuditChannel           *audit;
    HftPollableRunloop        *runloop;
    HftMarketDataRxPollable   *rx_poll;
}
- (bool)bootWithParts:(struct hft_oo_pipeline_parts)parts
                clock:(VClock *)clock_ptr
             arenaCap:(varena_cap)boot_arena_cap
         initialTicks:(uint64_t)initial_ticks veriObjC(cold, effect_io);

- (HftStepResult)enqueueWireFrame:(struct hft_wire_frame)frame veriObjC(nolatency);
- (HftStepResult)stepSteady veriObjC(nolatency);
- (HftStepResult)hotStep:(struct hft_wire_frame)wire_msg veriObjC(nolatency);

- (uint32_t)rejectedAddCount veriObjC(nolatency);
- (uint32_t)capacityRejectedAddCount veriObjC(nolatency);
- (uint32_t)timerRefusedAddCount veriObjC(nolatency);
- (uint32_t)unknownModifyCount veriObjC(nolatency);
- (uint32_t)unknownCancelCount veriObjC(nolatency);
- (uint32_t)unknownTradeCount veriObjC(nolatency);
- (uint32_t)droppedTobTickCount veriObjC(nolatency);
- (uint64_t)coldPersistedLots veriObjC(pure, nolatency);

- (bool)capturePersistedState:(struct hft_oo_persisted_state *)out_state veriObjC(nolatency);
- (bool)computeSnapshot:(struct hft_book_snapshot_v1 *)out_snap veriObjC(nolatency);
- (bool)serializeStateVobj:(void *)out_buf
                       cap:(size_t)out_cap
                   written:(size_t *)out_written veriObjC(nolatency);
- (bool)markCheckpointSteady:(void *)out_state_vobj
                         cap:(size_t)out_cap
                     written:(size_t *)out_written
                         seq:(uint64_t *)out_checkpoint_seq veriObjC(nolatency);
- (bool)exportJournalVobj:(void *)out_buf
                      cap:(size_t)out_cap
                  written:(size_t *)out_written veriObjC(nolatency);
- (bool)drainColdAuditWithWait:(struct hft_oo_cold_wait_config *)wait_cfg
                    outDrained:(uint32_t *)out_drained veriObjC(cold, effect_io, effect_blocking);
- (bool)drainColdAuditOnce:(uint32_t *)out_drained veriObjC(cold, effect_io, effect_blocking);

// Compat-V1 hooks only — delete with `feed_book_pipeline_compat_v1.h` in Tasks 7f.8 / 7f.9:
- (HftOrderBook *)orderBook veriObjC(pure, nolatency);
- (HftLedger *)eventLedger veriObjC(pure, nolatency);
- (vticks)currentClockTicks veriObjC(nolatency);
@end

veriObjC(cold, effect_io)
static inline HftFeedPipeline *hft_oo_create_pipeline(
    struct veriobjc_stack *steady_arena_ptr,
    varena_cap boot_arena_cap,
    VClock *clock_ptr,
    uint64_t initial_ticks
);
