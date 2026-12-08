#pragma once
// ---------------------------------------------------------------------------
// feed_book_pipeline_compat_v1.h — Legacy 8-Slot V1 Golden Scaffolding (`B7`)
//
// Purpose:
//   Bridges `HftFeedPipeline` / `HftOrderBook` (`feed_book_pipeline_oo.h`) to
//   the committed 8-slot `0x4842` ("HB") `VOBJ v1` golden files in
//   `fixtures/journal_v1/accept/hft_pipeline_v1{,_ckpt,_state}.bin`.
//   Replay here ALSO drives a real `HftOrderBook` instance (`B1`), so there is
//   zero duplicate order-book state machine anywhere in the codebase.
//
// Deletion Condition:
//   Delete this header in Task `7f.8` / `7f.9` when `fixtures/journal_v1/`
//   goldens are regenerated once over the thicker byte-parsing reference app
//   using the unified 64-order `HFT_OO_BOOK_SNAPSHOT_TAG` (`0x484F`) format.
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
    // Fail closed instead of truncating when live slots exceed 8.
    if (total > HFT_SNAPSHOT_MAX_ORDERS) {
        return false;
    }
    __builtin_memset(out_state, 0, sizeof(*out_state));
    if (![book computeSnapshot:&out_state->summary lastTick:last_tick ackedBatches:acked_batches]) {
        return false;
    }
    for (uint32_t i = 0u; i < total; ++i) {
        struct hft_book_order ord;
        if ([book readOrderSlotAt:i outOrder:&ord]) {
            out_state->slots[i].order_id_lo = (uint32_t)ord.order_id;
            out_state->slots[i].price_ticks = ord.price_ticks;
            out_state->slots[i].qty_lots    = ord.qty_lots;
            out_state->slots[i].side        = ord.side;
            out_state->slots[i].active      = ord.active;
        }
    }
    return true;
}

veriObjC(nolatency)
static inline size_t hft_oo_compat_v1_serialize_state(
    HftFeedPipeline *pipeline,
    void *out_buf,
    size_t out_cap
) {
    if (!pipeline || !out_buf) {
        return 0u;
    }
    HftOrderBook *book   = [pipeline orderBook];
    HftLedger    *ledger = [pipeline eventLedger];
    if (!book || !ledger) {
        return 0u;
    }
    struct hft_persisted_state_v1 st;
    if (!hft_oo_compat_v1_build_state(
            book, [ledger lastEventTick], [ledger ackedBatches], &st)) {
        return 0u;
    }
    return veriobjc_to_bytes(
        &st, (uint32_t)sizeof(st), 1u, HFT_BOOK_SNAPSHOT_V1_TAG, out_buf, out_cap);
}

veriObjC(nolatency)
static inline bool hft_oo_compat_v1_mark_checkpoint(
    HftFeedPipeline *pipeline,
    void *out_state_vobj,
    size_t out_cap,
    size_t *out_written,
    uint64_t *out_checkpoint_seq
) {
    if (!pipeline || !out_state_vobj) {
        return false;
    }
    HftOrderBook *book   = [pipeline orderBook];
    HftLedger    *ledger = [pipeline eventLedger];
    if (!book || !ledger) {
        return false;
    }
    struct hft_persisted_state_v1 st;
    if (!hft_oo_compat_v1_build_state(
            book, [ledger lastEventTick], [ledger ackedBatches], &st)) {
        return false;
    }
    return [ledger markCheckpointPayload:&st
                            payloadBytes:(uint32_t)sizeof(st)
                                 typeTag:HFT_BOOK_SNAPSHOT_V1_TAG
                                      at:[pipeline currentClockTicks]
                                  outBuf:out_state_vobj
                                     cap:out_cap
                                 written:out_written
                                     seq:out_checkpoint_seq];
}

struct hft_oo_compat_v1_replay_ctx {
    HftOrderBook                  *book;
    struct veriobjc_stack         *replay_arena;
    struct hft_persisted_state_v1 *working_state;
    uint64_t                       last_tick;
    uint16_t                       acked_batches;
    bool                           hydrate_from_working_state;
};

veriObjC(cold)
static inline bool hft_oo_compat_v1_replay_init(
    struct hft_oo_compat_v1_replay_ctx *rctx,
    HftOrderBook *book,
    struct veriobjc_stack *replay_arena,
    struct hft_persisted_state_v1 *working_state,
    uint64_t initial_ticks,
    bool from_checkpoint
) {
    if (!rctx || !book || !replay_arena || !working_state) {
        return false;
    }
    if (![book initWithArena:replay_arena startTick:(vticks){ .raw = initial_ticks }]) {
        return false;
    }
    __builtin_memset(working_state, 0, sizeof(*working_state));
    working_state->summary.last_tick = initial_ticks;

    rctx->book                       = book;
    rctx->replay_arena               = replay_arena;
    rctx->working_state              = working_state;
    rctx->last_tick                  = initial_ticks;
    rctx->acked_batches              = 0u;
    rctx->hydrate_from_working_state = from_checkpoint;
    return true;
}

veriObjC(cold)
static inline bool hft_oo_compat_v1_replay_apply_journal_record(
    const struct veriobjc_journal_record_v1 *rec,
    void *ctx
) {
    struct hft_oo_compat_v1_replay_ctx *rctx = (struct hft_oo_compat_v1_replay_ctx *)ctx;
    if (!rctx || !rctx->book || !rctx->replay_arena || !rctx->working_state || !rec) {
        return false;
    }
    if (rctx->hydrate_from_working_state) {
        rctx->last_tick     = rctx->working_state->summary.last_tick;
        rctx->acked_batches = rctx->working_state->summary.acked_batches;
        if (![rctx->book initWithArena:rctx->replay_arena
                             startTick:(vticks){ .raw = rctx->last_tick }]) {
            return false;
        }
        for (uint32_t i = 0u; i < HFT_SNAPSHOT_MAX_ORDERS; ++i) {
            if (rctx->working_state->slots[i].order_id_lo == 0u) {
                break;
            }
            struct hft_book_order ord = {
                .order_id    = (uint64_t)rctx->working_state->slots[i].order_id_lo,
                .price_ticks = rctx->working_state->slots[i].price_ticks,
                .qty_lots    = rctx->working_state->slots[i].qty_lots,
                .side        = rctx->working_state->slots[i].side,
                .active      = rctx->working_state->slots[i].active,
                .timer_slot  = HFT_TIMER_NONE,
                ._pad        = 0ULL
            };
            if (![rctx->book restoreRawOrderSlot:ord
                                  tradedNotional:rctx->working_state->summary.traded_notional
                                    expiredCount:rctx->working_state->summary.expired_count]) {
                return false;
            }
        }
        rctx->hydrate_from_working_state = false;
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
        if (vresult_is_ok([rctx->book expireOrderId:jrec.order_id])) {
            rctx->last_tick = rec->tick_raw;
        }
        return hft_oo_compat_v1_build_state(
            rctx->book, rctx->last_tick, rctx->acked_batches, rctx->working_state);
    }
    if (rec->source_id == HFT_JSRC_BATCH_ACK) {
        if (rec->payload_len != sizeof(struct hft_batch_ack_jrec)) {
            return false;
        }
        struct hft_batch_ack_jrec jrec;
        __builtin_memcpy(&jrec, rec->payload, sizeof(jrec));
        rctx->acked_batches =
            (uint16_t)(rctx->acked_batches + (uint16_t)jrec.ack_count);
        rctx->last_tick = rec->tick_raw;
        return hft_oo_compat_v1_build_state(
            rctx->book, rctx->last_tick, rctx->acked_batches, rctx->working_state);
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
            HftBookApplyResult app =
                [rctx->book applyDecodedEvent:ev at:(vticks){ .raw = rec->tick_raw }];
            rctx->last_tick = rec->tick_raw;
            if (vresult_is_ok(app)) {
                (void)vresult_unwrap_checked(app);
            }
            return hft_oo_compat_v1_build_state(
                rctx->book, rctx->last_tick, rctx->acked_batches, rctx->working_state);
        }
        return false;
    }
    return false;
}
