// pipeline_oo.m — Task 7f.4 Object-Style Flagship HFT Feed-Handler Slice
//
// Counterpart to `examples/lowlatency/pipeline.m` implemented over
// `feed_book_pipeline_oo.h` (+ `feed_book_pipeline_compat_v1.h` for V1 goldens):
//   - Structs for fixed-layout data (`hft_wire_frame`, `hft_book_order`,
//     `hft_tob_tick`, `hft_book_snapshot_v1`, `hft_oo_persisted_state`).
//   - `@sealed` / `@final` classes for stateful components with invariants or
//     variants of behaviour (`HftFeedPipeline`, `HftPollableRunloop`,
//     `HftOrderBook`, `HftLedger`, `HftAuditChannel`, and `HftPollable` ->
//     `HftQuoteTimerPollable`, `HftMarketDataRxPollable`, `HftBatchAckPollable`).
//   - Both live execution and offline replay drive `HftOrderBook` (`B1`).
//   - Uses `pipeline_platform_shims.h` ("one program, two shim sets") so the
//     exact same Objective-C source compiles and links in both hosted CI and
//     the `-ffreestanding -nostdlibinc -mno-sse -nostdlib` bare-metal gate.

#include "feed_book_pipeline_oo.h"
#include "feed_book_pipeline_compat_v1.h"
#include "pipeline_platform_shims.h"

// Standalone steady-path hot step entry point for `--effects-report` & `llvm-objdump` audit
veriObjC(nolatency)
bool hft_oo_pipeline_hot_step(HftFeedPipeline *pipeline, struct hft_wire_frame wire_msg) {
    if (!pipeline) {
        return false;
    }
    return [pipeline hotStep:wire_msg];
}

veriObjC(cold, effect_io, effect_blocking)
static int verify_nine_concurrent_orders_oo_(void) {
    static uint8_t arena_backing[65536] veriObjC(aligned(64));
    struct sys0_virtual_clock vclk;
    varena_cap boot_cap = sys0_boot_reserve_arena(
        arena_backing, sizeof(arena_backing), SYS0_ARENA_FLAG_PINNED);
    struct veriobjc_stack boot_arena;
    if (!sys0_arena_cap_bind_stack(boot_cap, &boot_arena)) {
        return 20;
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
                                 initialTicks:5000ULL
                                         book:book
                                       ledger:ledger
                                        audit:audit
                                      runloop:runloop
                                    timerPoll:timer_poll
                                       rxPoll:rx_poll
                                      ackPoll:ack_poll]) {
        return 20;
    }

    // Seed 5 orders at t = 5010, then mark a shared-capacity checkpoint
    sys0_virtual_clock_advance(&vclk, 10ULL);
    for (uint32_t i = 0u; i < 5u; ++i) {
        uint16_t kind = ((i & 1u) == 0u) ? HFT_MSG_ADD_BID : HFT_MSG_ADD_ASK;
        uint32_t px   = ((i & 1u) == 0u) ? (10000u + i) : (10200u + i);
        if (![pipeline enqueueWireFrame:(struct hft_wire_frame){
                .order_id      = (uint64_t)(200u + i),
                .ttl_ticks     = 500ULL,
                .price_ticks   = px,
                .qty_lots      = 10u + i,
                .msg_kind      = kind,
                .instrument_id = 1u,
                .wire_seq      = i + 1u }]) {
            return 21;
        }
    }
    if (![pipeline stepSteady]) {
        return 22;
    }

    static uint8_t mid_vobj[2048] veriObjC(aligned(8));
    size_t mid_len = 0u;
    uint64_t chk_seq = 0ULL;
    if (![pipeline markCheckpointSteady:mid_vobj
                                    cap:sizeof(mid_vobj)
                                written:&mid_len
                                    seq:&chk_seq]) {
        return 23;
    }

    // Add orders 6..9 at t = 5020 (9th order sets new best bid = 10099)
    sys0_virtual_clock_advance(&vclk, 10ULL);
    for (uint32_t i = 5u; i < 9u; ++i) {
        uint16_t kind = (i == 8u || (i & 1u) == 0u) ? HFT_MSG_ADD_BID : HFT_MSG_ADD_ASK;
        uint32_t px   = (i == 8u) ? 10099u : (((i & 1u) == 0u) ? (10000u + i) : (10200u + i));
        if (![pipeline enqueueWireFrame:(struct hft_wire_frame){
                .order_id      = (uint64_t)(200u + i),
                .ttl_ticks     = 500ULL,
                .price_ticks   = px,
                .qty_lots      = 10u + i,
                .msg_kind      = kind,
                .instrument_id = 1u,
                .wire_seq      = i + 1u }]) {
            return 24;
        }
    }
    if (![pipeline stepSteady]) {
        return 25;
    }

    struct hft_book_snapshot_v1 live_snap;
    [pipeline computeSnapshot:&live_snap];
    if (live_snap.active_order_count != 9u || live_snap.best_bid_ticks != 10099u) {
        return 26;
    }

    // Legacy 8-slot V1 serializer must fail closed instead of truncating the 9th order
    uint8_t compat_buf[256] veriObjC(aligned(8));
    if (hft_oo_compat_v1_serialize_state(pipeline, compat_buf, sizeof(compat_buf)) != 0u) {
        return 27;
    }

    static uint8_t final_vobj[2048] veriObjC(aligned(8));
    size_t final_len = [pipeline serializeStateVobj:final_vobj cap:sizeof(final_vobj)];
    static uint8_t jnl_vobj[8192] veriObjC(aligned(8));
    size_t jnl_len = [pipeline exportJournalVobj:jnl_vobj cap:sizeof(jnl_vobj)];

    // Replay drives a real HftOrderBook instance (`B1`)
    static uint8_t replay_mem_full[8192] veriObjC(aligned(64));
    struct veriobjc_stack replay_arena_full;
    veriobjc_stack_init(&replay_arena_full, replay_mem_full, sizeof(replay_mem_full));
    HftOrderBook *replay_book_full = veriobjc_alloc_sealed(HftOrderBook, &replay_arena_full);
    static struct hft_oo_persisted_state full_st;
    struct hft_oo_book_replay_ctx rctx_full;
    if (!hft_oo_book_replay_init(
            &rctx_full, replay_book_full, &replay_arena_full, &full_st, 5000ULL, false)) {
        return 28;
    }
    struct hft_shim_replay_summary rep_full;
    if (hft_shim_verify_full_replay(
            jnl_vobj, jnl_len,
            hft_oo_replay_apply_journal_record, &rctx_full,
            &full_st, sizeof(full_st), 1u, HFT_OO_BOOK_SNAPSHOT_TAG,
            final_vobj, final_len, &rep_full) != HFT_SHIM_REPLAY_OK) {
        return 28;
    }

    static uint8_t replay_mem_chk[8192] veriObjC(aligned(64));
    struct veriobjc_stack replay_arena_chk;
    veriobjc_stack_init(&replay_arena_chk, replay_mem_chk, sizeof(replay_mem_chk));
    HftOrderBook *replay_book_chk = veriobjc_alloc_sealed(HftOrderBook, &replay_arena_chk);
    static struct hft_oo_persisted_state chk_st;
    struct hft_oo_book_replay_ctx rctx_chk;
    if (!hft_oo_book_replay_init(
            &rctx_chk, replay_book_chk, &replay_arena_chk, &chk_st, 0ULL, true)) {
        return 29;
    }
    struct hft_shim_replay_summary rep_chk;
    if (hft_shim_verify_checkpoint_replay(
            jnl_vobj, jnl_len, (uint32_t)chk_seq, mid_vobj, mid_len,
            hft_oo_replay_apply_journal_record, &rctx_chk,
            &chk_st, sizeof(chk_st), 1u, HFT_OO_BOOK_SNAPSHOT_TAG,
            final_vobj, final_len, &rep_chk) != HFT_SHIM_REPLAY_OK) {
        return 29;
    }

    return (full_st.summary.active_order_count == 9u &&
            chk_st.summary.active_order_count == 9u) ? 0 : 30;
}

veriObjC(cold, effect_io, effect_blocking)
int run_hft_oo_reference_pipeline(void) {
    static uint8_t arena_backing[65536] veriObjC(aligned(64));
    struct sys0_virtual_clock vclk;
    varena_cap boot_cap = sys0_boot_reserve_arena(
        arena_backing, sizeof(arena_backing), SYS0_ARENA_FLAG_PINNED);
    struct veriobjc_stack boot_arena;
    if (!sys0_arena_cap_bind_stack(boot_cap, &boot_arena)) {
        return 1;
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
        return 1;
    }

    // Tick 1010: resting Bid #101 (TTL 40 -> expires 1050) + resting Ask #102 (TTL 200)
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
        return 2;
    }

    // Tick 1020: tighter Bid #103 + Modify Ask #102 -> mark V1-compatible checkpoint (seq = 6)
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
        return 3;
    }

    uint8_t mid_vobj[256] veriObjC(aligned(8));
    size_t mid_vobj_len = 0u;
    uint64_t chk_seq = 0ULL;
    if (!hft_oo_compat_v1_mark_checkpoint(
            pipeline, mid_vobj, sizeof(mid_vobj), &mid_vobj_len, &chk_seq)) {
        return 4;
    }

    // Tick 1030: Trade 20 lots on Bid #103 -> cold drain -> Tick 1060 expire #101 + cancel #103
    sys0_virtual_clock_advance(&vclk, 10ULL);
    if (!hft_oo_pipeline_hot_step(pipeline, (struct hft_wire_frame){
            .order_id      = 103ULL,
            .ttl_ticks     = 0ULL,
            .price_ticks   = 10002u,
            .qty_lots      = 20u,
            .msg_kind      = HFT_MSG_TRADE,
            .instrument_id = 1u,
            .wire_seq      = 5u })) {
        return 5;
    }

    uint32_t cold_done = 0u;
    if (![pipeline drainColdAuditOnce:&cold_done] || cold_done == 0u) {
        return 6;
    }

    sys0_virtual_clock_advance(&vclk, 30ULL);
    if (!hft_oo_pipeline_hot_step(pipeline, (struct hft_wire_frame){
            .order_id      = 103ULL,
            .ttl_ticks     = 0ULL,
            .price_ticks   = 0u,
            .qty_lots      = 0u,
            .msg_kind      = HFT_MSG_CANCEL,
            .instrument_id = 1u,
            .wire_seq      = 6u })) {
        return 7;
    }

    uint8_t final_vobj[256] veriObjC(aligned(8));
    size_t final_vobj_len =
        hft_oo_compat_v1_serialize_state(pipeline, final_vobj, sizeof(final_vobj));
    static uint8_t journal_vobj[8192] veriObjC(aligned(8));
    size_t journal_len =
        [pipeline exportJournalVobj:journal_vobj cap:sizeof(journal_vobj)];

    // Both full and checkpointed V1 replay drive HftOrderBook directly (`B1` + `B7`)
    static uint8_t v1_mem_full[8192] veriObjC(aligned(64));
    struct veriobjc_stack v1_arena_full;
    veriobjc_stack_init(&v1_arena_full, v1_mem_full, sizeof(v1_mem_full));
    HftOrderBook *v1_book_full = veriobjc_alloc_sealed(HftOrderBook, &v1_arena_full);
    struct hft_persisted_state_v1 full_st;
    struct hft_oo_compat_v1_replay_ctx v1_rctx_full;
    if (!hft_oo_compat_v1_replay_init(
            &v1_rctx_full, v1_book_full, &v1_arena_full, &full_st, 1000ULL, false)) {
        return 8;
    }
    struct hft_shim_replay_summary rep_full;
    if (hft_shim_verify_full_replay(
            journal_vobj, journal_len,
            hft_oo_compat_v1_replay_apply_journal_record, &v1_rctx_full,
            &full_st, sizeof(full_st), 1u, HFT_BOOK_SNAPSHOT_V1_TAG,
            final_vobj, final_vobj_len, &rep_full) != HFT_SHIM_REPLAY_OK) {
        return 8;
    }

    static uint8_t v1_mem_chk[8192] veriObjC(aligned(64));
    struct veriobjc_stack v1_arena_chk;
    veriobjc_stack_init(&v1_arena_chk, v1_mem_chk, sizeof(v1_mem_chk));
    HftOrderBook *v1_book_chk = veriobjc_alloc_sealed(HftOrderBook, &v1_arena_chk);
    struct hft_persisted_state_v1 chk_st;
    struct hft_oo_compat_v1_replay_ctx v1_rctx_chk;
    if (!hft_oo_compat_v1_replay_init(
            &v1_rctx_chk, v1_book_chk, &v1_arena_chk, &chk_st, 0ULL, true)) {
        return 9;
    }
    struct hft_shim_replay_summary rep_chk;
    if (hft_shim_verify_checkpoint_replay(
            journal_vobj, journal_len, (uint32_t)chk_seq, mid_vobj, mid_vobj_len,
            hft_oo_compat_v1_replay_apply_journal_record, &v1_rctx_chk,
            &chk_st, sizeof(chk_st), 1u, HFT_BOOK_SNAPSHOT_V1_TAG,
            final_vobj, final_vobj_len, &rep_chk) != HFT_SHIM_REPLAY_OK) {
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
