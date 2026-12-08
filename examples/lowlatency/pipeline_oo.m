// pipeline_oo.m — Task 7f.4 Object-Style Flagship HFT Feed-Handler Slice
//
// Counterpart to `examples/lowlatency/pipeline.m` implemented over
// `feed_book_pipeline_oo.h`:
//   - Step 1: `HftPollable` (`veriObjC(sealed)`) base class + 3 `veriObjC(sealed, final)`
//     subclasses allocated once at `@cold` boot via `veriobjc_alloc_sealed` and
//     stepped through `HftPollable *` base-typed pointers (`0` `void *ctx` poll
//     callbacks, `0` `objc_msgSend`, `<vstd/runloop.h>` untouched).
//   - Step 2: `HftOrderBook` (`veriObjC(sealed, final)`) encapsulating
//     `vblocklist` (`@private`), returning `HftBookAddResult` (`vresult`) on
//     `add`, checking capacity before `vjournal_append_raw`, checking every
//     `vjournal_*` return status, and unifying capacity (`HFT_OO_MAX_ORDERS = 64`)
//     across live book, persisted snapshot, and offline replay.

#include "feed_book_pipeline_oo.h"
#include <host/journal_replay.h>

// Standalone steady-path hot step entry point for `--effects-report` & `llvm-objdump` audit
veriObjC(nolatency)
bool hft_oo_pipeline_hot_step(struct hft_oo_pipeline_ctx *pipe, struct hft_wire_frame wire_msg) {
    if (!hft_oo_pipeline_enqueue_wire(pipe, wire_msg)) {
        return false;
    }
    return hft_oo_pipeline_step_steady(pipe);
}

veriObjC(cold, effect_io, effect_blocking)
static int verify_nine_concurrent_orders_oo_(void) {
    static uint8_t arena_backing[16384] veriObjC(aligned(64));
    struct hft_oo_pipeline_ctx pipe;
    struct sys0_virtual_clock vclk;

    if (!hft_oo_pipeline_boot_init_arena(
            &pipe, &vclk, arena_backing, sizeof(arena_backing), 5000ULL)) {
        return 20;
    }
    HftOrderBook *book = veriobjc_alloc_sealed(HftOrderBook, &pipe.steady_arena);
    HftQuoteTimerPollable *timer_poll =
        veriobjc_alloc_sealed(HftQuoteTimerPollable, &pipe.steady_arena);
    HftMarketDataRxPollable *rx_poll =
        veriobjc_alloc_sealed(HftMarketDataRxPollable, &pipe.steady_arena);
    HftBatchAckPollable *ack_poll =
        veriobjc_alloc_sealed(HftBatchAckPollable, &pipe.steady_arena);
    if (!hft_oo_pipeline_boot_bind_objects(&pipe, book, timer_poll, rx_poll, ack_poll)) {
        return 20;
    }

    // Seed 5 orders at t = 5010, then mark a shared-capacity checkpoint
    sys0_virtual_clock_advance(&vclk, 10ULL);
    for (uint32_t i = 0u; i < 5u; ++i) {
        uint16_t kind = ((i & 1u) == 0u) ? HFT_MSG_ADD_BID : HFT_MSG_ADD_ASK;
        uint32_t px   = ((i & 1u) == 0u) ? (10000u + i) : (10200u + i);
        if (!hft_oo_pipeline_enqueue_wire(&pipe, (struct hft_wire_frame){
                (uint64_t)(200u + i), 500ULL, px, 10u + i, kind, 1u, i + 1u })) {
            return 21;
        }
    }
    if (!hft_oo_pipeline_step_steady(&pipe)) {
        return 22;
    }

    static uint8_t mid_vobj[2048] veriObjC(aligned(8));
    size_t mid_len = 0u;
    uint64_t chk_seq = 0ULL;
    if (!hft_oo_pipeline_mark_checkpoint_steady(
            &pipe, mid_vobj, sizeof(mid_vobj), &mid_len, &chk_seq)) {
        return 23;
    }

    // Add orders 6..9 at t = 5020 (9th order sets new best bid = 10099)
    sys0_virtual_clock_advance(&vclk, 10ULL);
    for (uint32_t i = 5u; i < 9u; ++i) {
        uint16_t kind = (i == 8u || (i & 1u) == 0u) ? HFT_MSG_ADD_BID : HFT_MSG_ADD_ASK;
        uint32_t px   = (i == 8u) ? 10099u : (((i & 1u) == 0u) ? (10000u + i) : (10200u + i));
        if (!hft_oo_pipeline_enqueue_wire(&pipe, (struct hft_wire_frame){
                (uint64_t)(200u + i), 500ULL, px, 10u + i, kind, 1u, i + 1u })) {
            return 24;
        }
    }
    if (!hft_oo_pipeline_step_steady(&pipe)) {
        return 25;
    }

    struct hft_book_snapshot_v1 live_snap;
    hft_oo_pipeline_compute_snapshot(&pipe, &live_snap);
    if (live_snap.active_order_count != 9u || live_snap.best_bid_ticks != 10099u) {
        return 26;
    }

    // Legacy 8-slot V1 serializer must fail closed instead of truncating the 9th order
    uint8_t compat_buf[256] veriObjC(aligned(8));
    if (hft_oo_pipeline_serialize_compat_v1_state_vobj(&pipe, compat_buf, sizeof(compat_buf)) != 0u) {
        return 27;
    }

    static uint8_t final_vobj[2048] veriObjC(aligned(8));
    size_t final_len = hft_oo_pipeline_serialize_state_vobj(&pipe, final_vobj, sizeof(final_vobj));
    static uint8_t jnl_vobj[8192] veriObjC(aligned(8));
    size_t jnl_len = hft_oo_pipeline_export_journal_vobj(&pipe, jnl_vobj, sizeof(jnl_vobj));

    static struct hft_oo_persisted_state full_st;
    hft_oo_replay_state_init(&full_st, 5000ULL);
    struct rt_journal_replay_report rep_full;
    if (rt_journal_replay_and_verify_vobj(
            jnl_vobj, jnl_len,
            hft_oo_replay_apply_journal_record, &full_st,
            &full_st, sizeof(full_st), 1u, HFT_OO_BOOK_SNAPSHOT_TAG,
            final_vobj, final_len, &rep_full) != RT_JOURNAL_REPLAY_OK) {
        return 28;
    }

    static struct hft_oo_persisted_state chk_st;
    __builtin_memset(&chk_st, 0, sizeof(chk_st));
    struct rt_journal_replay_report rep_chk;
    if (rt_journal_replay_from_checkpoint_vobj(
            jnl_vobj, jnl_len, (uint32_t)chk_seq, mid_vobj, mid_len,
            hft_oo_replay_apply_journal_record, &chk_st,
            &chk_st, sizeof(chk_st), 1u, HFT_OO_BOOK_SNAPSHOT_TAG,
            final_vobj, final_len, &rep_chk) != RT_JOURNAL_REPLAY_OK) {
        return 29;
    }

    return (full_st.summary.active_order_count == 9u &&
            chk_st.summary.active_order_count == 9u) ? 0 : 30;
}

veriObjC(cold, effect_io, effect_blocking)
int run_hft_oo_reference_pipeline(void) {
    static uint8_t arena_backing[16384] veriObjC(aligned(64));
    struct hft_oo_pipeline_ctx pipe;
    struct sys0_virtual_clock vclk;

    if (!hft_oo_pipeline_boot_init_arena(
            &pipe, &vclk, arena_backing, sizeof(arena_backing), 1000ULL)) {
        return 1;
    }
    HftOrderBook *book = veriobjc_alloc_sealed(HftOrderBook, &pipe.steady_arena);
    HftQuoteTimerPollable *timer_poll =
        veriobjc_alloc_sealed(HftQuoteTimerPollable, &pipe.steady_arena);
    HftMarketDataRxPollable *rx_poll =
        veriobjc_alloc_sealed(HftMarketDataRxPollable, &pipe.steady_arena);
    HftBatchAckPollable *ack_poll =
        veriobjc_alloc_sealed(HftBatchAckPollable, &pipe.steady_arena);
    if (!hft_oo_pipeline_boot_bind_objects(&pipe, book, timer_poll, rx_poll, ack_poll)) {
        return 1;
    }

    // Tick 1010: resting Bid #101 (TTL 40 -> expires 1050) + resting Ask #102 (TTL 200)
    sys0_virtual_clock_advance(&vclk, 10ULL);
    if (!hft_oo_pipeline_enqueue_wire(&pipe, (struct hft_wire_frame){
            101ULL, 40ULL, 10000u, 50u, HFT_MSG_ADD_BID, 1u, 1u }) ||
        !hft_oo_pipeline_enqueue_wire(&pipe, (struct hft_wire_frame){
            102ULL, 200ULL, 10005u, 40u, HFT_MSG_ADD_ASK, 1u, 2u }) ||
        !hft_oo_pipeline_step_steady(&pipe)) {
        return 2;
    }

    // Tick 1020: tighter Bid #103 + Modify Ask #102 -> mark V1-compatible checkpoint (seq = 6)
    sys0_virtual_clock_advance(&vclk, 10ULL);
    if (!hft_oo_pipeline_enqueue_wire(&pipe, (struct hft_wire_frame){
            103ULL, 200ULL, 10002u, 30u, HFT_MSG_ADD_BID, 1u, 3u }) ||
        !hft_oo_pipeline_enqueue_wire(&pipe, (struct hft_wire_frame){
            102ULL, 0ULL, 10005u, 60u, HFT_MSG_MODIFY_QTY, 1u, 4u }) ||
        !hft_oo_pipeline_step_steady(&pipe)) {
        return 3;
    }

    uint8_t mid_vobj[256] veriObjC(aligned(8));
    size_t mid_vobj_len = 0u;
    uint64_t chk_seq = 0ULL;
    if (!hft_oo_pipeline_mark_compat_v1_checkpoint_steady(
            &pipe, mid_vobj, sizeof(mid_vobj), &mid_vobj_len, &chk_seq)) {
        return 4;
    }

    // Tick 1030: Trade 20 lots on Bid #103 -> cold drain -> Tick 1060 expire #101 + cancel #103
    sys0_virtual_clock_advance(&vclk, 10ULL);
    if (!hft_oo_pipeline_hot_step(&pipe, (struct hft_wire_frame){
            103ULL, 0ULL, 10002u, 20u, HFT_MSG_TRADE, 1u, 5u })) {
        return 5;
    }

    uint32_t cold_done = 0u;
    if (!hft_oo_pipeline_cold_drain_once(&pipe, &cold_done) || cold_done == 0u) {
        return 6;
    }

    sys0_virtual_clock_advance(&vclk, 30ULL);
    if (!hft_oo_pipeline_hot_step(&pipe, (struct hft_wire_frame){
            103ULL, 0ULL, 0u, 0u, HFT_MSG_CANCEL, 1u, 6u })) {
        return 7;
    }

    uint8_t final_vobj[256] veriObjC(aligned(8));
    size_t final_vobj_len =
        hft_oo_pipeline_serialize_compat_v1_state_vobj(&pipe, final_vobj, sizeof(final_vobj));
    static uint8_t journal_vobj[8192] veriObjC(aligned(8));
    size_t journal_len =
        hft_oo_pipeline_export_journal_vobj(&pipe, journal_vobj, sizeof(journal_vobj));

    struct hft_persisted_state_v1 full_st;
    hft_oo_compat_v1_replay_state_init(&full_st, 1000ULL);
    struct rt_journal_replay_report rep_full;
    if (rt_journal_replay_and_verify_vobj(
            journal_vobj, journal_len,
            hft_oo_compat_v1_replay_apply_journal_record, &full_st,
            &full_st, sizeof(full_st), 1u, HFT_BOOK_SNAPSHOT_V1_TAG,
            final_vobj, final_vobj_len, &rep_full) != RT_JOURNAL_REPLAY_OK) {
        return 8;
    }

    struct hft_persisted_state_v1 chk_st;
    __builtin_memset(&chk_st, 0, sizeof(chk_st));
    struct rt_journal_replay_report rep_chk;
    if (rt_journal_replay_from_checkpoint_vobj(
            journal_vobj, journal_len, (uint32_t)chk_seq, mid_vobj, mid_vobj_len,
            hft_oo_compat_v1_replay_apply_journal_record, &chk_st,
            &chk_st, sizeof(chk_st), 1u, HFT_BOOK_SNAPSHOT_V1_TAG,
            final_vobj, final_vobj_len, &rep_chk) != RT_JOURNAL_REPLAY_OK) {
        return 9;
    }

    return verify_nine_concurrent_orders_oo_();
}

#ifdef VERIOBJC_EXAMPLE_MAIN
veriObjC(cold, effect_io, effect_blocking)
int main(void) {
    return run_hft_oo_reference_pipeline();
}
#endif
