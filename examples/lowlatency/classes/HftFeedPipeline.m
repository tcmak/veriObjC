#include "../HftFeedPipeline.h"

@implementation HftFeedPipeline

- (bool)bootWithParts:(struct hft_oo_pipeline_parts)parts
                clock:(VClock *)clock_ptr
             arenaCap:(varena_cap)boot_arena_cap
         initialTicks:(uint64_t)initial_ticks veriObjC(cold, effect_io) {
    self->runloop = (HftPollableRunloop *)NULL;
    if (!clock_ptr || !parts.steady_arena || !parts.book || !parts.ledger ||
        !parts.audit || !parts.runloop || !parts.timer_poll || !parts.rx_poll || !parts.ack_poll) {
        return false;
    }

    vticks start_vt = { .raw = initial_ticks };
    if (!sys0_clock_cal_init(&self->clock_cal, HFT_OO_REF_CLOCK_HZ, start_vt)) {
        return false;
    }

    self->core_cap  = sys0_boot_reserve_cores(HFT_OO_BOOT_CORE_MASK, 0u);
    self->arena_cap = boot_arena_cap;
    self->map_cap   = sys0_boot_map_from_arena(
        self->arena_cap, SYS0_MAP_FLAG_READ | SYS0_MAP_FLAG_WRITE | SYS0_MAP_FLAG_PINNED);

    if (!sys0_core_set_is_valid(self->core_cap) ||
        !sys0_arena_cap_is_valid(self->arena_cap) ||
        !sys0_map_cap_is_valid(self->map_cap)) {
        return false;
    }

    if (![parts.book initWithArena:parts.steady_arena startTick:start_vt] ||
        ![parts.audit initChannel] ||
        ![parts.ledger initAtTick:start_vt] ||
        ![parts.runloop initAtTick:start_vt]) {
        return false;
    }

    if (![parts.timer_poll initWithBook:parts.book ledger:parts.ledger] ||
        ![parts.rx_poll initWithBook:parts.book ledger:parts.ledger audit:parts.audit] ||
        ![parts.ack_poll initWithAudit:parts.audit ledger:parts.ledger]) {
        return false;
    }
    if (![parts.runloop registerPollable:parts.timer_poll budget:HFT_OO_TIMER_POLL_BUDGET] ||
        ![parts.runloop registerPollable:parts.rx_poll budget:HFT_OO_RX_POLL_BUDGET] ||
        ![parts.runloop registerPollable:parts.ack_poll budget:HFT_OO_ACK_POLL_BUDGET]) {
        return false;
    }

    self->clock_obj = clock_ptr;
    self->book      = parts.book;
    self->ledger    = parts.ledger;
    self->audit     = parts.audit;
    self->rx_poll   = parts.rx_poll;
    self->runloop   = parts.runloop;
    return true;
}

veriObjC(steady_begin);

- (HftStepResult)enqueueWireFrame:(struct hft_wire_frame)frame veriObjC(nolatency) {
    if (!self->rx_poll) {
        return vresult_err(HftStepResult, HFT_POLL_ERR_INVALID_STATE);
    }
    return [self->rx_poll enqueueWireFrame:frame];
}

- (HftStepResult)stepSteady veriObjC(nolatency) {
    if (!self->runloop || !self->clock_obj) {
        return vresult_err(HftStepResult, HFT_POLL_ERR_INVALID_STATE);
    }
    return [self->runloop stepAt:[self->clock_obj now]
                           trace:(struct vrunloop_step_result *)NULL];
}

- (HftStepResult)hotStep:(struct hft_wire_frame)wire_msg veriObjC(nolatency) {
    HftStepResult enq = [self enqueueWireFrame:wire_msg];
    if (vresult_is_ok(enq)) {
        // Satisfy linear vresult consumption (VOBJC-MEM-025); enqueue count unused before stepSteady.
        (void)vresult_unwrap_checked(enq);
        return [self stepSteady];
    }
    return enq;
}

- (uint32_t)rejectedAddCount veriObjC(nolatency) {
    return self->book ? [self->book rejectedAddCount] : 0u;
}

- (uint32_t)capacityRejectedAddCount veriObjC(nolatency) {
    return self->book ? [self->book capacityRejectedAddCount] : 0u;
}

- (uint32_t)timerRefusedAddCount veriObjC(nolatency) {
    return self->book ? [self->book timerRefusedAddCount] : 0u;
}

- (uint32_t)unknownModifyCount veriObjC(nolatency) {
    return self->book ? [self->book unknownModifyCount] : 0u;
}

- (uint32_t)unknownCancelCount veriObjC(nolatency) {
    return self->book ? [self->book unknownCancelCount] : 0u;
}

- (uint32_t)unknownTradeCount veriObjC(nolatency) {
    return self->book ? [self->book unknownTradeCount] : 0u;
}

- (uint32_t)droppedTobTickCount veriObjC(nolatency) {
    return self->rx_poll ? [self->rx_poll droppedTobTickCount] : 0u;
}

- (uint64_t)coldPersistedLots veriObjC(pure, nolatency) {
    return self->audit ? [self->audit coldPersistedLots] : 0ULL;
}

- (HftOrderBook *)orderBook veriObjC(pure, nolatency) {
    return self->book;
}

- (HftLedger *)eventLedger veriObjC(pure, nolatency) {
    return self->ledger;
}

- (vticks)currentClockTicks veriObjC(nolatency) {
    return self->clock_obj ? [self->clock_obj now] : (vticks){ .raw = 0ULL };
}

veriObjC(nolatency)
static inline void hft_pipeline_stamp_ledger_summary_(
    HftLedger *ledger,
    struct hft_book_snapshot_v1 *summary
) {
    summary->last_tick     = [ledger lastEventTick];
    summary->acked_batches = [ledger ackedBatches];
}

- (bool)capturePersistedState:(struct hft_oo_persisted_state *)out_state veriObjC(nolatency) {
    if (!out_state || !self->runloop || !self->book || !self->ledger) {
        return false;
    }
    if (![self->book buildPersistedState:out_state]) {
        return false;
    }
    hft_pipeline_stamp_ledger_summary_(self->ledger, &out_state->summary);
    return true;
}

- (bool)computeSnapshot:(struct hft_book_snapshot_v1 *)out_snap veriObjC(nolatency) {
    if (!out_snap || !self->runloop || !self->book || !self->ledger) {
        return false;
    }
    if (![self->book computeSnapshot:out_snap]) {
        return false;
    }
    hft_pipeline_stamp_ledger_summary_(self->ledger, out_snap);
    return true;
}

- (bool)serializeStateVobj:(void *)out_buf
                       cap:(size_t)out_cap
                   written:(size_t *)out_written veriObjC(nolatency) {
    if (!out_buf || !out_written) {
        return false;
    }
    struct hft_oo_persisted_state st;
    if (![self capturePersistedState:&st]) {
        return false;
    }
    *out_written = veriobjc_to_bytes(
        &st, (uint32_t)sizeof(st), HFT_OO_SCHEMA_VERSION,
        HFT_OO_BOOK_SNAPSHOT_TAG, out_buf, out_cap);
    return *out_written > 0u;
}

- (bool)markCheckpointSteady:(void *)out_state_vobj
                         cap:(size_t)out_cap
                     written:(size_t *)out_written
                         seq:(uint64_t *)out_checkpoint_seq veriObjC(nolatency) {
    if (!out_state_vobj || !out_written || !self->ledger || !self->clock_obj) {
        return false;
    }
    struct hft_oo_persisted_state st;
    if (![self capturePersistedState:&st]) {
        return false;
    }
    return [self->ledger markCheckpoint:(struct hft_ledger_checkpoint_req){
                                            .payload       = &st,
                                            .payload_bytes = (uint32_t)sizeof(st),
                                            .type_tag      = HFT_OO_BOOK_SNAPSHOT_TAG,
                                            .at_tick       = [self->clock_obj now]
                                        }
                                 output:(struct hft_ledger_checkpoint_out){
                                            .buf     = out_state_vobj,
                                            .cap     = out_cap,
                                            .written = out_written,
                                            .seq     = out_checkpoint_seq
                                        }];
}

- (bool)exportJournalVobj:(void *)out_buf
                      cap:(size_t)out_cap
                  written:(size_t *)out_written veriObjC(nolatency) {
    if (!out_buf || !out_written || !self->runloop || !self->ledger) {
        return false;
    }
    return [self->ledger exportJournalVobj:out_buf cap:out_cap written:out_written];
}

veriObjC(steady_end);

- (bool)drainColdAuditWithWait:(struct hft_oo_cold_wait_config *)wait_cfg
                    outDrained:(uint32_t *)out_drained veriObjC(cold, effect_io, effect_blocking) {
    if (!out_drained || !self->runloop || !self->audit) {
        return false;
    }
    return [self->audit drainColdWithWait:wait_cfg outDrained:out_drained];
}

- (bool)drainColdAuditOnce:(uint32_t *)out_drained veriObjC(cold, effect_io, effect_blocking) {
    return [self drainColdAuditWithWait:(struct hft_oo_cold_wait_config *)NULL
                             outDrained:out_drained];
}

@end

veriObjC(cold, effect_io)
static inline HftFeedPipeline *hft_oo_create_pipeline(
    struct veriobjc_stack *steady_arena_ptr,
    varena_cap boot_arena_cap,
    VClock *clock_ptr,
    uint64_t initial_ticks
) {
    if (!steady_arena_ptr) {
        return (HftFeedPipeline *)NULL;
    }
    struct hft_oo_pipeline_parts parts = {
        .pipeline     = veriobjc_alloc_sealed(HftFeedPipeline, steady_arena_ptr),
        .steady_arena = steady_arena_ptr,
        .book         = veriobjc_alloc_sealed(HftOrderBook, steady_arena_ptr),
        .ledger       = veriobjc_alloc_sealed(HftLedger, steady_arena_ptr),
        .audit        = veriobjc_alloc_sealed(HftAuditChannel, steady_arena_ptr),
        .runloop      = veriobjc_alloc_sealed(HftPollableRunloop, steady_arena_ptr),
        .timer_poll   = veriobjc_alloc_sealed(HftQuoteTimerPollable, steady_arena_ptr),
        .rx_poll      = veriobjc_alloc_sealed(HftMarketDataRxPollable, steady_arena_ptr),
        .ack_poll     = veriobjc_alloc_sealed(HftBatchAckPollable, steady_arena_ptr)
    };
    if (!parts.pipeline ||
        ![parts.pipeline bootWithParts:parts
                                 clock:clock_ptr
                              arenaCap:boot_arena_cap
                          initialTicks:initial_ticks]) {
        return (HftFeedPipeline *)NULL;
    }
    return parts.pipeline;
}
