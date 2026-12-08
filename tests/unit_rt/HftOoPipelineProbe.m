#include "HftOoPipelineProbe.h"
#include "../../examples/lowlatency/feed_book_pipeline_oo.h"
#include <host/journal_replay.h>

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
    static uint8_t arena_backing[16384] veriObjC(aligned(64));
    struct hft_oo_pipeline_ctx pipe;
    struct sys0_virtual_clock vclk;

    if (!hft_oo_pipeline_boot_init_arena(
            &pipe, &vclk, arena_backing, sizeof(arena_backing), 1000ULL)) {
        return false;
    }
    HftOrderBook *book = veriobjc_alloc_sealed(HftOrderBook, &pipe.steady_arena);
    HftQuoteTimerPollable *timer_poll =
        veriobjc_alloc_sealed(HftQuoteTimerPollable, &pipe.steady_arena);
    HftMarketDataRxPollable *rx_poll =
        veriobjc_alloc_sealed(HftMarketDataRxPollable, &pipe.steady_arena);
    HftBatchAckPollable *ack_poll =
        veriobjc_alloc_sealed(HftBatchAckPollable, &pipe.steady_arena);
    if (!hft_oo_pipeline_boot_bind_objects(&pipe, book, timer_poll, rx_poll, ack_poll)) {
        return false;
    }

    // Tick 1010: Bid #101 (TTL 40 -> expires 1050) + Ask #102 (TTL 200)
    sys0_virtual_clock_advance(&vclk, 10ULL);
    if (!hft_oo_pipeline_enqueue_wire(&pipe, (struct hft_wire_frame){
            101ULL, 40ULL, 10000u, 50u, HFT_MSG_ADD_BID, 1u, 1u }) ||
        !hft_oo_pipeline_enqueue_wire(&pipe, (struct hft_wire_frame){
            102ULL, 200ULL, 10005u, 40u, HFT_MSG_ADD_ASK, 1u, 2u }) ||
        !hft_oo_pipeline_step_steady(&pipe)) {
        return false;
    }

    // Tick 1020: Bid #103 + Modify Ask #102 -> V1-compatible checkpoint at seq = 6
    sys0_virtual_clock_advance(&vclk, 10ULL);
    if (!hft_oo_pipeline_enqueue_wire(&pipe, (struct hft_wire_frame){
            103ULL, 200ULL, 10002u, 30u, HFT_MSG_ADD_BID, 1u, 3u }) ||
        !hft_oo_pipeline_enqueue_wire(&pipe, (struct hft_wire_frame){
            102ULL, 0ULL, 10005u, 60u, HFT_MSG_MODIFY_QTY, 1u, 4u }) ||
        !hft_oo_pipeline_step_steady(&pipe)) {
        return false;
    }

    if (!hft_oo_pipeline_mark_compat_v1_checkpoint_steady(
            &pipe, out_ckpt, ckpt_cap, out_ckpt_len, out_ckpt_seq)) {
        return false;
    }

    // Tick 1030: Trade 20 lots on Bid #103 -> cold drain -> Tick 1060 expire #101 + cancel #103 + ack
    sys0_virtual_clock_advance(&vclk, 10ULL);
    if (!hft_oo_pipeline_enqueue_wire(&pipe, (struct hft_wire_frame){
            103ULL, 0ULL, 10002u, 20u, HFT_MSG_TRADE, 1u, 5u }) ||
        !hft_oo_pipeline_step_steady(&pipe)) {
        return false;
    }

    uint32_t cold_done = 0u;
    if (!hft_oo_pipeline_cold_drain_once(&pipe, &cold_done) || cold_done == 0u) {
        return false;
    }

    sys0_virtual_clock_advance(&vclk, 30ULL);
    if (!hft_oo_pipeline_enqueue_wire(&pipe, (struct hft_wire_frame){
            103ULL, 0ULL, 0u, 0u, HFT_MSG_CANCEL, 1u, 6u }) ||
        !hft_oo_pipeline_step_steady(&pipe)) {
        return false;
    }

    *out_final_len = hft_oo_pipeline_serialize_compat_v1_state_vobj(&pipe, out_final, final_cap);
    *out_jnl_len   = hft_oo_pipeline_export_journal_vobj(&pipe, out_jnl, jnl_cap);
    return (*out_final_len > 0u) && (*out_jnl_len > 0u);
}

veriObjC(cold, effect_io, effect_blocking)
bool hft_oo_probe_run_nine_orders_and_replay(
    struct hft_oo_probe_nine_report *out_rep
) {
    if (!out_rep) {
        return false;
    }
    __builtin_memset(out_rep, 0, sizeof(*out_rep));

    static uint8_t arena_backing[16384] veriObjC(aligned(64));
    struct hft_oo_pipeline_ctx pipe;
    struct sys0_virtual_clock vclk;

    if (!hft_oo_pipeline_boot_init_arena(
            &pipe, &vclk, arena_backing, sizeof(arena_backing), 4000ULL)) {
        return false;
    }
    HftOrderBook *book = veriobjc_alloc_sealed(HftOrderBook, &pipe.steady_arena);
    HftQuoteTimerPollable *timer_poll =
        veriobjc_alloc_sealed(HftQuoteTimerPollable, &pipe.steady_arena);
    HftMarketDataRxPollable *rx_poll =
        veriobjc_alloc_sealed(HftMarketDataRxPollable, &pipe.steady_arena);
    HftBatchAckPollable *ack_poll =
        veriobjc_alloc_sealed(HftBatchAckPollable, &pipe.steady_arena);
    if (!hft_oo_pipeline_boot_bind_objects(&pipe, book, timer_poll, rx_poll, ack_poll)) {
        return false;
    }

    // Batch 1 (t = 4010): 5 concurrent resting orders
    sys0_virtual_clock_advance(&vclk, 10ULL);
    for (uint32_t i = 0u; i < 5u; ++i) {
        uint16_t kind = ((i & 1u) == 0u) ? HFT_MSG_ADD_BID : HFT_MSG_ADD_ASK;
        uint32_t px   = ((i & 1u) == 0u) ? (10010u + i) : (10210u + i);
        if (!hft_oo_pipeline_enqueue_wire(&pipe, (struct hft_wire_frame){
                (uint64_t)(500u + i), 1000ULL, px, 20u + i, kind, 1u, i + 1u })) {
            return false;
        }
    }
    if (!hft_oo_pipeline_step_steady(&pipe)) {
        return false;
    }

    static uint8_t mid_vobj[2048] veriObjC(aligned(8));
    size_t mid_len = 0u;
    uint64_t ckpt_seq = 0ULL;
    if (!hft_oo_pipeline_mark_checkpoint_steady(
            &pipe, mid_vobj, sizeof(mid_vobj), &mid_len, &ckpt_seq)) {
        return false;
    }

    // Batch 2 (t = 4020): orders 6..9; 9th order (i == 8) sets best bid = 10099
    sys0_virtual_clock_advance(&vclk, 10ULL);
    for (uint32_t i = 5u; i < 9u; ++i) {
        uint16_t kind = (i == 8u || (i & 1u) == 0u) ? HFT_MSG_ADD_BID : HFT_MSG_ADD_ASK;
        uint32_t px   = (i == 8u) ? 10099u : (((i & 1u) == 0u) ? (10010u + i) : (10210u + i));
        if (!hft_oo_pipeline_enqueue_wire(&pipe, (struct hft_wire_frame){
                (uint64_t)(500u + i), 1000ULL, px, 20u + i, kind, 1u, i + 1u })) {
            return false;
        }
    }
    if (!hft_oo_pipeline_step_steady(&pipe)) {
        return false;
    }

    struct hft_book_snapshot_v1 live_snap;
    hft_oo_pipeline_compute_snapshot(&pipe, &live_snap);
    out_rep->live_active_orders  = live_snap.active_order_count;
    out_rep->live_best_bid_ticks = live_snap.best_bid_ticks;

    uint8_t compat_buf[256] veriObjC(aligned(8));
    size_t compat_len =
        hft_oo_pipeline_serialize_compat_v1_state_vobj(&pipe, compat_buf, sizeof(compat_buf));
    out_rep->compat_v1_rejected_truncation = (compat_len == 0u);

    static uint8_t final_vobj[2048] veriObjC(aligned(8));
    size_t final_len = hft_oo_pipeline_serialize_state_vobj(&pipe, final_vobj, sizeof(final_vobj));
    static uint8_t jnl_vobj[8192] veriObjC(aligned(8));
    size_t jnl_len = hft_oo_pipeline_export_journal_vobj(&pipe, jnl_vobj, sizeof(jnl_vobj));
    if (final_len == 0u || jnl_len == 0u) {
        return false;
    }

    static struct hft_oo_persisted_state full_st;
    hft_oo_replay_state_init(&full_st, 4000ULL);
    struct rt_journal_replay_report rep_full;
    if (rt_journal_replay_and_verify_vobj(
            jnl_vobj, jnl_len,
            hft_oo_replay_apply_journal_record, &full_st,
            &full_st, sizeof(full_st), 1u, HFT_OO_BOOK_SNAPSHOT_TAG,
            final_vobj, final_len, &rep_full) == RT_JOURNAL_REPLAY_OK) {
        out_rep->full_replay_ok          = true;
        out_rep->full_records_replayed   = rep_full.records_replayed;
        out_rep->replayed_active_orders  = full_st.summary.active_order_count;
        out_rep->replayed_best_bid_ticks = full_st.summary.best_bid_ticks;
    }

    static struct hft_oo_persisted_state ckpt_st;
    __builtin_memset(&ckpt_st, 0, sizeof(ckpt_st));
    struct rt_journal_replay_report rep_ckpt;
    if (rt_journal_replay_from_checkpoint_vobj(
            jnl_vobj, jnl_len, (uint32_t)ckpt_seq, mid_vobj, mid_len,
            hft_oo_replay_apply_journal_record, &ckpt_st,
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

    static uint8_t arena_backing[16384] veriObjC(aligned(64));
    struct hft_oo_pipeline_ctx pipe;
    struct sys0_virtual_clock vclk;

    if (!hft_oo_pipeline_boot_init_arena(
            &pipe, &vclk, arena_backing, sizeof(arena_backing), 8000ULL)) {
        return false;
    }
    HftOrderBook *book = veriobjc_alloc_sealed(HftOrderBook, &pipe.steady_arena);
    HftQuoteTimerPollable *timer_poll =
        veriobjc_alloc_sealed(HftQuoteTimerPollable, &pipe.steady_arena);
    HftMarketDataRxPollable *rx_poll =
        veriobjc_alloc_sealed(HftMarketDataRxPollable, &pipe.steady_arena);
    HftBatchAckPollable *ack_poll =
        veriobjc_alloc_sealed(HftBatchAckPollable, &pipe.steady_arena);
    if (!hft_oo_pipeline_boot_bind_objects(&pipe, book, timer_poll, rx_poll, ack_poll)) {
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
            if (!hft_oo_pipeline_enqueue_wire(&pipe, (struct hft_wire_frame){
                    (uint64_t)(1000u + idx), 0ULL, px, 10u, kind, 1u, seq++ })) {
                return false;
            }
        }
        if (!hft_oo_pipeline_step_steady(&pipe)) {
            return false;
        }
    }

    // 1. Direct add on full OrderBook MUST return a failed vresult
    vticks now = sys0_virtual_clock_read(&vclk);
    HftBookAddResult direct_res = [pipe.book addOrderId:9999ULL
                                                   side:HFT_SIDE_BID
                                             priceTicks:9100u
                                                qtyLots:15u
                                               ttlTicks:0ULL
                                                    now:now
                                                 timers:&pipe.timers];
    out_rep->direct_add_when_full_returned_err = !vresult_is_ok(direct_res);

    // 2. Wire-enqueued 65th add MUST be rejected before journal append so live & replay agree
    sys0_virtual_clock_advance(&vclk, 5ULL);
    if (!hft_oo_pipeline_enqueue_wire(&pipe, (struct hft_wire_frame){
            9998ULL, 0ULL, 9101u, 25u, HFT_MSG_ADD_BID, 1u, seq++ }) ||
        !hft_oo_pipeline_step_steady(&pipe)) {
        return false;
    }

    struct hft_book_snapshot_v1 live_snap;
    hft_oo_pipeline_compute_snapshot(&pipe, &live_snap);
    out_rep->live_active_orders = live_snap.active_order_count;
    out_rep->rejected_adds      = [pipe.book rejectedAddCount];

    static uint8_t final_vobj[2048] veriObjC(aligned(8));
    size_t final_len = hft_oo_pipeline_serialize_state_vobj(&pipe, final_vobj, sizeof(final_vobj));
    static uint8_t jnl_vobj[16384] veriObjC(aligned(8));
    size_t jnl_len = hft_oo_pipeline_export_journal_vobj(&pipe, jnl_vobj, sizeof(jnl_vobj));

    static struct hft_oo_persisted_state replay_st;
    hft_oo_replay_state_init(&replay_st, 8000ULL);
    struct rt_journal_replay_report rep_full;
    if (rt_journal_replay_and_verify_vobj(
            jnl_vobj, jnl_len,
            hft_oo_replay_apply_journal_record, &replay_st,
            &replay_st, sizeof(replay_st), 1u, HFT_OO_BOOK_SNAPSHOT_TAG,
            final_vobj, final_len, &rep_full) == RT_JOURNAL_REPLAY_OK) {
        out_rep->full_book_replay_ok    = true;
        out_rep->replayed_active_orders = replay_st.summary.active_order_count;
    }

    // 3. Saturate the 128-record journal and verify checked journal append fails closed
    bool saw_journal_full_failure = false;
    for (uint32_t step = 0u; step < 64u; ++step) {
        sys0_virtual_clock_advance(&vclk, 1ULL);
        if (!hft_oo_pipeline_enqueue_wire(&pipe, (struct hft_wire_frame){
                1000ULL, 0ULL, 9000u, 11u + step, HFT_MSG_MODIFY_QTY, 1u, seq++ })) {
            return false;
        }
        if (!hft_oo_pipeline_step_steady(&pipe)) {
            saw_journal_full_failure = true;
            break;
        }
    }
    out_rep->step_failed_closed_on_journal_full = saw_journal_full_failure;
    return true;
}
