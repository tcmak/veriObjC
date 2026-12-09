// pipeline_oo.m — Object-Style Flagship HFT Feed-Handler Slice
//
// Counterpart to `examples/lowlatency/pipeline.m` implemented over
// `feed_book_pipeline_oo.h` (+ `feed_book_pipeline_compat_v1.h` for V1 goldens):
//   - Flat `veriObjC(flat)` structs for fixed-layout wire frames, book orders,
//     TOB ticks, snapshots, and persisted states.
//   - `@sealed` / `@final` classes for stateful components (`HftFeedPipeline`,
//     `HftPollableRunloop`, `HftOrderBook`, `HftLedger`, `HftAuditChannel`, and
//     `HftPollable` -> `HftQuoteTimerPollable`, `HftMarketDataRxPollable`,
//     `HftBatchAckPollable`).
//   - Uses `pipeline_platform_shims.h` ("one program, two shim sets") so the
//     same Objective-C source compiles and links in both hosted CI and the
//     `-ffreestanding -nostdlibinc -mno-sse -nostdlib` bare-metal gate.

#include "feed_book_pipeline_oo.h"
#include "classes/hft_oo_unity.m"
#include "feed_book_pipeline_compat_v1.h"
#include "pipeline_platform_shims.h"

// Standalone steady-path hot step entry point for `--effects-report` & `llvm-objdump` audit
veriObjC(nolatency)
bool hft_oo_pipeline_hot_step(HftFeedPipeline *pipeline, struct hft_wire_frame wire_msg) {
    return pipeline && hft_step_ok([pipeline hotStep:wire_msg]);
}

veriObjC(nolatency)
static bool enqueue_synthetic_order_range_(
    HftFeedPipeline *pipeline,
    uint32_t start_idx,
    uint32_t end_idx
) {
    for (uint32_t i = start_idx; i < end_idx; ++i) {
        bool is_bid = (i == 8u) || ((i & 1u) == 0u);
        uint32_t px = (i == 8u) ? 10099u : (is_bid ? (10000u + i) : (10200u + i));
        if (!hft_step_ok([pipeline enqueueWireFrame:(struct hft_wire_frame){
                .order_id      = 200ULL + (uint64_t)i,
                .ttl_ticks     = 500ULL,
                .price_ticks   = px,
                .qty_lots      = 10u + i,
                .msg_kind      = is_bid ? HFT_MSG_ADD_BID : HFT_MSG_ADD_ASK,
                .instrument_id = 1u,
                .wire_seq      = i + 1u }])) {
            return false;
        }
    }
    return true;
}

veriObjC(cold, effect_io, effect_blocking)
static bool verify_oo_full_and_checkpoint_replay_(
    const uint8_t *jnl_vobj,
    size_t jnl_len,
    uint64_t initial_ticks,
    uint32_t chk_seq,
    const uint8_t *mid_vobj,
    size_t mid_len,
    const uint8_t *final_vobj,
    size_t final_len,
    uint32_t expected_active_orders
) {
    static uint8_t replay_mem_full[8192] veriObjC(aligned(64));
    struct veriobjc_stack replay_arena_full;
    veriobjc_stack_init(&replay_arena_full, replay_mem_full, sizeof(replay_mem_full));
    HftOrderBook *replay_book_full = veriobjc_alloc_sealed(HftOrderBook, &replay_arena_full);
    HftReplayer  *replayer_full    = veriobjc_alloc_sealed(HftReplayer, &replay_arena_full);
    static struct hft_oo_persisted_state full_st;
    struct hft_shim_replay_summary rep_full;
    struct hft_oo_replayer_cb_box box_full = { .replayer = replayer_full };
    if (!replayer_full ||
        ![replayer_full initWithBook:replay_book_full arena:&replay_arena_full initialTicks:initial_ticks] ||
        ![replayer_full prepareFullJournal:jnl_vobj len:jnl_len initialTicks:initial_ticks outState:&full_st] ||
        hft_shim_verify_full_replay(
            jnl_vobj, jnl_len,
            hft_oo_replayer_step_adapter, &box_full,
            &full_st, sizeof(full_st), HFT_OO_SCHEMA_VERSION, HFT_OO_BOOK_SNAPSHOT_TAG,
            final_vobj, final_len, &rep_full) != HFT_SHIM_REPLAY_OK) {
        return false;
    }

    static uint8_t replay_mem_chk[8192] veriObjC(aligned(64));
    struct veriobjc_stack replay_arena_chk;
    veriobjc_stack_init(&replay_arena_chk, replay_mem_chk, sizeof(replay_mem_chk));
    HftOrderBook *replay_book_chk = veriobjc_alloc_sealed(HftOrderBook, &replay_arena_chk);
    HftReplayer  *replayer_chk    = veriobjc_alloc_sealed(HftReplayer, &replay_arena_chk);
    static struct hft_oo_persisted_state chk_st;
    struct hft_shim_replay_summary rep_chk;
    struct hft_oo_replayer_cb_box box_chk = { .replayer = replayer_chk };
    if (!replayer_chk ||
        ![replayer_chk initWithBook:replay_book_chk arena:&replay_arena_chk initialTicks:0ULL] ||
        ![replayer_chk prepareCheckpointJournal:jnl_vobj len:jnl_len workingState:&chk_st] ||
        hft_shim_verify_checkpoint_replay(
            jnl_vobj, jnl_len, chk_seq, mid_vobj, mid_len,
            hft_oo_replayer_step_adapter, &box_chk,
            &chk_st, sizeof(chk_st), HFT_OO_SCHEMA_VERSION, HFT_OO_BOOK_SNAPSHOT_TAG,
            final_vobj, final_len, &rep_chk) != HFT_SHIM_REPLAY_OK) {
        return false;
    }

    return full_st.summary.active_order_count == expected_active_orders &&
           chk_st.summary.active_order_count == expected_active_orders;
}

veriObjC(cold, effect_io, effect_blocking)
static bool verify_compat_v1_full_and_checkpoint_replay_(
    const uint8_t *jnl_vobj,
    size_t jnl_len,
    uint64_t initial_ticks,
    uint32_t chk_seq,
    const uint8_t *mid_vobj,
    size_t mid_len,
    const uint8_t *final_vobj,
    size_t final_len
) {
    static uint8_t v1_mem_full[8192] veriObjC(aligned(64));
    struct veriobjc_stack v1_arena_full;
    veriobjc_stack_init(&v1_arena_full, v1_mem_full, sizeof(v1_mem_full));
    HftOrderBook *v1_book_full     = veriobjc_alloc_sealed(HftOrderBook, &v1_arena_full);
    HftReplayer  *v1_replayer_full = veriobjc_alloc_sealed(HftReplayer, &v1_arena_full);
    struct hft_persisted_state_v1 full_st;
    struct hft_oo_compat_v1_replay_ctx v1_rctx_full;
    struct hft_shim_replay_summary rep_full;
    if (!hft_oo_compat_v1_replay_init(
            &v1_rctx_full, v1_replayer_full, v1_book_full, &v1_arena_full,
            jnl_vobj, jnl_len, &full_st, initial_ticks, false) ||
        hft_shim_verify_full_replay(
            jnl_vobj, jnl_len,
            hft_oo_compat_v1_replay_apply_journal_record, &v1_rctx_full,
            &full_st, sizeof(full_st), HFT_OO_SCHEMA_VERSION, HFT_BOOK_SNAPSHOT_V1_TAG,
            final_vobj, final_len, &rep_full) != HFT_SHIM_REPLAY_OK) {
        return false;
    }

    static uint8_t v1_mem_chk[8192] veriObjC(aligned(64));
    struct veriobjc_stack v1_arena_chk;
    veriobjc_stack_init(&v1_arena_chk, v1_mem_chk, sizeof(v1_mem_chk));
    HftOrderBook *v1_book_chk     = veriobjc_alloc_sealed(HftOrderBook, &v1_arena_chk);
    HftReplayer  *v1_replayer_chk = veriobjc_alloc_sealed(HftReplayer, &v1_arena_chk);
    struct hft_persisted_state_v1 chk_st;
    struct hft_oo_compat_v1_replay_ctx v1_rctx_chk;
    struct hft_shim_replay_summary rep_chk;
    return hft_oo_compat_v1_replay_init(
               &v1_rctx_chk, v1_replayer_chk, v1_book_chk, &v1_arena_chk,
               jnl_vobj, jnl_len, &chk_st, 0ULL, true) &&
           hft_shim_verify_checkpoint_replay(
               jnl_vobj, jnl_len, chk_seq, mid_vobj, mid_len,
               hft_oo_compat_v1_replay_apply_journal_record, &v1_rctx_chk,
               &chk_st, sizeof(chk_st), HFT_OO_SCHEMA_VERSION, HFT_BOOK_SNAPSHOT_V1_TAG,
               final_vobj, final_len, &rep_chk) == HFT_SHIM_REPLAY_OK;
}

veriObjC(cold, effect_io, effect_blocking)
static int verify_nine_concurrent_orders_oo_(void) {
    static uint8_t arena_backing[65536] veriObjC(aligned(64));
    varena_cap boot_cap;
    struct veriobjc_stack boot_arena;
    if (!hft_oo_bind_pinned_arena(arena_backing, sizeof(arena_backing), &boot_cap, &boot_arena)) {
        return 20;
    }
    VVirtualClock *vclk = veriobjc_alloc_sealed(VVirtualClock, &boot_arena);
    if (!vclk) {
        return 20;
    }
    [vclk initAtTicks:5000ULL];
    HftFeedPipeline *pipeline =
        hft_oo_create_pipeline(&boot_arena, boot_cap, vclk, 5000ULL);
    if (!pipeline) {
        return 20;
    }

    [vclk advanceBy:10ULL];
    if (!enqueue_synthetic_order_range_(pipeline, 0u, 5u) ||
        !hft_step_ok([pipeline stepSteady])) {
        return 21;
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

    [vclk advanceBy:10ULL];
    if (!enqueue_synthetic_order_range_(pipeline, 5u, 9u) ||
        !hft_step_ok([pipeline stepSteady])) {
        return 24;
    }

    struct hft_book_snapshot_v1 live_snap;
    if (![pipeline computeSnapshot:&live_snap] ||
        live_snap.active_order_count != 9u || live_snap.best_bid_ticks != 10099u) {
        return 26;
    }

    uint8_t compat_buf[256] veriObjC(aligned(8));
    if (hft_oo_compat_v1_serialize_state(pipeline, compat_buf, sizeof(compat_buf)) != 0u) {
        return 27;
    }

    static uint8_t final_vobj[2048] veriObjC(aligned(8));
    size_t final_len = 0u;
    static uint8_t jnl_vobj[8192] veriObjC(aligned(8));
    size_t jnl_len = 0u;
    if (![pipeline serializeStateVobj:final_vobj cap:sizeof(final_vobj) written:&final_len] ||
        ![pipeline exportJournalVobj:jnl_vobj cap:sizeof(jnl_vobj) written:&jnl_len]) {
        return 27;
    }

    return verify_oo_full_and_checkpoint_replay_(
               jnl_vobj, jnl_len, 5000ULL, (uint32_t)chk_seq,
               mid_vobj, mid_len, final_vobj, final_len, 9u) ? 0 : 28;
}

veriObjC(cold, effect_io, effect_blocking)
int run_hft_oo_reference_pipeline(void) {
    static uint8_t arena_backing[65536] veriObjC(aligned(64));
    varena_cap boot_cap;
    struct veriobjc_stack boot_arena;
    if (!hft_oo_bind_pinned_arena(arena_backing, sizeof(arena_backing), &boot_cap, &boot_arena)) {
        return 1;
    }
    VVirtualClock *vclk = veriobjc_alloc_sealed(VVirtualClock, &boot_arena);
    if (!vclk) {
        return 1;
    }
    [vclk initAtTicks:1000ULL];
    HftFeedPipeline *pipeline =
        hft_oo_create_pipeline(&boot_arena, boot_cap, vclk, 1000ULL);
    if (!pipeline) {
        return 1;
    }

    // Tick 1010: resting Bid #101 (TTL 40 -> expires 1050) + resting Ask #102 (TTL 200)
    [vclk advanceBy:10ULL];
    if (!hft_step_ok([pipeline enqueueWireFrame:(struct hft_wire_frame){
            .order_id      = 101ULL,
            .ttl_ticks     = 40ULL,
            .price_ticks   = 10000u,
            .qty_lots      = 50u,
            .msg_kind      = HFT_MSG_ADD_BID,
            .instrument_id = 1u,
            .wire_seq      = 1u }]) ||
        !hft_step_ok([pipeline enqueueWireFrame:(struct hft_wire_frame){
            .order_id      = 102ULL,
            .ttl_ticks     = 200ULL,
            .price_ticks   = 10005u,
            .qty_lots      = 40u,
            .msg_kind      = HFT_MSG_ADD_ASK,
            .instrument_id = 1u,
            .wire_seq      = 2u }]) ||
        !hft_step_ok([pipeline stepSteady])) {
        return 2;
    }

    // Tick 1020: tighter Bid #103 + Modify Ask #102 -> mark V1-compatible checkpoint (seq = 6)
    [vclk advanceBy:10ULL];
    if (!hft_step_ok([pipeline enqueueWireFrame:(struct hft_wire_frame){
            .order_id      = 103ULL,
            .ttl_ticks     = 200ULL,
            .price_ticks   = 10002u,
            .qty_lots      = 30u,
            .msg_kind      = HFT_MSG_ADD_BID,
            .instrument_id = 1u,
            .wire_seq      = 3u }]) ||
        !hft_step_ok([pipeline enqueueWireFrame:(struct hft_wire_frame){
            .order_id      = 102ULL,
            .ttl_ticks     = 0ULL,
            .price_ticks   = 10005u,
            .qty_lots      = 60u,
            .msg_kind      = HFT_MSG_MODIFY_QTY,
            .instrument_id = 1u,
            .wire_seq      = 4u }]) ||
        !hft_step_ok([pipeline stepSteady])) {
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
    [vclk advanceBy:10ULL];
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

    [vclk advanceBy:30ULL];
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
    size_t journal_len = 0u;
    if (final_vobj_len == 0u ||
        ![pipeline exportJournalVobj:journal_vobj cap:sizeof(journal_vobj) written:&journal_len]) {
        return 7;
    }

    if (!verify_compat_v1_full_and_checkpoint_replay_(
            journal_vobj, journal_len, 1000ULL, (uint32_t)chk_seq,
            mid_vobj, mid_vobj_len, final_vobj, final_vobj_len)) {
        return 8;
    }
    return verify_nine_concurrent_orders_oo_();
}

#ifdef VERIOBJC_EXAMPLE_MAIN
veriObjC(cold, effect_io, effect_blocking)
int main(void) {
    return run_hft_oo_reference_pipeline();
}
#endif
