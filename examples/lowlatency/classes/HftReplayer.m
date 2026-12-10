#include "../HftReplayer.h"

@implementation HftReplayer

veriObjC(cold)
static inline bool hft_replayer_bind_journal_bounds_(
    HftReplayer *self,
    const void *journal_buf,
    size_t journal_len
) {
    if (!self || !journal_buf) {
        return false;
    }
    uint32_t rec_count = 0u;
    const struct veriobjc_journal_record_v1 *recs =
        (const struct veriobjc_journal_record_v1 *)veriobjc_from_bytes(
            journal_buf, journal_len, VERIOBJC_JOURNAL_V1_TAG,
            (uint32_t)sizeof(struct veriobjc_journal_record_v1), &rec_count);
    if (!recs) {
        self->final_seq     = 0ULL;
        self->has_final_seq = false;
        return false;
    }
    self->final_seq     = 0ULL;
    self->has_final_seq = false;
    if (rec_count > 0u) {
        for (uint32_t k = rec_count; k > 0u; --k) {
            if (recs[k - 1u].source_kind != VJOURNAL_SRC_CHECKPOINT) {
                self->final_seq     = recs[k - 1u].seq;
                self->has_final_seq = true;
                break;
            }
        }
    }
    return true;
}

- (bool)initWithBook:(HftOrderBook *)book_obj
               arena:(struct veriobjc_stack *)arena
        initialTicks:(uint64_t)initial_ticks veriObjC(cold) {
    if (!book_obj || !arena) {
        return false;
    }
    self->book         = book_obj;
    self->replay_arena = arena;
    self->arena_mark   = arena->top;
    return [self resetAtTick:initial_ticks];
}

- (bool)resetAtTick:(uint64_t)initial_ticks veriObjC(cold) {
    if (!self->book || !self->replay_arena || !self->arena_mark) {
        return false;
    }
    veriobjc_stack_reset(self->replay_arena, self->arena_mark);
    if (![self->book initWithArena:self->replay_arena
                         startTick:(vticks){ .raw = initial_ticks }]) {
        return false;
    }
    self->working_state              = (struct hft_oo_persisted_state *)NULL;
    self->last_tick                  = initial_ticks;
    self->final_seq                  = 0ULL;
    self->state_build_count          = 0u;
    self->acked_batches              = 0u;
    self->hydrate_from_working_state = false;
    self->has_final_seq              = false;
    return true;
}

- (bool)prepareFullJournal:(const void *)journal_buf
                       len:(size_t)journal_len
              initialTicks:(uint64_t)initial_ticks
                  outState:(struct hft_oo_persisted_state *)out_state veriObjC(cold) {
    if (!out_state || ![self resetAtTick:initial_ticks]) {
        return false;
    }
    __builtin_memset(out_state, 0, sizeof(*out_state));
    out_state->summary.last_tick = initial_ticks;
    self->working_state = out_state;
    return hft_replayer_bind_journal_bounds_(self, journal_buf, journal_len);
}

- (bool)prepareCheckpointJournal:(const void *)journal_buf
                             len:(size_t)journal_len
                    workingState:(struct hft_oo_persisted_state *)io_working_state veriObjC(cold) {
    if (!io_working_state || ![self resetAtTick:0ULL]) {
        return false;
    }
    // Do not zero `io_working_state`: direct callers may pre-load the checkpoint snapshot
    // before `prepareCheckpointJournal:`, while shim callers populate `*io_working_state`
    // from the validated checkpoint VOBJ buffer prior to the first `applyRecord:` hydration.
    self->working_state              = io_working_state;
    self->hydrate_from_working_state = true;
    return hft_replayer_bind_journal_bounds_(self, journal_buf, journal_len);
}

- (bool)stepJournalRecord:(const struct veriobjc_journal_record_v1 *)rec veriObjC(cold) {
    if (!rec || !self->book) {
        return false;
    }
    if (rec->source_kind == VJOURNAL_SRC_CHECKPOINT) {
        return true;
    }
    if (rec->source_id == HFT_JSRC_TOB_DMA_TX) {
        return rec->payload_len == sizeof(struct hft_tob_tick);
    }
    if (rec->source_id == HFT_JSRC_TIMER_EXPIRE) {
        if (rec->payload_len != sizeof(struct hft_timer_expire_jrec)) {
            return false;
        }
        struct hft_timer_expire_jrec jrec;
        __builtin_memcpy(&jrec, rec->payload, sizeof(jrec));
        HftBookOpResult exp_res = [self->book expireOrderId:jrec.order_id];
        if (!vresult_is_ok(exp_res)) {
            return false;
        }
        // Satisfy linear vresult consumption (VOBJC-MEM-025); expiry sentinel (1) unused here.
        (void)vresult_unwrap_checked(exp_res);
        self->last_tick = rec->tick_raw;
        return true;
    }
    if (rec->source_id == HFT_JSRC_BATCH_ACK) {
        if (rec->payload_len != sizeof(struct hft_batch_ack_jrec)) {
            return false;
        }
        struct hft_batch_ack_jrec jrec;
        __builtin_memcpy(&jrec, rec->payload, sizeof(jrec));
        self->acked_batches = (uint16_t)(self->acked_batches + (uint16_t)jrec.ack_count);
        self->last_tick     = rec->tick_raw;
        return true;
    }
    if (rec->source_id == HFT_JSRC_WIRE_RX) {
        if (rec->payload_len != sizeof(struct hft_wire_frame)) {
            return false;
        }
        struct hft_wire_frame wf;
        __builtin_memcpy(&wf, rec->payload, sizeof(wf));
        HftDecodeResult dec = hft_oo_decode_wire_frame(&wf);
        if (vresult_is_ok(dec)) {
            HftDecodedEvent ev = vresult_unwrap_checked(dec);
            // Shared rule with `HftMarketDataRxPollable`: continue on `HFT_APPLY_REJECTED`, stop on `err`.
            HftBookApplyResult app =
                [self->book applyDecodedEvent:ev at:(vticks){ .raw = rec->tick_raw }];
            if (!vresult_is_ok(app)) {
                return false;
            }
            // Satisfy linear vresult consumption (VOBJC-MEM-025); book holds applied state & rejection counters.
            (void)vresult_unwrap_checked(app);
            self->last_tick = rec->tick_raw;
            return true;
        }
        return false;
    }
    return false;
}

- (bool)applyRecord:(const struct veriobjc_journal_record_v1 *)rec veriObjC(cold) {
    if (!rec || !self->book) {
        return false;
    }
    if (self->hydrate_from_working_state) {
        if (!self->working_state) {
            return false;
        }
        self->last_tick     = self->working_state->summary.last_tick;
        self->acked_batches = self->working_state->summary.acked_batches;
        if (![self->book restoreFromPersistedState:self->working_state
                                            atTick:(vticks){ .raw = self->last_tick }]) {
            return false;
        }
        self->hydrate_from_working_state = false;
    }
    if (![self stepJournalRecord:rec]) {
        return false;
    }
    // Materialize `working_state` ONCE at the final record rather than after every record.
    if (self->working_state && (!self->has_final_seq || rec->seq == self->final_seq)) {
        return [self buildFinalState:self->working_state];
    }
    return true;
}

- (bool)buildFinalState:(struct hft_oo_persisted_state *)out_state veriObjC(cold) {
    if (!out_state || !self->book) {
        return false;
    }
    self->state_build_count++;
    if (![self->book buildPersistedState:out_state]) {
        return false;
    }
    out_state->summary.last_tick     = self->last_tick;
    out_state->summary.acked_batches = self->acked_batches;
    return true;
}

- (uint64_t)lastTick veriObjC(pure, nolatency) {
    return self->last_tick;
}

- (uint16_t)ackedBatches veriObjC(pure, nolatency) {
    return self->acked_batches;
}

- (uint32_t)stateBuildCount veriObjC(pure, nolatency) {
    return self->state_build_count;
}

- (HftOrderBook *)book veriObjC(pure, nolatency) {
    return self->book;
}

@end

veriObjC(cold)
static inline bool hft_oo_replayer_step_adapter(
    const struct veriobjc_journal_record_v1 *rec,
    void *ctx
) {
    const struct hft_oo_replayer_cb_box *box = (const struct hft_oo_replayer_cb_box *)ctx;
    return (box && box->replayer) ? [box->replayer applyRecord:rec] : false;
}
