#include "HftOoPipelineProbe.h"
#include "../../examples/lowlatency/feed_book_pipeline_oo.h"
#include "../../examples/lowlatency/feed_book_pipeline_compat_v1.h"
#include <host/journal_replay.h>

// Sweep A5 probe subclass: forgets to override `-poll:budget:`.
veriObjC(sealed, final)
@interface HftUnoverriddenProbePollable : HftPollable {
@private
    uint32_t dummy_tag;
}
- (void)initProbe:(uint32_t)tag veriObjC(cold);
@end

@implementation HftUnoverriddenProbePollable
- (void)initProbe:(uint32_t)tag veriObjC(cold) {
    self->dummy_tag = tag;
}
@end

veriObjC(cold, effect_io, effect_blocking)
bool hft_oo_probe_unoverridden_pollable_fails_closed(
    bool *out_poll_returned_err,
    uint32_t *out_poll_err_code,
    bool *out_runloop_step_rejected
) {
    if (!out_poll_returned_err || !out_poll_err_code || !out_runloop_step_rejected) {
        return false;
    }
    static uint8_t arena_mem[1024] veriObjC(aligned(64));
    struct veriobjc_stack arena;
    veriobjc_stack_init(&arena, arena_mem, sizeof(arena_mem));

    HftUnoverriddenProbePollable *sub =
        veriobjc_alloc_sealed(HftUnoverriddenProbePollable, &arena);
    HftPollableRunloop *rl =
        veriobjc_alloc_sealed(HftPollableRunloop, &arena);
    if (!sub || !rl) {
        return false;
    }
    [sub initProbe:7u];
    [rl initAtTick:(vticks){ .raw = 100ULL }];
    if (![rl registerPollable:sub budget:4u]) {
        return false;
    }

    HftPollable *base_ptr = sub;
    HftPollResult poll_res = [base_ptr poll:(vticks){ .raw = 105ULL } budget:4u];
    *out_poll_returned_err = !vresult_is_ok(poll_res);
    *out_poll_err_code     = poll_res.err;

    struct vrunloop_step_result tr;
    vrunloop_status_t step_rc = [rl stepAt:(vticks){ .raw = 105ULL } trace:&tr];
    *out_runloop_step_rejected = (step_rc != VRUNLOOP_OK);
    return true;
}

veriObjC(cold, effect_io, effect_blocking)
bool hft_oo_probe_run_reference_feed(
    uint8_t *out_jnl,
    size_t jnl_cap,
    size_t *out_jnl_len,
    uint8_t *out_ckpt,
    size_t ckpt_cap,
    size_t *out_ckpt_len,
    uint8_t *out_final,
    size_t final_cap,
    size_t *out_final_len,
    uint64_t *out_ckpt_seq
) {
    if (!out_jnl || !out_jnl_len || !out_ckpt || !out_ckpt_len ||
        !out_final || !out_final_len || !out_ckpt_seq) {
        return false;
    }
    static uint8_t arena_backing[65536] veriObjC(aligned(64));
    struct sys0_virtual_clock vclk;
    varena_cap boot_cap = sys0_boot_reserve_arena(
        arena_backing, sizeof(arena_backing), SYS0_ARENA_FLAG_PINNED);
    struct veriobjc_stack boot_arena;
    if (!sys0_arena_cap_bind_stack(boot_cap, &boot_arena)) {
        return false;
    }

    HftFeedPipeline         *pipeline   = veriobjc_alloc_sealed(HftFeedPipeline, &boot_arena);
    HftOrderBook            *book       = veriobjc_alloc_sealed(HftOrderBook, &boot_arena);
    HftLedger               *ledger     = veriobjc_alloc_sealed(HftLedger, &boot_arena);
    HftAuditChannel         *audit      = veriobjc_alloc_sealed(HftAuditChannel, &boot_arena);
    HftPollableRunloop      *runloop    = veriobjc_alloc_sealed(HftPollableRunloop, &boot_arena);
    HftQuoteTimerPollable   *timer_poll = veriobjc_alloc_sealed(HftQuoteTimerPollable, &boot_arena);
    HftMarketDataRxPollable *rx_poll    = veriobjc_alloc_sealed(HftMarketDataRxPollable, &boot_arena);
    HftBatchAckPollable     *ack_poll   = veriobjc_alloc_sealed(HftBatchAckPollable, &boot_arena);
    if (!pipeline || ![pipeline bootWithClock:&vclk
                                     arenaCap:boot_cap
                                  steadyArena:&boot_arena
                                 initialTicks:1000ULL
                                         book:book
                                       ledger:ledger
                                        audit:audit
                                      runloop:runloop
                                    timerPoll:timer_poll
                                       rxPoll:rx_poll
                                      ackPoll:ack_poll]) {
        return false;
    }

    // Tick 1010: Bid #101 (TTL 40 -> expires 1050) + Ask #102 (TTL 200)
    sys0_virtual_clock_advance(&vclk, 10ULL);
    if (![pipeline enqueueWireFrame:(struct hft_wire_frame){
            .order_id      = 101ULL,
            .ttl_ticks     = 40ULL,
            .price_ticks   = 10000u,
            .qty_lots      = 50u,
            .msg_kind      = HFT_MSG_ADD_BID,
            .instrument_id = 1u,
            .wire_seq      = 1u }] ||
        ![pipeline enqueueWireFrame:(struct hft_wire_frame){
            .order_id      = 102ULL,
            .ttl_ticks     = 200ULL,
            .price_ticks   = 10005u,
            .qty_lots      = 40u,
            .msg_kind      = HFT_MSG_ADD_ASK,
            .instrument_id = 1u,
            .wire_seq      = 2u }] ||
        ![pipeline stepSteady]) {
        return false;
    }

    // Tick 1020: Bid #103 + Modify Ask #102 -> V1-compatible checkpoint at seq = 6
    sys0_virtual_clock_advance(&vclk, 10ULL);
    if (![pipeline enqueueWireFrame:(struct hft_wire_frame){
            .order_id      = 103ULL,
            .ttl_ticks     = 200ULL,
            .price_ticks   = 10002u,
            .qty_lots      = 30u,
            .msg_kind      = HFT_MSG_ADD_BID,
            .instrument_id = 1u,
            .wire_seq      = 3u }] ||
        ![pipeline enqueueWireFrame:(struct hft_wire_frame){
            .order_id      = 102ULL,
            .ttl_ticks     = 0ULL,
            .price_ticks   = 10005u,
            .qty_lots      = 60u,
            .msg_kind      = HFT_MSG_MODIFY_QTY,
            .instrument_id = 1u,
            .wire_seq      = 4u }] ||
        ![pipeline stepSteady]) {
        return false;
    }

    if (!hft_oo_compat_v1_mark_checkpoint(
            pipeline, out_ckpt, ckpt_cap, out_ckpt_len, out_ckpt_seq)) {
        return false;
    }

    // Tick 1030: Trade 20 lots on Bid #103 -> cold drain -> Tick 1060 expire #101 + cancel #103 + ack
    sys0_virtual_clock_advance(&vclk, 10ULL);
    if (![pipeline hotStep:(struct hft_wire_frame){
            .order_id      = 103ULL,
            .ttl_ticks     = 0ULL,
            .price_ticks   = 10002u,
            .qty_lots      = 20u,
            .msg_kind      = HFT_MSG_TRADE,
            .instrument_id = 1u,
            .wire_seq      = 5u }]) {
        return false;
    }

    uint32_t cold_done = 0u;
    if (![pipeline drainColdAuditOnce:&cold_done] || cold_done == 0u) {
        return false;
    }

    sys0_virtual_clock_advance(&vclk, 30ULL);
    if (![pipeline hotStep:(struct hft_wire_frame){
            .order_id      = 103ULL,
            .ttl_ticks     = 0ULL,
            .price_ticks   = 0u,
            .qty_lots      = 0u,
            .msg_kind      = HFT_MSG_CANCEL,
            .instrument_id = 1u,
            .wire_seq      = 6u }]) {
        return false;
    }

    *out_final_len = hft_oo_compat_v1_serialize_state(pipeline, out_final, final_cap);
    *out_jnl_len   = [pipeline exportJournalVobj:out_jnl cap:jnl_cap];
    if (*out_final_len == 0u || *out_jnl_len == 0u) {
        return false;
    }

    // Also verify both full and checkpointed V1 replay via HftOrderBook (`B1` + `B7`)
    static uint8_t v1_mem_full[8192] veriObjC(aligned(64));
    struct veriobjc_stack v1_arena_full;
    veriobjc_stack_init(&v1_arena_full, v1_mem_full, sizeof(v1_mem_full));
    HftOrderBook *v1_book_full = veriobjc_alloc_sealed(HftOrderBook, &v1_arena_full);
    struct hft_persisted_state_v1 v1_full_st;
    struct hft_oo_compat_v1_replay_ctx v1_rctx_full;
    if (!hft_oo_compat_v1_replay_init(
            &v1_rctx_full, v1_book_full, &v1_arena_full, &v1_full_st, 1000ULL, false)) {
        return false;
    }
    struct rt_journal_replay_report rep_full;
    if (rt_journal_replay_and_verify_vobj(
            out_jnl, *out_jnl_len,
            hft_oo_compat_v1_replay_apply_journal_record, &v1_rctx_full,
            &v1_full_st, sizeof(v1_full_st), 1u, HFT_BOOK_SNAPSHOT_V1_TAG,
            out_final, *out_final_len, &rep_full) != RT_JOURNAL_REPLAY_OK) {
        return false;
    }

    static uint8_t v1_mem_chk[8192] veriObjC(aligned(64));
    struct veriobjc_stack v1_arena_chk;
    veriobjc_stack_init(&v1_arena_chk, v1_mem_chk, sizeof(v1_mem_chk));
    HftOrderBook *v1_book_chk = veriobjc_alloc_sealed(HftOrderBook, &v1_arena_chk);
    struct hft_persisted_state_v1 v1_chk_st;
    struct hft_oo_compat_v1_replay_ctx v1_rctx_chk;
    if (!hft_oo_compat_v1_replay_init(
            &v1_rctx_chk, v1_book_chk, &v1_arena_chk, &v1_chk_st, 0ULL, true)) {
        return false;
    }
    struct rt_journal_replay_report rep_chk;
    if (rt_journal_replay_from_checkpoint_vobj(
            out_jnl, *out_jnl_len, (uint32_t)(*out_ckpt_seq), out_ckpt, *out_ckpt_len,
            hft_oo_compat_v1_replay_apply_journal_record, &v1_rctx_chk,
            &v1_chk_st, sizeof(v1_chk_st), 1u, HFT_BOOK_SNAPSHOT_V1_TAG,
            out_final, *out_final_len, &rep_chk) != RT_JOURNAL_REPLAY_OK) {
        return false;
    }
    return true;
}

veriObjC(cold, effect_io, effect_blocking)
bool hft_oo_probe_run_nine_orders_and_replay(
    struct hft_oo_probe_nine_report *out_rep
) {
    if (!out_rep) {
        return false;
    }
    __builtin_memset(out_rep, 0, sizeof(*out_rep));

    static uint8_t arena_backing[65536] veriObjC(aligned(64));
    struct sys0_virtual_clock vclk;
    varena_cap boot_cap = sys0_boot_reserve_arena(
        arena_backing, sizeof(arena_backing), SYS0_ARENA_FLAG_PINNED);
    struct veriobjc_stack boot_arena;
    if (!sys0_arena_cap_bind_stack(boot_cap, &boot_arena)) {
        return false;
    }

    HftFeedPipeline         *pipeline   = veriobjc_alloc_sealed(HftFeedPipeline, &boot_arena);
    HftOrderBook            *book       = veriobjc_alloc_sealed(HftOrderBook, &boot_arena);
    HftLedger               *ledger     = veriobjc_alloc_sealed(HftLedger, &boot_arena);
    HftAuditChannel         *audit      = veriobjc_alloc_sealed(HftAuditChannel, &boot_arena);
    HftPollableRunloop      *runloop    = veriobjc_alloc_sealed(HftPollableRunloop, &boot_arena);
    HftQuoteTimerPollable   *timer_poll = veriobjc_alloc_sealed(HftQuoteTimerPollable, &boot_arena);
    HftMarketDataRxPollable *rx_poll    = veriobjc_alloc_sealed(HftMarketDataRxPollable, &boot_arena);
    HftBatchAckPollable     *ack_poll   = veriobjc_alloc_sealed(HftBatchAckPollable, &boot_arena);
    if (!pipeline || ![pipeline bootWithClock:&vclk
                                     arenaCap:boot_cap
                                  steadyArena:&boot_arena
                                 initialTicks:4000ULL
                                         book:book
                                       ledger:ledger
                                        audit:audit
                                      runloop:runloop
                                    timerPoll:timer_poll
                                       rxPoll:rx_poll
                                      ackPoll:ack_poll]) {
        return false;
    }

    // Batch 1 (t = 4010): 5 concurrent resting orders
    sys0_virtual_clock_advance(&vclk, 10ULL);
    for (uint32_t i = 0u; i < 5u; ++i) {
        uint16_t kind = ((i & 1u) == 0u) ? HFT_MSG_ADD_BID : HFT_MSG_ADD_ASK;
        uint32_t px   = ((i & 1u) == 0u) ? (10010u + i) : (10210u + i);
        if (![pipeline enqueueWireFrame:(struct hft_wire_frame){
                .order_id      = (uint64_t)(500u + i),
                .ttl_ticks     = 1000ULL,
                .price_ticks   = px,
                .qty_lots      = 20u + i,
                .msg_kind      = kind,
                .instrument_id = 1u,
                .wire_seq      = i + 1u }]) {
            return false;
        }
    }
    if (![pipeline stepSteady]) {
        return false;
    }

    static uint8_t mid_vobj[2048] veriObjC(aligned(8));
    size_t mid_len = 0u;
    uint64_t ckpt_seq = 0ULL;
    if (![pipeline markCheckpointSteady:mid_vobj
                                    cap:sizeof(mid_vobj)
                                written:&mid_len
                                    seq:&ckpt_seq]) {
        return false;
    }

    // Batch 2 (t = 4020): orders 6..9; 9th order (i == 8) sets best bid = 10099
    sys0_virtual_clock_advance(&vclk, 10ULL);
    for (uint32_t i = 5u; i < 9u; ++i) {
        uint16_t kind = (i == 8u || (i & 1u) == 0u) ? HFT_MSG_ADD_BID : HFT_MSG_ADD_ASK;
        uint32_t px   = (i == 8u) ? 10099u : (((i & 1u) == 0u) ? (10010u + i) : (10210u + i));
        if (![pipeline enqueueWireFrame:(struct hft_wire_frame){
                .order_id      = (uint64_t)(500u + i),
                .ttl_ticks     = 1000ULL,
                .price_ticks   = px,
                .qty_lots      = 20u + i,
                .msg_kind      = kind,
                .instrument_id = 1u,
                .wire_seq      = i + 1u }]) {
            return false;
        }
    }
    if (![pipeline stepSteady]) {
        return false;
    }

    struct hft_book_snapshot_v1 live_snap;
    [pipeline computeSnapshot:&live_snap];
    out_rep->live_active_orders  = live_snap.active_order_count;
    out_rep->live_best_bid_ticks = live_snap.best_bid_ticks;

    uint8_t compat_buf[256] veriObjC(aligned(8));
    size_t compat_len = hft_oo_compat_v1_serialize_state(pipeline, compat_buf, sizeof(compat_buf));
    out_rep->compat_v1_rejected_truncation = (compat_len == 0u);

    static uint8_t final_vobj[2048] veriObjC(aligned(8));
    size_t final_len = [pipeline serializeStateVobj:final_vobj cap:sizeof(final_vobj)];
    static uint8_t jnl_vobj[8192] veriObjC(aligned(8));
    size_t jnl_len = [pipeline exportJournalVobj:jnl_vobj cap:sizeof(jnl_vobj)];
    if (final_len == 0u || jnl_len == 0u) {
        return false;
    }

    static uint8_t replay_mem_full[8192] veriObjC(aligned(64));
    struct veriobjc_stack replay_arena_full;
    veriobjc_stack_init(&replay_arena_full, replay_mem_full, sizeof(replay_mem_full));
    HftOrderBook *replay_book_full = veriobjc_alloc_sealed(HftOrderBook, &replay_arena_full);
    static struct hft_oo_persisted_state full_st;
    struct hft_oo_book_replay_ctx rctx_full;
    if (!hft_oo_book_replay_init(
            &rctx_full, replay_book_full, &replay_arena_full, &full_st, 4000ULL, false)) {
        return false;
    }
    struct rt_journal_replay_report rep_full;
    if (rt_journal_replay_and_verify_vobj(
            jnl_vobj, jnl_len,
            hft_oo_replay_apply_journal_record, &rctx_full,
            &full_st, sizeof(full_st), 1u, HFT_OO_BOOK_SNAPSHOT_TAG,
            final_vobj, final_len, &rep_full) == RT_JOURNAL_REPLAY_OK) {
        out_rep->full_replay_ok          = true;
        out_rep->full_records_replayed   = rep_full.records_replayed;
        out_rep->replayed_active_orders  = full_st.summary.active_order_count;
        out_rep->replayed_best_bid_ticks = full_st.summary.best_bid_ticks;
    }

    static uint8_t replay_mem_ckpt[8192] veriObjC(aligned(64));
    struct veriobjc_stack replay_arena_ckpt;
    veriobjc_stack_init(&replay_arena_ckpt, replay_mem_ckpt, sizeof(replay_mem_ckpt));
    HftOrderBook *replay_book_ckpt = veriobjc_alloc_sealed(HftOrderBook, &replay_arena_ckpt);
    static struct hft_oo_persisted_state ckpt_st;
    struct hft_oo_book_replay_ctx rctx_ckpt;
    if (!hft_oo_book_replay_init(
            &rctx_ckpt, replay_book_ckpt, &replay_arena_ckpt, &ckpt_st, 0ULL, true)) {
        return false;
    }
    struct rt_journal_replay_report rep_ckpt;
    if (rt_journal_replay_from_checkpoint_vobj(
            jnl_vobj, jnl_len, (uint32_t)ckpt_seq, mid_vobj, mid_len,
            hft_oo_replay_apply_journal_record, &rctx_ckpt,
            &ckpt_st, sizeof(ckpt_st), 1u, HFT_OO_BOOK_SNAPSHOT_TAG,
            final_vobj, final_len, &rep_ckpt) == RT_JOURNAL_REPLAY_OK) {
        out_rep->ckpt_replay_ok        = true;
        out_rep->ckpt_records_replayed = rep_ckpt.records_replayed;
    }

    return true;
}

veriObjC(cold, effect_io, effect_blocking)
bool hft_oo_probe_run_full_book_and_journal_error_checks(
    struct hft_oo_probe_capacity_report *out_rep
) {
    if (!out_rep) {
        return false;
    }
    __builtin_memset(out_rep, 0, sizeof(*out_rep));
    out_rep->max_orders_constant = HFT_OO_MAX_ORDERS;

    static uint8_t arena_backing[65536] veriObjC(aligned(64));
    struct sys0_virtual_clock vclk;
    varena_cap boot_cap = sys0_boot_reserve_arena(
        arena_backing, sizeof(arena_backing), SYS0_ARENA_FLAG_PINNED);
    struct veriobjc_stack boot_arena;
    if (!sys0_arena_cap_bind_stack(boot_cap, &boot_arena)) {
        return false;
    }

    HftFeedPipeline         *pipeline   = veriobjc_alloc_sealed(HftFeedPipeline, &boot_arena);
    HftOrderBook            *book       = veriobjc_alloc_sealed(HftOrderBook, &boot_arena);
    HftLedger               *ledger     = veriobjc_alloc_sealed(HftLedger, &boot_arena);
    HftAuditChannel         *audit      = veriobjc_alloc_sealed(HftAuditChannel, &boot_arena);
    HftPollableRunloop      *runloop    = veriobjc_alloc_sealed(HftPollableRunloop, &boot_arena);
    HftQuoteTimerPollable   *timer_poll = veriobjc_alloc_sealed(HftQuoteTimerPollable, &boot_arena);
    HftMarketDataRxPollable *rx_poll    = veriobjc_alloc_sealed(HftMarketDataRxPollable, &boot_arena);
    HftBatchAckPollable     *ack_poll   = veriobjc_alloc_sealed(HftBatchAckPollable, &boot_arena);
    if (!pipeline || ![pipeline bootWithClock:&vclk
                                     arenaCap:boot_cap
                                  steadyArena:&boot_arena
                                 initialTicks:8000ULL
                                         book:book
                                       ledger:ledger
                                        audit:audit
                                      runloop:runloop
                                    timerPoll:timer_poll
                                       rxPoll:rx_poll
                                      ackPoll:ack_poll]) {
        return false;
    }

    // Fill OrderBook to HFT_OO_MAX_ORDERS (64) in 8 batches of 8 orders (72 journal records)
    uint32_t seq = 1u;
    for (uint32_t batch = 0u; batch < 8u; ++batch) {
        sys0_virtual_clock_advance(&vclk, 5ULL);
        for (uint32_t j = 0u; j < 8u; ++j) {
            uint32_t idx = batch * 8u + j;
            uint16_t kind = ((idx & 1u) == 0u) ? HFT_MSG_ADD_BID : HFT_MSG_ADD_ASK;
            uint32_t px   = ((idx & 1u) == 0u) ? (9000u + idx) : (9500u + idx);
            if (![pipeline enqueueWireFrame:(struct hft_wire_frame){
                    .order_id      = (uint64_t)(1000u + idx),
                    .ttl_ticks     = 0ULL,
                    .price_ticks   = px,
                    .qty_lots      = 10u,
                    .msg_kind      = kind,
                    .instrument_id = 1u,
                    .wire_seq      = seq++ }]) {
                return false;
            }
        }
        if (![pipeline stepSteady]) {
            return false;
        }
    }

    // 1. Wire-enqueued 65th and 66th adds MUST be rejected cleanly so live & replay agree
    sys0_virtual_clock_advance(&vclk, 5ULL);
    if (![pipeline enqueueWireFrame:(struct hft_wire_frame){
            .order_id      = 9999ULL,
            .ttl_ticks     = 0ULL,
            .price_ticks   = 9100u,
            .qty_lots      = 15u,
            .msg_kind      = HFT_MSG_ADD_BID,
            .instrument_id = 1u,
            .wire_seq      = seq++ }] ||
        ![pipeline enqueueWireFrame:(struct hft_wire_frame){
            .order_id      = 9998ULL,
            .ttl_ticks     = 0ULL,
            .price_ticks   = 9101u,
            .qty_lots      = 25u,
            .msg_kind      = HFT_MSG_ADD_BID,
            .instrument_id = 1u,
            .wire_seq      = seq++ }] ||
        ![pipeline stepSteady]) {
        return false;
    }

    struct hft_book_snapshot_v1 live_snap;
    [pipeline computeSnapshot:&live_snap];
    out_rep->live_active_orders = live_snap.active_order_count;
    out_rep->rejected_adds      = [pipeline rejectedAddCount];

    static uint8_t final_vobj[2048] veriObjC(aligned(8));
    size_t final_len = [pipeline serializeStateVobj:final_vobj cap:sizeof(final_vobj)];
    static uint8_t jnl_vobj[16384] veriObjC(aligned(8));
    size_t jnl_len = [pipeline exportJournalVobj:jnl_vobj cap:sizeof(jnl_vobj)];

    static uint8_t replay_mem[8192] veriObjC(aligned(64));
    struct veriobjc_stack replay_arena;
    veriobjc_stack_init(&replay_arena, replay_mem, sizeof(replay_mem));
    HftOrderBook *replay_book = veriobjc_alloc_sealed(HftOrderBook, &replay_arena);
    static struct hft_oo_persisted_state replay_st;
    struct hft_oo_book_replay_ctx rctx;
    if (!hft_oo_book_replay_init(
            &rctx, replay_book, &replay_arena, &replay_st, 8000ULL, false)) {
        return false;
    }
    struct rt_journal_replay_report rep_full;
    if (rt_journal_replay_and_verify_vobj(
            jnl_vobj, jnl_len,
            hft_oo_replay_apply_journal_record, &rctx,
            &replay_st, sizeof(replay_st), 1u, HFT_OO_BOOK_SNAPSHOT_TAG,
            final_vobj, final_len, &rep_full) == RT_JOURNAL_REPLAY_OK) {
        out_rep->full_book_replay_ok    = true;
        out_rep->replayed_active_orders = replay_st.summary.active_order_count;
    }

    // 2. Direct HftOrderBook -addOrder:side:at: on the already-verified full book returns err vresult
    HftBookAddResult direct_res = [book addOrder:(struct hft_ev_add_payload){
                                                     .order_id    = 9997ULL,
                                                     .ttl_ticks   = 0ULL,
                                                     .price_ticks = 9102u,
                                                     .qty_lots    = 15u }
                                            side:HFT_SIDE_BID
                                              at:(vticks){ .raw = 8050ULL }];
    out_rep->direct_add_when_full_returned_err = !vresult_is_ok(direct_res);

    // 3. Saturate the 256-record journal and verify checked journal append fails closed
    bool saw_journal_full_failure = false;
    for (uint32_t step = 0u; step < 128u; ++step) {
        sys0_virtual_clock_advance(&vclk, 1ULL);
        if (![pipeline enqueueWireFrame:(struct hft_wire_frame){
                .order_id      = 1000ULL,
                .ttl_ticks     = 0ULL,
                .price_ticks   = 9000u,
                .qty_lots      = 11u + step,
                .msg_kind      = HFT_MSG_MODIFY_QTY,
                .instrument_id = 1u,
                .wire_seq      = seq++ }]) {
            return false;
        }
        if (![pipeline stepSteady]) {
            saw_journal_full_failure = true;
            break;
        }
    }
    out_rep->step_failed_closed_on_journal_full = saw_journal_full_failure;
    return true;
}

veriObjC(cold, effect_io, effect_blocking)
bool hft_oo_probe_sweep_a2_64bit_order_ids(struct hft_oo_probe_a2_report *out_rep) {
    if (!out_rep) {
        return false;
    }
    __builtin_memset(out_rep, 0, sizeof(*out_rep));

    static uint8_t arena_backing[65536] veriObjC(aligned(64));
    struct sys0_virtual_clock vclk;
    varena_cap boot_cap = sys0_boot_reserve_arena(
        arena_backing, sizeof(arena_backing), SYS0_ARENA_FLAG_PINNED);
    struct veriobjc_stack boot_arena;
    if (!sys0_arena_cap_bind_stack(boot_cap, &boot_arena)) {
        return false;
    }

    HftFeedPipeline         *pipeline   = veriobjc_alloc_sealed(HftFeedPipeline, &boot_arena);
    HftOrderBook            *book       = veriobjc_alloc_sealed(HftOrderBook, &boot_arena);
    HftLedger               *ledger     = veriobjc_alloc_sealed(HftLedger, &boot_arena);
    HftAuditChannel         *audit      = veriobjc_alloc_sealed(HftAuditChannel, &boot_arena);
    HftPollableRunloop      *runloop    = veriobjc_alloc_sealed(HftPollableRunloop, &boot_arena);
    HftQuoteTimerPollable   *timer_poll = veriobjc_alloc_sealed(HftQuoteTimerPollable, &boot_arena);
    HftMarketDataRxPollable *rx_poll    = veriobjc_alloc_sealed(HftMarketDataRxPollable, &boot_arena);
    HftBatchAckPollable     *ack_poll   = veriobjc_alloc_sealed(HftBatchAckPollable, &boot_arena);
    if (!pipeline || ![pipeline bootWithClock:&vclk
                                     arenaCap:boot_cap
                                  steadyArena:&boot_arena
                                 initialTicks:10000ULL
                                         book:book
                                       ledger:ledger
                                        audit:audit
                                      runloop:runloop
                                    timerPoll:timer_poll
                                       rxPoll:rx_poll
                                      ackPoll:ack_poll]) {
        return false;
    }

    // Two concurrent Bid orders whose IDs agree modulo 2^32 (low32 == 0x2A)
    const uint64_t id_a = 0x000000010000002AULL;
    const uint64_t id_b = 0x000000020000002AULL;
    sys0_virtual_clock_advance(&vclk, 10ULL);
    if (![pipeline enqueueWireFrame:(struct hft_wire_frame){
            .order_id = id_a, .ttl_ticks = 500ULL, .price_ticks = 10010u,
            .qty_lots = 30u, .msg_kind = HFT_MSG_ADD_BID, .instrument_id = 1u, .wire_seq = 1u }] ||
        ![pipeline enqueueWireFrame:(struct hft_wire_frame){
            .order_id = id_b, .ttl_ticks = 500ULL, .price_ticks = 10020u,
            .qty_lots = 50u, .msg_kind = HFT_MSG_ADD_BID, .instrument_id = 1u, .wire_seq = 2u }] ||
        ![pipeline stepSteady]) {
        return false;
    }

    static uint8_t mid_vobj[4096] veriObjC(aligned(8));
    size_t mid_len = 0u;
    uint64_t ckpt_seq = 0ULL;
    if (![pipeline markCheckpointSteady:mid_vobj
                                    cap:sizeof(mid_vobj)
                                written:&mid_len
                                    seq:&ckpt_seq]) {
        return false;
    }

    // Cancel ONLY id_b; id_a (px = 10010) must survive in both live and checkpoint replay
    sys0_virtual_clock_advance(&vclk, 10ULL);
    if (![pipeline hotStep:(struct hft_wire_frame){
            .order_id = id_b, .ttl_ticks = 0ULL, .price_ticks = 0u,
            .qty_lots = 0u, .msg_kind = HFT_MSG_CANCEL, .instrument_id = 1u, .wire_seq = 3u }]) {
        return false;
    }

    struct hft_book_snapshot_v1 snap;
    [pipeline computeSnapshot:&snap];
    out_rep->live_active_orders  = snap.active_order_count;
    out_rep->live_best_bid_ticks = snap.best_bid_ticks;

    static uint8_t final_vobj[4096] veriObjC(aligned(8));
    size_t final_len = [pipeline serializeStateVobj:final_vobj cap:sizeof(final_vobj)];
    static uint8_t jnl_vobj[16384] veriObjC(aligned(8));
    size_t jnl_len = [pipeline exportJournalVobj:jnl_vobj cap:sizeof(jnl_vobj)];

    static uint8_t mem_full[8192] veriObjC(aligned(64));
    struct veriobjc_stack arena_full;
    veriobjc_stack_init(&arena_full, mem_full, sizeof(mem_full));
    HftOrderBook *rb_full = veriobjc_alloc_sealed(HftOrderBook, &arena_full);
    static struct hft_oo_persisted_state st_full;
    struct hft_oo_book_replay_ctx rctx_full;
    if (!hft_oo_book_replay_init(&rctx_full, rb_full, &arena_full, &st_full, 10000ULL, false)) {
        return false;
    }
    struct rt_journal_replay_report rep_full;
    out_rep->full_replay_ok =
        (rt_journal_replay_and_verify_vobj(
             jnl_vobj, jnl_len, hft_oo_replay_apply_journal_record, &rctx_full,
             &st_full, sizeof(st_full), 1u, HFT_OO_BOOK_SNAPSHOT_TAG,
             final_vobj, final_len, &rep_full) == RT_JOURNAL_REPLAY_OK);

    static uint8_t mem_ckpt[8192] veriObjC(aligned(64));
    struct veriobjc_stack arena_ckpt;
    veriobjc_stack_init(&arena_ckpt, mem_ckpt, sizeof(mem_ckpt));
    HftOrderBook *rb_ckpt = veriobjc_alloc_sealed(HftOrderBook, &arena_ckpt);
    static struct hft_oo_persisted_state st_ckpt;
    struct hft_oo_book_replay_ctx rctx_ckpt;
    if (!hft_oo_book_replay_init(&rctx_ckpt, rb_ckpt, &arena_ckpt, &st_ckpt, 0ULL, true)) {
        return false;
    }
    struct rt_journal_replay_report rep_ckpt;
    out_rep->ckpt_replay_ok =
        (rt_journal_replay_from_checkpoint_vobj(
             jnl_vobj, jnl_len, (uint32_t)ckpt_seq, mid_vobj, mid_len,
             hft_oo_replay_apply_journal_record, &rctx_ckpt,
             &st_ckpt, sizeof(st_ckpt), 1u, HFT_OO_BOOK_SNAPSHOT_TAG,
             final_vobj, final_len, &rep_ckpt) == RT_JOURNAL_REPLAY_OK);
    return true;
}

veriObjC(cold, effect_io, effect_blocking)
bool hft_oo_probe_sweep_a3_journal_first_invariants(struct hft_oo_probe_a3_report *out_rep) {
    if (!out_rep) {
        return false;
    }
    __builtin_memset(out_rep, 0, sizeof(*out_rep));

    // Sub-test 1: Capacity-rejected 65th ADD must still be journaled so replay re-derives
    // the exact same `rejectedAddCount` as live `HftOrderBook`.
    {
        static uint8_t arena_backing[65536] veriObjC(aligned(64));
        struct sys0_virtual_clock vclk;
        varena_cap boot_cap = sys0_boot_reserve_arena(
            arena_backing, sizeof(arena_backing), SYS0_ARENA_FLAG_PINNED);
        struct veriobjc_stack boot_arena;
        if (!sys0_arena_cap_bind_stack(boot_cap, &boot_arena)) {
            return false;
        }
        HftFeedPipeline         *pipeline   = veriobjc_alloc_sealed(HftFeedPipeline, &boot_arena);
        HftOrderBook            *book       = veriobjc_alloc_sealed(HftOrderBook, &boot_arena);
        HftLedger               *ledger     = veriobjc_alloc_sealed(HftLedger, &boot_arena);
        HftAuditChannel         *audit      = veriobjc_alloc_sealed(HftAuditChannel, &boot_arena);
        HftPollableRunloop      *runloop    = veriobjc_alloc_sealed(HftPollableRunloop, &boot_arena);
        HftQuoteTimerPollable   *timer_poll = veriobjc_alloc_sealed(HftQuoteTimerPollable, &boot_arena);
        HftMarketDataRxPollable *rx_poll    = veriobjc_alloc_sealed(HftMarketDataRxPollable, &boot_arena);
        HftBatchAckPollable     *ack_poll   = veriobjc_alloc_sealed(HftBatchAckPollable, &boot_arena);
        if (!pipeline || ![pipeline bootWithClock:&vclk arenaCap:boot_cap steadyArena:&boot_arena
                                     initialTicks:12000ULL book:book ledger:ledger audit:audit
                                          runloop:runloop timerPoll:timer_poll rxPoll:rx_poll ackPoll:ack_poll]) {
            return false;
        }
        uint32_t seq = 1u;
        for (uint32_t batch = 0u; batch < 8u; ++batch) {
            sys0_virtual_clock_advance(&vclk, 5ULL);
            for (uint32_t j = 0u; j < 8u; ++j) {
                uint32_t idx = batch * 8u + j;
                if (![pipeline enqueueWireFrame:(struct hft_wire_frame){
                        .order_id = 2000ULL + idx, .ttl_ticks = 0ULL, .price_ticks = 9000u + idx,
                        .qty_lots = 10u, .msg_kind = HFT_MSG_ADD_BID, .instrument_id = 1u, .wire_seq = seq++ }]) {
                    return false;
                }
            }
            if (![pipeline stepSteady]) {
                return false;
            }
        }
        // 65th ADD on full book
        sys0_virtual_clock_advance(&vclk, 5ULL);
        if (![pipeline hotStep:(struct hft_wire_frame){
                .order_id = 9999ULL, .ttl_ticks = 0ULL, .price_ticks = 9500u,
                .qty_lots = 10u, .msg_kind = HFT_MSG_ADD_BID, .instrument_id = 1u, .wire_seq = seq++ }]) {
            return false;
        }
        out_rep->live_rejected_adds = [pipeline rejectedAddCount];

        static uint8_t final_vobj[4096] veriObjC(aligned(8));
        size_t final_len = [pipeline serializeStateVobj:final_vobj cap:sizeof(final_vobj)];
        static uint8_t jnl_vobj[32768] veriObjC(aligned(8));
        size_t jnl_len = [pipeline exportJournalVobj:jnl_vobj cap:sizeof(jnl_vobj)];

        static uint8_t mem_rb[8192] veriObjC(aligned(64));
        struct veriobjc_stack arena_rb;
        veriobjc_stack_init(&arena_rb, mem_rb, sizeof(mem_rb));
        HftOrderBook *rb = veriobjc_alloc_sealed(HftOrderBook, &arena_rb);
        static struct hft_oo_persisted_state st_rb;
        struct hft_oo_book_replay_ctx rctx;
        if (!hft_oo_book_replay_init(&rctx, rb, &arena_rb, &st_rb, 12000ULL, false)) {
            return false;
        }
        struct rt_journal_replay_report rep;
        out_rep->rejected_add_replay_matches =
            (rt_journal_replay_and_verify_vobj(
                 jnl_vobj, jnl_len, hft_oo_replay_apply_journal_record, &rctx,
                 &st_rb, sizeof(st_rb), 1u, HFT_OO_BOOK_SNAPSHOT_TAG,
                 final_vobj, final_len, &rep) == RT_JOURNAL_REPLAY_OK);
        out_rep->replayed_rejected_adds = [rb rejectedAddCount];
    }

    // Sub-test 2: Drive journal right up to 2 remaining slots, then enqueue a 2-ADD batch
    // so the 2nd ADD would leave 0 room for trailing TOB_DMA_TX. Even after the failed step,
    // replay from the journal MUST match the live book bit-exact!
    {
        static uint8_t arena_backing[65536] veriObjC(aligned(64));
        struct sys0_virtual_clock vclk;
        varena_cap boot_cap = sys0_boot_reserve_arena(
            arena_backing, sizeof(arena_backing), SYS0_ARENA_FLAG_PINNED);
        struct veriobjc_stack boot_arena;
        if (!sys0_arena_cap_bind_stack(boot_cap, &boot_arena)) {
            return false;
        }
        HftFeedPipeline         *pipeline   = veriobjc_alloc_sealed(HftFeedPipeline, &boot_arena);
        HftOrderBook            *book       = veriobjc_alloc_sealed(HftOrderBook, &boot_arena);
        HftLedger               *ledger     = veriobjc_alloc_sealed(HftLedger, &boot_arena);
        HftAuditChannel         *audit      = veriobjc_alloc_sealed(HftAuditChannel, &boot_arena);
        HftPollableRunloop      *runloop    = veriobjc_alloc_sealed(HftPollableRunloop, &boot_arena);
        HftQuoteTimerPollable   *timer_poll = veriobjc_alloc_sealed(HftQuoteTimerPollable, &boot_arena);
        HftMarketDataRxPollable *rx_poll    = veriobjc_alloc_sealed(HftMarketDataRxPollable, &boot_arena);
        HftBatchAckPollable     *ack_poll   = veriobjc_alloc_sealed(HftBatchAckPollable, &boot_arena);
        if (!pipeline || ![pipeline bootWithClock:&vclk arenaCap:boot_cap steadyArena:&boot_arena
                                     initialTicks:15000ULL book:book ledger:ledger audit:audit
                                          runloop:runloop timerPoll:timer_poll rxPoll:rx_poll ackPoll:ack_poll]) {
            return false;
        }
        uint32_t seq = 1u;
        // Seed 1 resting order (2 journal records)
        sys0_virtual_clock_advance(&vclk, 1ULL);
        if (![pipeline hotStep:(struct hft_wire_frame){
                .order_id = 3001ULL, .ttl_ticks = 0ULL, .price_ticks = 9000u,
                .qty_lots = 10u, .msg_kind = HFT_MSG_ADD_BID, .instrument_id = 1u, .wire_seq = seq++ }]) {
            return false;
        }
        // Advance in 2-ADD batches (3 records each) or 1-MODIFY steps (2 records each) until
        // a 2-ADD batch fails stepSteady due to journal saturation
        bool saw_fail = false;
        for (uint32_t k = 0u; k < 200u; ++k) {
            sys0_virtual_clock_advance(&vclk, 1ULL);
            if (![pipeline enqueueWireFrame:(struct hft_wire_frame){
                    .order_id = 3001ULL, .ttl_ticks = 0ULL, .price_ticks = 9000u,
                    .qty_lots = 11u + (k & 31u), .msg_kind = HFT_MSG_MODIFY_QTY,
                    .instrument_id = 1u, .wire_seq = seq++ }] ||
                ![pipeline enqueueWireFrame:(struct hft_wire_frame){
                    .order_id = 4000ULL + k, .ttl_ticks = 0ULL, .price_ticks = 9010u + (k & 31u),
                    .qty_lots = 5u, .msg_kind = HFT_MSG_ADD_ASK,
                    .instrument_id = 1u, .wire_seq = seq++ }]) {
                return false;
            }
            if (![pipeline stepSteady]) {
                saw_fail = true;
                break;
            }
        }
        static uint8_t final_vobj[4096] veriObjC(aligned(8));
        size_t final_len = [pipeline serializeStateVobj:final_vobj cap:sizeof(final_vobj)];
        static uint8_t jnl_vobj[32768] veriObjC(aligned(8));
        size_t jnl_len = [pipeline exportJournalVobj:jnl_vobj cap:sizeof(jnl_vobj)];

        static uint8_t mem_rb[8192] veriObjC(aligned(64));
        struct veriobjc_stack arena_rb;
        veriobjc_stack_init(&arena_rb, mem_rb, sizeof(mem_rb));
        HftOrderBook *rb = veriobjc_alloc_sealed(HftOrderBook, &arena_rb);
        static struct hft_oo_persisted_state st_rb;
        struct hft_oo_book_replay_ctx rctx;
        if (!hft_oo_book_replay_init(&rctx, rb, &arena_rb, &st_rb, 15000ULL, false)) {
            return false;
        }
        struct rt_journal_replay_report rep;
        bool replay_ok =
            (rt_journal_replay_and_verify_vobj(
                 jnl_vobj, jnl_len, hft_oo_replay_apply_journal_record, &rctx,
                 &st_rb, sizeof(st_rb), 1u, HFT_OO_BOOK_SNAPSHOT_TAG,
                 final_vobj, final_len, &rep) == RT_JOURNAL_REPLAY_OK);
        out_rep->failed_append_replay_matches_live = (saw_fail && replay_ok);
    }
    return true;
}

veriObjC(cold, effect_io, effect_blocking)
bool hft_oo_probe_sweep_a4_timer_refusal_fails_add(struct hft_oo_probe_a4_report *out_rep) {
    if (!out_rep) {
        return false;
    }
    __builtin_memset(out_rep, 0, sizeof(*out_rep));

    static uint8_t arena_backing[65536] veriObjC(aligned(64));
    struct sys0_virtual_clock vclk;
    varena_cap boot_cap = sys0_boot_reserve_arena(
        arena_backing, sizeof(arena_backing), SYS0_ARENA_FLAG_PINNED);
    struct veriobjc_stack boot_arena;
    if (!sys0_arena_cap_bind_stack(boot_cap, &boot_arena)) {
        return false;
    }
    HftFeedPipeline         *pipeline   = veriobjc_alloc_sealed(HftFeedPipeline, &boot_arena);
    HftOrderBook            *book       = veriobjc_alloc_sealed(HftOrderBook, &boot_arena);
    HftLedger               *ledger     = veriobjc_alloc_sealed(HftLedger, &boot_arena);
    HftAuditChannel         *audit      = veriobjc_alloc_sealed(HftAuditChannel, &boot_arena);
    HftPollableRunloop      *runloop    = veriobjc_alloc_sealed(HftPollableRunloop, &boot_arena);
    HftQuoteTimerPollable   *timer_poll = veriobjc_alloc_sealed(HftQuoteTimerPollable, &boot_arena);
    HftMarketDataRxPollable *rx_poll    = veriobjc_alloc_sealed(HftMarketDataRxPollable, &boot_arena);
    HftBatchAckPollable     *ack_poll   = veriobjc_alloc_sealed(HftBatchAckPollable, &boot_arena);
    if (!pipeline || ![pipeline bootWithClock:&vclk arenaCap:boot_cap steadyArena:&boot_arena
                                 initialTicks:20000ULL book:book ledger:ledger audit:audit
                                      runloop:runloop timerPoll:timer_poll rxPoll:rx_poll ackPoll:ack_poll]) {
        return false;
    }

    // ttl_ticks = 100000ULL exceeds HftOoQuoteTimerWheel's 4096-tick horizon -> schedule refuses!
    sys0_virtual_clock_advance(&vclk, 5ULL);
    if (![pipeline hotStep:(struct hft_wire_frame){
            .order_id = 777ULL, .ttl_ticks = 100000ULL, .price_ticks = 10050u,
            .qty_lots = 20u, .msg_kind = HFT_MSG_ADD_BID, .instrument_id = 1u, .wire_seq = 1u }]) {
        return false;
    }

    struct hft_book_snapshot_v1 snap;
    [pipeline computeSnapshot:&snap];
    out_rep->live_active_orders = snap.active_order_count;
    out_rep->live_rejected_adds = [pipeline rejectedAddCount];

    static uint8_t final_vobj[4096] veriObjC(aligned(8));
    size_t final_len = [pipeline serializeStateVobj:final_vobj cap:sizeof(final_vobj)];
    static uint8_t jnl_vobj[16384] veriObjC(aligned(8));
    size_t jnl_len = [pipeline exportJournalVobj:jnl_vobj cap:sizeof(jnl_vobj)];

    static uint8_t mem_rb[8192] veriObjC(aligned(64));
    struct veriobjc_stack arena_rb;
    veriobjc_stack_init(&arena_rb, mem_rb, sizeof(mem_rb));
    HftOrderBook *rb = veriobjc_alloc_sealed(HftOrderBook, &arena_rb);
    static struct hft_oo_persisted_state st_rb;
    struct hft_oo_book_replay_ctx rctx;
    if (!hft_oo_book_replay_init(&rctx, rb, &arena_rb, &st_rb, 20000ULL, false)) {
        return false;
    }
    struct rt_journal_replay_report rep;
    out_rep->replay_ok =
        (rt_journal_replay_and_verify_vobj(
             jnl_vobj, jnl_len, hft_oo_replay_apply_journal_record, &rctx,
             &st_rb, sizeof(st_rb), 1u, HFT_OO_BOOK_SNAPSHOT_TAG,
             final_vobj, final_len, &rep) == RT_JOURNAL_REPLAY_OK);
    return true;
}

veriObjC(cold, effect_io, effect_blocking)
bool hft_oo_probe_sweep_a6_unknown_modify_and_cancel(struct hft_oo_probe_a6_report *out_rep) {
    if (!out_rep) {
        return false;
    }
    __builtin_memset(out_rep, 0, sizeof(*out_rep));

    static uint8_t arena_backing[65536] veriObjC(aligned(64));
    struct sys0_virtual_clock vclk;
    varena_cap boot_cap = sys0_boot_reserve_arena(
        arena_backing, sizeof(arena_backing), SYS0_ARENA_FLAG_PINNED);
    struct veriobjc_stack boot_arena;
    if (!sys0_arena_cap_bind_stack(boot_cap, &boot_arena)) {
        return false;
    }
    HftFeedPipeline         *pipeline   = veriobjc_alloc_sealed(HftFeedPipeline, &boot_arena);
    HftOrderBook            *book       = veriobjc_alloc_sealed(HftOrderBook, &boot_arena);
    HftLedger               *ledger     = veriobjc_alloc_sealed(HftLedger, &boot_arena);
    HftAuditChannel         *audit      = veriobjc_alloc_sealed(HftAuditChannel, &boot_arena);
    HftPollableRunloop      *runloop    = veriobjc_alloc_sealed(HftPollableRunloop, &boot_arena);
    HftQuoteTimerPollable   *timer_poll = veriobjc_alloc_sealed(HftQuoteTimerPollable, &boot_arena);
    HftMarketDataRxPollable *rx_poll    = veriobjc_alloc_sealed(HftMarketDataRxPollable, &boot_arena);
    HftBatchAckPollable     *ack_poll   = veriobjc_alloc_sealed(HftBatchAckPollable, &boot_arena);
    if (!pipeline || ![pipeline bootWithClock:&vclk arenaCap:boot_cap steadyArena:&boot_arena
                                 initialTicks:25000ULL book:book ledger:ledger audit:audit
                                      runloop:runloop timerPoll:timer_poll rxPoll:rx_poll ackPoll:ack_poll]) {
        return false;
    }

    sys0_virtual_clock_advance(&vclk, 5ULL);
    if (![pipeline enqueueWireFrame:(struct hft_wire_frame){
            .order_id = 77777ULL, .ttl_ticks = 0ULL, .price_ticks = 10010u,
            .qty_lots = 25u, .msg_kind = HFT_MSG_MODIFY_QTY, .instrument_id = 1u, .wire_seq = 1u }] ||
        ![pipeline enqueueWireFrame:(struct hft_wire_frame){
            .order_id = 88888ULL, .ttl_ticks = 0ULL, .price_ticks = 0u,
            .qty_lots = 0u, .msg_kind = HFT_MSG_CANCEL, .instrument_id = 1u, .wire_seq = 2u }] ||
        ![pipeline stepSteady]) {
        return false;
    }

    out_rep->live_unknown_modifies = [pipeline unknownModifyCount];
    out_rep->live_unknown_cancels  = [pipeline unknownCancelCount];

    static uint8_t final_vobj[4096] veriObjC(aligned(8));
    size_t final_len = [pipeline serializeStateVobj:final_vobj cap:sizeof(final_vobj)];
    static uint8_t jnl_vobj[16384] veriObjC(aligned(8));
    size_t jnl_len = [pipeline exportJournalVobj:jnl_vobj cap:sizeof(jnl_vobj)];

    static uint8_t mem_rb[8192] veriObjC(aligned(64));
    struct veriobjc_stack arena_rb;
    veriobjc_stack_init(&arena_rb, mem_rb, sizeof(mem_rb));
    HftOrderBook *rb = veriobjc_alloc_sealed(HftOrderBook, &arena_rb);
    static struct hft_oo_persisted_state st_rb;
    struct hft_oo_book_replay_ctx rctx;
    if (!hft_oo_book_replay_init(&rctx, rb, &arena_rb, &st_rb, 25000ULL, false)) {
        return false;
    }
    struct rt_journal_replay_report rep;
    out_rep->replay_ok =
        (rt_journal_replay_and_verify_vobj(
             jnl_vobj, jnl_len, hft_oo_replay_apply_journal_record, &rctx,
             &st_rb, sizeof(st_rb), 1u, HFT_OO_BOOK_SNAPSHOT_TAG,
             final_vobj, final_len, &rep) == RT_JOURNAL_REPLAY_OK);
    out_rep->replayed_unknown_modifies = [rb unknownModifyCount];
    out_rep->replayed_unknown_cancels  = [rb unknownCancelCount];
    return true;
}

veriObjC(cold, effect_io, effect_blocking)
bool hft_oo_probe_sweep_a1_slot_reclamation_65_cycles(struct hft_oo_probe_a1_report *out_rep) {
    if (!out_rep) {
        return false;
    }
    __builtin_memset(out_rep, 0, sizeof(*out_rep));

    static uint8_t arena_backing[65536] veriObjC(aligned(64));
    struct sys0_virtual_clock vclk;
    varena_cap boot_cap = sys0_boot_reserve_arena(
        arena_backing, sizeof(arena_backing), SYS0_ARENA_FLAG_PINNED);
    struct veriobjc_stack boot_arena;
    if (!sys0_arena_cap_bind_stack(boot_cap, &boot_arena)) {
        return false;
    }
    HftFeedPipeline         *pipeline   = veriobjc_alloc_sealed(HftFeedPipeline, &boot_arena);
    HftOrderBook            *book       = veriobjc_alloc_sealed(HftOrderBook, &boot_arena);
    HftLedger               *ledger     = veriobjc_alloc_sealed(HftLedger, &boot_arena);
    HftAuditChannel         *audit      = veriobjc_alloc_sealed(HftAuditChannel, &boot_arena);
    HftPollableRunloop      *runloop    = veriobjc_alloc_sealed(HftPollableRunloop, &boot_arena);
    HftQuoteTimerPollable   *timer_poll = veriobjc_alloc_sealed(HftQuoteTimerPollable, &boot_arena);
    HftMarketDataRxPollable *rx_poll    = veriobjc_alloc_sealed(HftMarketDataRxPollable, &boot_arena);
    HftBatchAckPollable     *ack_poll   = veriobjc_alloc_sealed(HftBatchAckPollable, &boot_arena);
    if (!pipeline || ![pipeline bootWithClock:&vclk arenaCap:boot_cap steadyArena:&boot_arena
                                 initialTicks:30000ULL book:book ledger:ledger audit:audit
                                      runloop:runloop timerPoll:timer_poll rxPoll:rx_poll ackPoll:ack_poll]) {
        return false;
    }

    static uint8_t mid_vobj[4096] veriObjC(aligned(8));
    size_t mid_len = 0u;
    uint64_t ckpt_seq = 0ULL;

    // 64 add + cancel cycles on distinct IDs (batched 4 cycles = 8 wire frames per step)
    uint32_t seq = 1u;
    for (uint32_t group = 0u; group < 16u; ++group) {
        sys0_virtual_clock_advance(&vclk, 5ULL);
        for (uint32_t k = 0u; k < 4u; ++k) {
            uint64_t oid = 50001ULL + (uint64_t)(group * 4u + k);
            if (![pipeline enqueueWireFrame:(struct hft_wire_frame){
                    .order_id = oid, .ttl_ticks = 200ULL, .price_ticks = 10100u + k,
                    .qty_lots = 15u, .msg_kind = HFT_MSG_ADD_BID, .instrument_id = 1u, .wire_seq = seq++ }] ||
                ![pipeline enqueueWireFrame:(struct hft_wire_frame){
                    .order_id = oid, .ttl_ticks = 0ULL, .price_ticks = 0u,
                    .qty_lots = 0u, .msg_kind = HFT_MSG_CANCEL, .instrument_id = 1u, .wire_seq = seq++ }]) {
                return false;
            }
        }
        if (![pipeline stepSteady]) {
            return false;
        }
        if (group == 7u) {
            if (![pipeline markCheckpointSteady:mid_vobj
                                            cap:sizeof(mid_vobj)
                                        written:&mid_len
                                            seq:&ckpt_seq]) {
                return false;
            }
        }
    }

    // 65th add on distinct ID #50065 MUST reuse a reclaimed slot and rest at 10555
    sys0_virtual_clock_advance(&vclk, 5ULL);
    if (![pipeline hotStep:(struct hft_wire_frame){
            .order_id = 50065ULL, .ttl_ticks = 200ULL, .price_ticks = 10555u,
            .qty_lots = 42u, .msg_kind = HFT_MSG_ADD_BID, .instrument_id = 1u, .wire_seq = seq++ }]) {
        return false;
    }

    struct hft_book_snapshot_v1 snap;
    [pipeline computeSnapshot:&snap];
    out_rep->live_active_orders  = snap.active_order_count;
    out_rep->live_best_bid_ticks = snap.best_bid_ticks;

    static uint8_t final_vobj[4096] veriObjC(aligned(8));
    size_t final_len = [pipeline serializeStateVobj:final_vobj cap:sizeof(final_vobj)];
    static uint8_t jnl_vobj[32768] veriObjC(aligned(8));
    size_t jnl_len = [pipeline exportJournalVobj:jnl_vobj cap:sizeof(jnl_vobj)];

    static uint8_t mem_full[8192] veriObjC(aligned(64));
    struct veriobjc_stack arena_full;
    veriobjc_stack_init(&arena_full, mem_full, sizeof(mem_full));
    HftOrderBook *rb_full = veriobjc_alloc_sealed(HftOrderBook, &arena_full);
    static struct hft_oo_persisted_state st_full;
    struct hft_oo_book_replay_ctx rctx_full;
    if (!hft_oo_book_replay_init(&rctx_full, rb_full, &arena_full, &st_full, 30000ULL, false)) {
        return false;
    }
    struct rt_journal_replay_report rep_full;
    out_rep->full_replay_ok =
        (rt_journal_replay_and_verify_vobj(
             jnl_vobj, jnl_len, hft_oo_replay_apply_journal_record, &rctx_full,
             &st_full, sizeof(st_full), 1u, HFT_OO_BOOK_SNAPSHOT_TAG,
             final_vobj, final_len, &rep_full) == RT_JOURNAL_REPLAY_OK);

    static uint8_t mem_ckpt[8192] veriObjC(aligned(64));
    struct veriobjc_stack arena_ckpt;
    veriobjc_stack_init(&arena_ckpt, mem_ckpt, sizeof(mem_ckpt));
    HftOrderBook *rb_ckpt = veriobjc_alloc_sealed(HftOrderBook, &arena_ckpt);
    static struct hft_oo_persisted_state st_ckpt;
    struct hft_oo_book_replay_ctx rctx_ckpt;
    if (!hft_oo_book_replay_init(&rctx_ckpt, rb_ckpt, &arena_ckpt, &st_ckpt, 0ULL, true)) {
        return false;
    }
    struct rt_journal_replay_report rep_ckpt;
    out_rep->ckpt_replay_ok =
        (rt_journal_replay_from_checkpoint_vobj(
             jnl_vobj, jnl_len, (uint32_t)ckpt_seq, mid_vobj, mid_len,
             hft_oo_replay_apply_journal_record, &rctx_ckpt,
             &st_ckpt, sizeof(st_ckpt), 1u, HFT_OO_BOOK_SNAPSHOT_TAG,
             final_vobj, final_len, &rep_ckpt) == RT_JOURNAL_REPLAY_OK);
    return true;
}

veriObjC(cold, effect_io, effect_blocking)
bool hft_oo_probe_sweep_b8_error_protocol(struct hft_oo_probe_b8_report *out_rep) {
    if (!out_rep) {
        return false;
    }
    __builtin_memset(out_rep, 0, sizeof(*out_rep));

    // 1. Pollable failing with HFT_POLL_ERR_INVALID_STATE (1u) + clock regression
    {
        static uint8_t arena_mem[1024] veriObjC(aligned(64));
        struct veriobjc_stack arena;
        veriobjc_stack_init(&arena, arena_mem, sizeof(arena_mem));
        HftUnoverriddenProbePollable *sub =
            veriobjc_alloc_sealed(HftUnoverriddenProbePollable, &arena);
        HftPollableRunloop *rl =
            veriobjc_alloc_sealed(HftPollableRunloop, &arena);
        if (!sub || !rl) {
            return false;
        }
        [sub initProbe:9u];
        [rl initAtTick:(vticks){ .raw = 100ULL }];
        if (![rl registerPollable:sub budget:4u]) {
            return false;
        }
        struct vrunloop_step_result tr;
        out_rep->invalid_state_step_err =
            (uint32_t)[rl stepAt:(vticks){ .raw = 105ULL } trace:&tr];
        out_rep->clock_regression_step_err =
            (uint32_t)[rl stepAt:(vticks){ .raw = 90ULL } trace:&tr];
    }

    // 2. Pollable failing with HFT_POLL_ERR_JOURNAL_FULL (2u)
    {
        static uint8_t arena_mem[65536] veriObjC(aligned(64));
        struct veriobjc_stack arena;
        veriobjc_stack_init(&arena, arena_mem, sizeof(arena_mem));
        HftOrderBook            *book    = veriobjc_alloc_sealed(HftOrderBook, &arena);
        HftLedger               *ledger  = veriobjc_alloc_sealed(HftLedger, &arena);
        HftAuditChannel         *audit   = veriobjc_alloc_sealed(HftAuditChannel, &arena);
        HftMarketDataRxPollable *rx_poll = veriobjc_alloc_sealed(HftMarketDataRxPollable, &arena);
        HftPollableRunloop      *rl      = veriobjc_alloc_sealed(HftPollableRunloop, &arena);
        if (!book || !ledger || !audit || !rx_poll || !rl) {
            return false;
        }
        if (![book initWithArena:&arena startTick:(vticks){ .raw = 1000ULL }] ||
            ![audit initChannel]) {
            return false;
        }
        [ledger initAtTick:(vticks){ .raw = 1000ULL }];
        [rx_poll initWithBook:book ledger:ledger audit:audit];
        [rl initAtTick:(vticks){ .raw = 1000ULL }];
        if (![rl registerPollable:rx_poll budget:8u]) {
            return false;
        }

        struct vrunloop_step_result tr;
        for (uint32_t k = 0u; k < 260u; ++k) {
            if (![rx_poll enqueueWireFrame:(struct hft_wire_frame){
                    .order_id = 1ULL, .ttl_ticks = 0ULL, .price_ticks = 10000u,
                    .qty_lots = 10u + (k & 31u),
                    .msg_kind = (k == 0u) ? HFT_MSG_ADD_BID : HFT_MSG_MODIFY_QTY,
                    .instrument_id = 1u, .wire_seq = k + 1u }]) {
                return false;
            }
            uint32_t rc = (uint32_t)[rl stepAt:(vticks){ .raw = 1001ULL + k } trace:&tr];
            if (rc != 0u) {
                out_rep->journal_full_step_err = rc;
                break;
            }
        }
    }

    out_rep->errors_are_distinct =
        (out_rep->invalid_state_step_err == HFT_POLL_ERR_INVALID_STATE) &&
        (out_rep->journal_full_step_err == HFT_POLL_ERR_JOURNAL_FULL) &&
        (out_rep->invalid_state_step_err != out_rep->journal_full_step_err) &&
        (out_rep->clock_regression_step_err != out_rep->journal_full_step_err);
    return true;
}
