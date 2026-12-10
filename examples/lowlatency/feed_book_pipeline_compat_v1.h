#pragma once
// ---------------------------------------------------------------------------
// feed_book_pipeline_compat_v1.h — Legacy 8-Slot V1 Golden Scaffolding
//
// Purpose:
//   Bridges `HftFeedPipeline` / `HftOrderBook` / `HftReplayer` to the
//   committed 8-slot `0x4842` ("HB") `VOBJ v1` golden files in
//   `fixtures/journal_v1/accept/hft_pipeline_v1{,_ckpt,_state}.bin`.
//   Replay delegates record stepping to `-[HftReplayer stepJournalRecord:]`
//   and builds `hft_persisted_state_v1` once at the final journal sequence.
//
// Deletion Checklist (Tasks `7f.8` / `7f.9` once `fixtures/journal_v1/` goldens
// are regenerated on `HFT_OO_BOOK_SNAPSHOT_TAG` `0x484F`):
//   1. Delete `examples/lowlatency/feed_book_pipeline_compat_v1.h`.
//   2. Delete compat-only `HftOrderBook` methods:
//        - `-[HftOrderBook slotCountUsed]`
//        - `-[HftOrderBook readOrderSlotAt:outOrder:]`
//        - `-[HftOrderBook restoreRawOrderSlot:tradedNotional:expiredCount:]`
//   3. Delete compat-only `HftFeedPipeline` getters:
//        - `-[HftFeedPipeline orderBook]`
//        - `-[HftFeedPipeline eventLedger]`
//        - `-[HftFeedPipeline currentClockTicks]`
// ---------------------------------------------------------------------------

#include "feed_book_pipeline_oo.h"

#define HFT_BOOK_SNAPSHOT_V1_TAG  0x4842u  /* "HB" — 8-slot V1 golden compat */
#define HFT_SNAPSHOT_MAX_ORDERS   8u

struct veriObjC(flat) hft_compact_order_v1 {
    uint32_t order_id_lo;
    uint32_t price_ticks;
    uint32_t qty_lots;
    uint16_t side;
    uint16_t active;
};
HFT_OO_STATIC_ASSERT(sizeof(struct hft_compact_order_v1) == 16u,
                     "hft_compact_order_v1 must be 16 bytes with zero implicit padding");

struct veriObjC(flat) hft_persisted_state_v1 {
    struct hft_book_snapshot_v1 summary;
    struct hft_compact_order_v1 slots[HFT_SNAPSHOT_MAX_ORDERS];
};
HFT_OO_STATIC_ASSERT(sizeof(struct hft_persisted_state_v1) == 168u,
                     "hft_persisted_state_v1 must be 168 bytes (192B with VOBJ v1 header)");

veriObjC(nolatency)
static inline bool hft_oo_compat_v1_build_state(
    HftOrderBook *book,
    uint64_t last_tick,
    uint16_t acked_batches,
    struct hft_persisted_state_v1 *out_state
) {
    if (!book || !out_state) {
        return false;
    }
    uint32_t total = [book slotCountUsed];
    if (total > HFT_SNAPSHOT_MAX_ORDERS) {
        return false;
    }
    __builtin_memset(out_state, 0, sizeof(*out_state));
    if (![book computeSnapshot:&out_state->summary]) {
        return false;
    }
    out_state->summary.last_tick     = last_tick;
    out_state->summary.acked_batches = acked_batches;
    for (uint32_t i = 0u; i < total; ++i) {
        struct hft_book_order ord;
        if ([book readOrderSlotAt:i outOrder:&ord]) {
            out_state->slots[i] = (struct hft_compact_order_v1){
                .order_id_lo = (uint32_t)ord.order_id,
                .price_ticks = ord.price_ticks,
                .qty_lots    = ord.qty_lots,
                .side        = ord.side,
                .active      = ord.active
            };
        }
    }
    return true;
}

veriObjC(nolatency)
static inline bool hft_oo_compat_v1_capture_pipeline_state_(
    HftFeedPipeline *pipeline,
    struct hft_persisted_state_v1 *out_state
) {
    if (!pipeline || !out_state) {
        return false;
    }
    HftOrderBook *book   = [pipeline orderBook];
    HftLedger    *ledger = [pipeline eventLedger];
    if (!book || !ledger) {
        return false;
    }
    return hft_oo_compat_v1_build_state(
        book, [ledger lastEventTick], [ledger ackedBatches], out_state);
}

veriObjC(nolatency)
static inline bool hft_oo_compat_v1_serialize_state(
    HftFeedPipeline *pipeline,
    void *out_buf,
    size_t out_cap,
    size_t *out_written
) {
    if (!out_buf || !out_written) {
        return false;
    }
    *out_written = 0u;
    struct hft_persisted_state_v1 st;
    if (!hft_oo_compat_v1_capture_pipeline_state_(pipeline, &st)) {
        return false;
    }
    *out_written = veriobjc_to_bytes(
        &st, (uint32_t)sizeof(st), HFT_OO_SCHEMA_VERSION,
        HFT_BOOK_SNAPSHOT_V1_TAG, out_buf, out_cap);
    return *out_written > 0u;
}

veriObjC(nolatency)
static inline bool hft_oo_compat_v1_mark_checkpoint(
    HftFeedPipeline *pipeline,
    void *out_state_vobj,
    size_t out_cap,
    size_t *out_written,
    uint64_t *out_checkpoint_seq
) {
    struct hft_persisted_state_v1 st;
    if (!out_state_vobj || !hft_oo_compat_v1_capture_pipeline_state_(pipeline, &st)) {
        return false;
    }
    return [[pipeline eventLedger] markCheckpoint:(struct hft_ledger_checkpoint_req){
                                                      .payload       = &st,
                                                      .payload_bytes = (uint32_t)sizeof(st),
                                                      .type_tag      = HFT_BOOK_SNAPSHOT_V1_TAG,
                                                      .at_tick       = [pipeline currentClockTicks]
                                                  }
                                           output:(struct hft_ledger_checkpoint_out){
                                                      .buf     = out_state_vobj,
                                                      .cap     = out_cap,
                                                      .written = out_written,
                                                      .seq     = out_checkpoint_seq
                                                  }];
}

struct hft_oo_compat_v1_replay_ctx {
    HftReplayer                   *replayer;
    HftOrderBook                  *book;
    struct veriobjc_stack         *replay_arena;
    struct hft_persisted_state_v1 *working_state;
    uint64_t                       final_seq;
    bool                           has_final_seq;
    bool                           hydrate_from_working_state;
};

veriObjC(cold)
static inline bool hft_oo_compat_v1_replay_init(
    struct hft_oo_compat_v1_replay_ctx *rctx,
    HftReplayer *replayer,
    HftOrderBook *book,
    struct veriobjc_stack *replay_arena,
    const void *journal_buf,
    size_t journal_len,
    struct hft_persisted_state_v1 *working_state,
    uint64_t initial_ticks,
    bool from_checkpoint
) {
    if (!rctx || !replayer || !book || !replay_arena || !working_state) {
        return false;
    }
    if (![replayer initWithBook:book arena:replay_arena initialTicks:initial_ticks]) {
        return false;
    }
    __builtin_memset(working_state, 0, sizeof(*working_state));
    working_state->summary.last_tick = initial_ticks;

    uint32_t rec_count = 0u;
    const struct veriobjc_journal_record_v1 *recs =
        (const struct veriobjc_journal_record_v1 *)veriobjc_from_bytes(
            journal_buf, journal_len, VERIOBJC_JOURNAL_V1_TAG,
            (uint32_t)sizeof(struct veriobjc_journal_record_v1), &rec_count);
    uint64_t last_non_ckpt_seq = 0ULL;
    bool has_seq = false;
    if (recs && rec_count > 0u) {
        for (uint32_t k = rec_count; k > 0u; --k) {
            if (recs[k - 1u].source_kind != VJOURNAL_SRC_CHECKPOINT) {
                last_non_ckpt_seq = recs[k - 1u].seq;
                has_seq           = true;
                break;
            }
        }
    }

    *rctx = (struct hft_oo_compat_v1_replay_ctx){
        .replayer                   = replayer,
        .book                       = book,
        .replay_arena               = replay_arena,
        .working_state              = working_state,
        .final_seq                  = last_non_ckpt_seq,
        .has_final_seq              = has_seq,
        .hydrate_from_working_state = from_checkpoint
    };
    return true;
}

veriObjC(cold)
static inline bool hft_oo_compat_v1_hydrate_book_(struct hft_oo_compat_v1_replay_ctx *rctx) {
    uint64_t tick  = rctx->working_state->summary.last_tick;
    uint16_t acked = rctx->working_state->summary.acked_batches;
    if (![rctx->replayer resetAtTick:tick]) {
        return false;
    }
    if (acked > 0u) {
        struct veriobjc_journal_record_v1 synth = {
            .tick_raw    = tick,
            .source_kind = VJOURNAL_SRC_SPSC,
            .source_id   = HFT_JSRC_BATCH_ACK,
            .payload_len = (uint16_t)sizeof(struct hft_batch_ack_jrec)
        };
        struct hft_batch_ack_jrec aj = { .ack_count = acked, ._pad = 0u };
        __builtin_memcpy(synth.payload, &aj, sizeof(aj));
        if (![rctx->replayer stepJournalRecord:&synth]) {
            return false;
        }
    }
    HftOrderBook *book = rctx->book;
    for (uint32_t i = 0u; i < HFT_SNAPSHOT_MAX_ORDERS; ++i) {
        const struct hft_compact_order_v1 *src = &rctx->working_state->slots[i];
        if (src->order_id_lo == 0u) {
            break;
        }
        struct hft_book_order ord = {
            .order_id    = (uint64_t)src->order_id_lo,
            .price_ticks = src->price_ticks,
            .qty_lots    = src->qty_lots,
            .side        = src->side,
            .active      = src->active,
            .timer_slot  = HFT_TIMER_NONE,
            ._pad        = 0ULL
        };
        if (![book restoreRawOrderSlot:ord
                        tradedNotional:rctx->working_state->summary.traded_notional
                          expiredCount:rctx->working_state->summary.expired_count]) {
            return false;
        }
    }
    rctx->hydrate_from_working_state = false;
    return true;
}

veriObjC(cold)
static inline bool hft_oo_compat_v1_replay_apply_journal_record(
    const struct veriobjc_journal_record_v1 *rec,
    void *ctx
) {
    struct hft_oo_compat_v1_replay_ctx *rctx = (struct hft_oo_compat_v1_replay_ctx *)ctx;
    if (!rctx || !rctx->replayer || !rctx->book || !rctx->working_state || !rec) {
        return false;
    }
    if (rctx->hydrate_from_working_state && !hft_oo_compat_v1_hydrate_book_(rctx)) {
        return false;
    }
    if (![rctx->replayer stepJournalRecord:rec]) {
        return false;
    }
    if (!rctx->has_final_seq || rec->seq == rctx->final_seq) {
        return hft_oo_compat_v1_build_state(
            rctx->book,
            [rctx->replayer lastTick],
            [rctx->replayer ackedBatches],
            rctx->working_state);
    }
    return true;
}
