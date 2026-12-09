#include "../HftFeedPipeline.h"

@implementation HftFeedPipeline

- (bool)bootWithParts:(struct hft_oo_pipeline_parts)parts
                clock:(struct sys0_virtual_clock *)vclock_ptr
             arenaCap:(varena_cap)boot_arena_cap
         initialTicks:(uint64_t)initial_ticks veriObjC(cold, effect_io) {
    self->runloop = (HftPollableRunloop *)NULL;
    if (!vclock_ptr || !parts.steady_arena || !parts.book || !parts.ledger ||
        !parts.audit || !parts.runloop || !parts.timer_poll || !parts.rx_poll || !parts.ack_poll) {
        return false;
    }

    self->vclock_ticks  = initial_ticks;
    vclock_ptr->read_fn = hft_oo_vclock_read_cb_;
    vclock_ptr->ctx     = &self->vclock_ticks;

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
        ![parts.audit initChannel]) {
        return false;
    }
    [parts.ledger initAtTick:start_vt];
    [parts.runloop initAtTick:start_vt];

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

    self->vclock  = vclock_ptr;
    self->book    = parts.book;
    self->ledger  = parts.ledger;
    self->audit   = parts.audit;
    self->rx_poll = parts.rx_poll;
    self->runloop = parts.runloop;
    return true;
}

- (HftStepResult)enqueueWireFrame:(struct hft_wire_frame)frame veriObjC(nolatency) {
    if (!self->rx_poll) {
        return vresult_err(HftStepResult, HFT_POLL_ERR_INVALID_STATE);
    }
    return [self->rx_poll enqueueWireFrame:frame];
}

- (HftStepResult)stepSteady veriObjC(nolatency) {
    if (!self->runloop) {
        return vresult_err(HftStepResult, HFT_POLL_ERR_INVALID_STATE);
    }
    vticks now = sys0_virtual_clock_read(self->vclock);
    struct vrunloop_step_result trace;
    return [self->runloop stepAt:now trace:&trace];
}

- (HftStepResult)hotStep:(struct hft_wire_frame)wire_msg veriObjC(nolatency) {
    HftStepResult enq = [self enqueueWireFrame:wire_msg];
    if (vresult_is_ok(enq)) {
        (void)vresult_unwrap_checked(enq);
        return [self stepSteady];
    }
    return enq;
}

- (uint32_t)rejectedAddCount veriObjC(nolatency) {
    return self->book ? [self->book rejectedAddCount] : 0u;
}

- (uint32_t)unknownModifyCount veriObjC(nolatency) {
    return self->book ? [self->book unknownModifyCount] : 0u;
}

- (uint32_t)unknownCancelCount veriObjC(nolatency) {
    return self->book ? [self->book unknownCancelCount] : 0u;
}

- (HftOrderBook *)orderBook veriObjC(pure, nolatency) {
    return self->book;
}

- (HftLedger *)eventLedger veriObjC(pure, nolatency) {
    return self->ledger;
}

- (vticks)currentClockTicks veriObjC(nolatency) {
    return self->vclock ? sys0_virtual_clock_read(self->vclock) : (vticks){ .raw = 0ULL };
}

- (bool)capturePersistedState:(struct hft_oo_persisted_state *)out_state veriObjC(nolatency) {
    if (!out_state || !self->runloop) {
        return false;
    }
    return [self->book buildPersistedState:out_state
                                  lastTick:[self->ledger lastEventTick]
                              ackedBatches:[self->ledger ackedBatches]];
}

- (bool)computeSnapshot:(struct hft_book_snapshot_v1 *)out_snap veriObjC(nolatency) {
    if (!out_snap || !self->runloop) {
        return false;
    }
    return [self->book computeSnapshot:out_snap
                              lastTick:[self->ledger lastEventTick]
                          ackedBatches:[self->ledger ackedBatches]];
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
    if (!out_state_vobj) {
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
                                            .at_tick       = sys0_virtual_clock_read(self->vclock)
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
    if (!self->runloop) {
        return false;
    }
    return [self->ledger exportJournalVobj:out_buf cap:out_cap written:out_written];
}

- (bool)drainColdAuditOnce:(uint32_t *)out_drained veriObjC(cold, effect_io, effect_blocking) {
    if (!self->runloop) {
        return false;
    }
    return [self->audit drainColdOnce:out_drained];
}

@end

veriObjC(cold, effect_io)
static inline HftFeedPipeline *hft_oo_wire_pipeline_(
    struct hft_oo_pipeline_parts parts,
    struct sys0_virtual_clock *vclock_ptr,
    varena_cap boot_arena_cap,
    uint64_t initial_ticks
) {
    if (!parts.pipeline ||
        ![parts.pipeline bootWithParts:parts
                                 clock:vclock_ptr
                              arenaCap:boot_arena_cap
                          initialTicks:initial_ticks]) {
        return (HftFeedPipeline *)NULL;
    }
    return parts.pipeline;
}
