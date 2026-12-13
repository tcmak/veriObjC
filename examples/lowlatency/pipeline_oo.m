// pipeline_oo.m — Object-Style Flagship HFT Feed-Handler Slice
//
// Executable story of the object-style low-latency pipeline (`feed_book_pipeline_oo.h`),
// structured into three named behaviour checks:
//   1. `check_v1_reference_scenario_` — resting quotes, quote update + mid-run
//      checkpoint, trade fill + cold audit drain, timer expiry + cancel + ack
//      collection, and bit-exact full & checkpoint replay against V1 goldens.
//   2. `check_nine_concurrent_orders_` — 9 live orders across a mid-run
//      checkpoint (`HFT_OO_MAX_ORDERS = 64`), legacy 8-slot overflow refusal,
//      and bit-exact full & checkpoint replay reusing one `HftReplayer`.
//   3. `check_rejections_and_audit_backpressure_` — wire-reachable rejections
//      counted symmetrically across live & replay, plus pre-drain audit-full
//      back-pressure preserving `rx_ring` frames until cold drain completes.

#include "feed_book_pipeline_oo.h"
#include "classes/hft_oo_unity.m"
#include "feed_book_pipeline_compat_v1.h"
#include "pipeline_platform_shims.h"

vspan_def(HftConstByteSpan, const uint8_t);

struct hft_oo_replay_tapes {
    HftConstByteSpan journal;
    HftConstByteSpan checkpoint;
    HftConstByteSpan final_state;
};

enum hft_oo_driver_rc {
    HFT_OO_RC_OK                              = 0,
    HFT_OO_RC_REF_ARENA_BIND_FAIL             = 1,
    HFT_OO_RC_REF_CLOCK_ALLOC_FAIL            = 2,
    HFT_OO_RC_REF_PIPELINE_BOOT_FAIL          = 3,
    HFT_OO_RC_REF_EPOCH1_STEP_FAIL            = 4,
    HFT_OO_RC_REF_EPOCH2_STEP_FAIL            = 5,
    HFT_OO_RC_REF_CHECKPOINT_MARK_FAIL        = 6,
    HFT_OO_RC_REF_TRADE_STEP_FAIL             = 7,
    HFT_OO_RC_REF_COLD_DRAIN_FAIL             = 8,
    HFT_OO_RC_REF_CANCEL_STEP_FAIL            = 9,
    HFT_OO_RC_REF_STATE_SERIALIZE_FAIL        = 10,
    HFT_OO_RC_REF_JOURNAL_EXPORT_FAIL         = 11,
    HFT_OO_RC_REF_REPLAY_VERIFY_FAIL          = 12,
    HFT_OO_RC_NINE_ARENA_BIND_FAIL            = 20,
    HFT_OO_RC_NINE_CLOCK_ALLOC_FAIL           = 21,
    HFT_OO_RC_NINE_PIPELINE_BOOT_FAIL         = 22,
    HFT_OO_RC_NINE_BATCH1_STEP_FAIL           = 23,
    HFT_OO_RC_NINE_CHECKPOINT_MARK_FAIL       = 24,
    HFT_OO_RC_NINE_BATCH2_STEP_FAIL           = 25,
    HFT_OO_RC_NINE_SNAPSHOT_MISMATCH          = 26,
    HFT_OO_RC_NINE_COMPAT_OVERFLOW_NOT_CAUGHT = 27,
    HFT_OO_RC_NINE_STATE_SERIALIZE_FAIL       = 28,
    HFT_OO_RC_NINE_JOURNAL_EXPORT_FAIL        = 29,
    HFT_OO_RC_NINE_REPLAY_VERIFY_FAIL         = 30,
    HFT_OO_RC_GUARD_BOOT_FAIL                 = 40,
    HFT_OO_RC_GUARD_REJECTION_STEP_FAIL       = 41,
    HFT_OO_RC_GUARD_BACKPRESSURE_FAIL         = 42,
    HFT_OO_RC_GUARD_RETRY_AFTER_DRAIN_FAIL    = 43,
    HFT_OO_RC_GUARD_REPLAY_VERIFY_FAIL        = 44
};

veriObjC(steady_begin);

veriObjC(pure, nolatency)
static HftConstByteSpan make_const_byte_span_(const uint8_t *buf, size_t len) {
    return (HftConstByteSpan){ .data = buf, .len = len };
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
        struct hft_wire_frame frame = is_bid
            ? hft_frame_bid(200ULL + (uint64_t)i, px, 10u + i, 500ULL, i + 1u)
            : hft_frame_ask(200ULL + (uint64_t)i, px, 10u + i, 500ULL, i + 1u);
        if (!hft_step_ok([pipeline enqueueWireFrame:frame])) {
            return false;
        }
    }
    return true;
}

veriObjC(steady_end);

veriObjC(cold, effect_io, effect_blocking)
static bool verify_oo_full_and_checkpoint_replay_(
    struct hft_oo_replay_tapes tapes,
    uint64_t initial_ticks,
    uint32_t chk_seq,
    uint32_t expected_active_orders
) {
    static uint8_t replay_mem[8192] veriObjC(aligned(64));
    struct veriobjc_stack replay_arena;
    veriobjc_stack_init(&replay_arena, replay_mem, sizeof(replay_mem));
    HftOrderBook *book     = veriobjc_alloc_sealed(HftOrderBook, &replay_arena);
    HftReplayer  *replayer = veriobjc_alloc_sealed(HftReplayer, &replay_arena);
    if (!book || !replayer ||
        ![replayer initWithBook:book arena:&replay_arena initialTicks:initial_ticks]) {
        return false;
    }

    static struct hft_oo_persisted_state full_st;
    struct hft_shim_replay_summary rep_full = {};
    struct hft_oo_replayer_cb_box box = { .replayer = replayer };
    if (![replayer prepareFullJournal:tapes.journal.data
                                  len:tapes.journal.len
                         initialTicks:initial_ticks
                             outState:&full_st] ||
        hft_shim_verify_full_replay(
            tapes.journal.data, tapes.journal.len,
            hft_oo_replayer_step_adapter, &box,
            &full_st, sizeof(full_st), HFT_OO_SCHEMA_VERSION, HFT_OO_BOOK_SNAPSHOT_TAG,
            tapes.final_state.data, tapes.final_state.len, &rep_full) != HFT_SHIM_REPLAY_OK) {
        return false;
    }

    static struct hft_oo_persisted_state chk_st;
    struct hft_shim_replay_summary rep_chk = {};
    if (![replayer prepareCheckpointJournal:tapes.journal.data
                                        len:tapes.journal.len
                               workingState:&chk_st] ||
        hft_shim_verify_checkpoint_replay(
            tapes.journal.data, tapes.journal.len, chk_seq,
            tapes.checkpoint.data, tapes.checkpoint.len,
            hft_oo_replayer_step_adapter, &box,
            &chk_st, sizeof(chk_st), HFT_OO_SCHEMA_VERSION, HFT_OO_BOOK_SNAPSHOT_TAG,
            tapes.final_state.data, tapes.final_state.len, &rep_chk) != HFT_SHIM_REPLAY_OK) {
        return false;
    }

    return full_st.summary.active_order_count == expected_active_orders &&
           chk_st.summary.active_order_count == expected_active_orders;
}

// Isolated V1 golden verifier retained per Decision A2 until Tasks 7f.8 / 7f.9 regenerate goldens.
veriObjC(cold, effect_io, effect_blocking)
static bool verify_compat_v1_full_and_checkpoint_replay_(
    struct hft_oo_replay_tapes tapes,
    uint64_t initial_ticks,
    uint32_t chk_seq
) {
    static uint8_t v1_mem[8192] veriObjC(aligned(64));
    struct veriobjc_stack v1_arena;
    veriobjc_stack_init(&v1_arena, v1_mem, sizeof(v1_mem));
    HftOrderBook *book     = veriobjc_alloc_sealed(HftOrderBook, &v1_arena);
    HftReplayer  *replayer = veriobjc_alloc_sealed(HftReplayer, &v1_arena);
    if (!book || !replayer) {
        return false;
    }

    struct hft_persisted_state_v1 full_st;
    struct hft_oo_compat_v1_replay_ctx v1_rctx_full;
    struct hft_shim_replay_summary rep_full = {};
    if (!hft_oo_compat_v1_replay_init(
            &v1_rctx_full, replayer, book, &v1_arena,
            tapes.journal.data, tapes.journal.len, &full_st, initial_ticks, false) ||
        hft_shim_verify_full_replay(
            tapes.journal.data, tapes.journal.len,
            hft_oo_compat_v1_replay_apply_journal_record, &v1_rctx_full,
            &full_st, sizeof(full_st), HFT_OO_SCHEMA_VERSION, HFT_BOOK_SNAPSHOT_V1_TAG,
            tapes.final_state.data, tapes.final_state.len, &rep_full) != HFT_SHIM_REPLAY_OK) {
        return false;
    }

    struct hft_persisted_state_v1 chk_st;
    struct hft_oo_compat_v1_replay_ctx v1_rctx_chk;
    struct hft_shim_replay_summary rep_chk = {};
    return hft_oo_compat_v1_replay_init(
               &v1_rctx_chk, replayer, book, &v1_arena,
               tapes.journal.data, tapes.journal.len, &chk_st, 0ULL, true) &&
           hft_shim_verify_checkpoint_replay(
               tapes.journal.data, tapes.journal.len, chk_seq,
               tapes.checkpoint.data, tapes.checkpoint.len,
               hft_oo_compat_v1_replay_apply_journal_record, &v1_rctx_chk,
               &chk_st, sizeof(chk_st), HFT_OO_SCHEMA_VERSION, HFT_BOOK_SNAPSHOT_V1_TAG,
               tapes.final_state.data, tapes.final_state.len, &rep_chk) == HFT_SHIM_REPLAY_OK;
}

// Story 1: 6-frame V1 golden reference scenario (quotes, modify + checkpoint, trade + cold drain,
//          timer expiry + cancel + ack collection, and bit-exact full & checkpoint replay).
veriObjC(cold, effect_io, effect_blocking)
static int check_v1_reference_scenario_(void) {
    static uint8_t arena_backing[65536] veriObjC(aligned(64));
    varena_cap boot_cap;
    struct veriobjc_stack boot_arena;
    if (!hft_oo_bind_pinned_arena(arena_backing, sizeof(arena_backing), &boot_cap, &boot_arena)) {
        return HFT_OO_RC_REF_ARENA_BIND_FAIL;
    }
    VVirtualClock *vclk = veriobjc_alloc_sealed(VVirtualClock, &boot_arena);
    if (!vclk) {
        return HFT_OO_RC_REF_CLOCK_ALLOC_FAIL;
    }
    [vclk initAtTicks:1000ULL];
    HftFeedPipeline *pipeline = hft_oo_create_pipeline(&boot_arena, boot_cap, vclk, 1000ULL);
    if (!pipeline) {
        return HFT_OO_RC_REF_PIPELINE_BOOT_FAIL;
    }

    // Tick 1010: seed resting Bid #101 (TTL 40 -> deadline 1050) and Ask #102 (TTL 200)
    [vclk advanceBy:10ULL];
    if (!hft_step_ok([pipeline enqueueWireFrame:hft_frame_bid(101ULL, 10000u, 50u, 40ULL, 1u)]) ||
        !hft_step_ok([pipeline enqueueWireFrame:hft_frame_ask(102ULL, 10005u, 40u, 200ULL, 2u)]) ||
        !hft_step_ok([pipeline stepSteady])) {
        return HFT_OO_RC_REF_EPOCH1_STEP_FAIL;
    }

    // Tick 1020: tighten bid (#103 at 10002), raise Ask #102 size to 60, and mark V1 checkpoint (seq = 6)
    [vclk advanceBy:10ULL];
    if (!hft_step_ok([pipeline enqueueWireFrame:hft_frame_bid(103ULL, 10002u, 30u, 200ULL, 3u)]) ||
        !hft_step_ok([pipeline enqueueWireFrame:hft_frame_modify(102ULL, 10005u, 60u, 4u)]) ||
        !hft_step_ok([pipeline stepSteady])) {
        return HFT_OO_RC_REF_EPOCH2_STEP_FAIL;
    }

    static uint8_t mid_vobj[256] veriObjC(aligned(8));
    size_t mid_vobj_len = 0u;
    uint64_t chk_seq = 0ULL;
    if (!hft_oo_compat_v1_mark_checkpoint(
            pipeline, mid_vobj, sizeof(mid_vobj), &mid_vobj_len, &chk_seq)) {
        return HFT_OO_RC_REF_CHECKPOINT_MARK_FAIL;
    }

    // Tick 1030: execute 20-lot trade against Bid #103 and drain the cold audit SPSC channel
    [vclk advanceBy:10ULL];
    if (!hft_step_ok([pipeline hotStep:hft_frame_trade(103ULL, 10002u, 20u, 5u)])) {
        return HFT_OO_RC_REF_TRADE_STEP_FAIL;
    }

    uint32_t cold_done = 0u;
    if (![pipeline drainColdAuditOnce:&cold_done] || cold_done == 0u) {
        return HFT_OO_RC_REF_COLD_DRAIN_FAIL;
    }

    // Advance clock by 30 ticks to 1060 (past Bid #101's 1050 deadline; clock advance alone does not mutate).
    [vclk advanceBy:30ULL];
    // At tick 1060, `hotStep:` polls `HftQuoteTimerPollable` first (expiring Bid #101),
    // then `HftMarketDataRxPollable` (cancelling Bid #103), and `HftBatchAckPollable` (recording the trade ack).
    if (!hft_step_ok([pipeline hotStep:hft_frame_cancel(103ULL, 6u)])) {
        return HFT_OO_RC_REF_CANCEL_STEP_FAIL;
    }

    static uint8_t final_vobj[256] veriObjC(aligned(8));
    size_t final_vobj_len = 0u;
    if (!hft_oo_compat_v1_serialize_state(
            pipeline, final_vobj, sizeof(final_vobj), &final_vobj_len)) {
        return HFT_OO_RC_REF_STATE_SERIALIZE_FAIL;
    }

    static uint8_t journal_vobj[8192] veriObjC(aligned(8));
    size_t journal_len = 0u;
    if (![pipeline exportJournalVobj:journal_vobj cap:sizeof(journal_vobj) written:&journal_len]) {
        return HFT_OO_RC_REF_JOURNAL_EXPORT_FAIL;
    }

    struct hft_oo_replay_tapes tapes = {
        .journal     = make_const_byte_span_(journal_vobj, journal_len),
        .checkpoint  = make_const_byte_span_(mid_vobj, mid_vobj_len),
        .final_state = make_const_byte_span_(final_vobj, final_vobj_len)
    };
    return verify_compat_v1_full_and_checkpoint_replay_(tapes, 1000ULL, (uint32_t)chk_seq)
               ? HFT_OO_RC_OK
               : HFT_OO_RC_REF_REPLAY_VERIFY_FAIL;
}

// Story 2: 9 concurrent active orders across a mid-run checkpoint (`HFT_OO_MAX_ORDERS = 64`),
//          proving legacy 8-slot V1 overflow is caught and OO replay matches bit-exact.
veriObjC(cold, effect_io, effect_blocking)
static int check_nine_concurrent_orders_(void) {
    static uint8_t arena_backing[65536] veriObjC(aligned(64));
    varena_cap boot_cap;
    struct veriobjc_stack boot_arena;
    if (!hft_oo_bind_pinned_arena(arena_backing, sizeof(arena_backing), &boot_cap, &boot_arena)) {
        return HFT_OO_RC_NINE_ARENA_BIND_FAIL;
    }
    VVirtualClock *vclk = veriobjc_alloc_sealed(VVirtualClock, &boot_arena);
    if (!vclk) {
        return HFT_OO_RC_NINE_CLOCK_ALLOC_FAIL;
    }
    [vclk initAtTicks:5000ULL];
    HftFeedPipeline *pipeline = hft_oo_create_pipeline(&boot_arena, boot_cap, vclk, 5000ULL);
    if (!pipeline) {
        return HFT_OO_RC_NINE_PIPELINE_BOOT_FAIL;
    }

    [vclk advanceBy:10ULL];
    if (!enqueue_synthetic_order_range_(pipeline, 0u, 5u) ||
        !hft_step_ok([pipeline stepSteady])) {
        return HFT_OO_RC_NINE_BATCH1_STEP_FAIL;
    }

    static uint8_t mid_vobj[2048] veriObjC(aligned(8));
    size_t mid_len = 0u;
    uint64_t chk_seq = 0ULL;
    if (![pipeline markCheckpointSteady:mid_vobj
                                    cap:sizeof(mid_vobj)
                                written:&mid_len
                                    seq:&chk_seq]) {
        return HFT_OO_RC_NINE_CHECKPOINT_MARK_FAIL;
    }

    [vclk advanceBy:10ULL];
    if (!enqueue_synthetic_order_range_(pipeline, 5u, 9u) ||
        !hft_step_ok([pipeline stepSteady])) {
        return HFT_OO_RC_NINE_BATCH2_STEP_FAIL;
    }

    struct hft_book_snapshot_v1 live_snap = {};
    if (![pipeline computeSnapshot:&live_snap] ||
        live_snap.active_order_count != 9u || live_snap.best_bid_ticks != 10099u) {
        return HFT_OO_RC_NINE_SNAPSHOT_MISMATCH;
    }

    uint8_t compat_buf[256] veriObjC(aligned(8));
    size_t compat_written = 0u;
    if (hft_oo_compat_v1_serialize_state(pipeline, compat_buf, sizeof(compat_buf), &compat_written)) {
        return HFT_OO_RC_NINE_COMPAT_OVERFLOW_NOT_CAUGHT;
    }

    static uint8_t final_vobj[2048] veriObjC(aligned(8));
    size_t final_len = 0u;
    if (![pipeline serializeStateVobj:final_vobj cap:sizeof(final_vobj) written:&final_len]) {
        return HFT_OO_RC_NINE_STATE_SERIALIZE_FAIL;
    }

    static uint8_t jnl_vobj[8192] veriObjC(aligned(8));
    size_t jnl_len = 0u;
    if (![pipeline exportJournalVobj:jnl_vobj cap:sizeof(jnl_vobj) written:&jnl_len]) {
        return HFT_OO_RC_NINE_JOURNAL_EXPORT_FAIL;
    }

    struct hft_oo_replay_tapes tapes = {
        .journal     = make_const_byte_span_(jnl_vobj, jnl_len),
        .checkpoint  = make_const_byte_span_(mid_vobj, mid_len),
        .final_state = make_const_byte_span_(final_vobj, final_len)
    };
    return verify_oo_full_and_checkpoint_replay_(tapes, 5000ULL, (uint32_t)chk_seq, 9u)
               ? HFT_OO_RC_OK
               : HFT_OO_RC_NINE_REPLAY_VERIFY_FAIL;
}

// Story 3: Counted wire rejections (unknown modify/cancel/trade) + pre-drain audit back-pressure
//          (stalled trade remains queued in `rx_ring` until cold audit drains, then applies on retry).
veriObjC(cold, effect_io, effect_blocking)
static int check_rejections_and_audit_backpressure_(void) {
    static uint8_t arena_backing[65536] veriObjC(aligned(64));
    varena_cap boot_cap;
    struct veriobjc_stack boot_arena;
    if (!hft_oo_bind_pinned_arena(arena_backing, sizeof(arena_backing), &boot_cap, &boot_arena)) {
        return HFT_OO_RC_GUARD_BOOT_FAIL;
    }
    VVirtualClock *vclk = veriobjc_alloc_sealed(VVirtualClock, &boot_arena);
    if (!vclk) {
        return HFT_OO_RC_GUARD_BOOT_FAIL;
    }
    [vclk initAtTicks:9000ULL];
    HftFeedPipeline *pipeline = hft_oo_create_pipeline(&boot_arena, boot_cap, vclk, 9000ULL);
    if (!pipeline) {
        return HFT_OO_RC_GUARD_BOOT_FAIL;
    }

    uint32_t seq = 1u;
    [vclk advanceBy:5ULL];
    if (!hft_step_ok([pipeline enqueueWireFrame:hft_frame_modify(4041ULL, 9900u, 10u, seq++)]) ||
        !hft_step_ok([pipeline enqueueWireFrame:hft_frame_cancel(4042ULL, seq++)]) ||
        !hft_step_ok([pipeline enqueueWireFrame:hft_frame_trade(4043ULL, 9900u, 10u, seq++)]) ||
        !hft_step_ok([pipeline enqueueWireFrame:hft_frame_bid(900ULL, 9950u, 200u, 0ULL, seq++)]) ||
        !hft_step_ok([pipeline stepSteady]) ||
        [pipeline unknownModifyCount] != 1u ||
        [pipeline unknownCancelCount] != 1u ||
        [pipeline unknownTradeCount] != 1u) {
        return HFT_OO_RC_GUARD_REJECTION_STEP_FAIL;
    }

    for (uint32_t i = 0u; i < HFT_OO_AUDIT_CHANNEL_CAP; ++i) {
        [vclk advanceBy:1ULL];
        if (!hft_step_ok([pipeline hotStep:hft_frame_trade(900ULL, 9950u, 5u, seq++)])) {
            return HFT_OO_RC_GUARD_BACKPRESSURE_FAIL;
        }
    }

    // Audit request channel is now full (16 fills queued): 17th trade stalls in `rx_ring`.
    [vclk advanceBy:1ULL];
    HftStepResult stalled = [pipeline hotStep:hft_frame_trade(900ULL, 9950u, 20u, seq++)];
    if (vresult_is_ok(stalled) || stalled.err != HFT_POLL_ERR_AUDIT_FULL) {
        return HFT_OO_RC_GUARD_BACKPRESSURE_FAIL;
    }

    static uint8_t mid_vobj[2048] veriObjC(aligned(8));
    size_t mid_len = 0u;
    uint64_t chk_seq = 0ULL;
    uint32_t cold_n = 0u;
    if (![pipeline drainColdAuditOnce:&cold_n] || cold_n != HFT_OO_AUDIT_CHANNEL_CAP) {
        return HFT_OO_RC_GUARD_RETRY_AFTER_DRAIN_FAIL;
    }
    [vclk advanceBy:1ULL];
    if (!hft_step_ok([pipeline stepSteady]) ||
        ![pipeline markCheckpointSteady:mid_vobj cap:sizeof(mid_vobj) written:&mid_len seq:&chk_seq]) {
        return HFT_OO_RC_GUARD_RETRY_AFTER_DRAIN_FAIL;
    }

    // Drain the 17th fill and step one last time so `acked_batches == 17` post-checkpoint.
    if (![pipeline drainColdAuditOnce:&cold_n] || cold_n != 1u) {
        return HFT_OO_RC_GUARD_RETRY_AFTER_DRAIN_FAIL;
    }
    [vclk advanceBy:1ULL];
    if (!hft_step_ok([pipeline stepSteady])) {
        return HFT_OO_RC_GUARD_RETRY_AFTER_DRAIN_FAIL;
    }

    static uint8_t final_vobj[2048] veriObjC(aligned(8));
    size_t final_len = 0u;
    static uint8_t jnl_vobj[16384] veriObjC(aligned(8));
    size_t jnl_len = 0u;
    if (![pipeline serializeStateVobj:final_vobj cap:sizeof(final_vobj) written:&final_len] ||
        ![pipeline exportJournalVobj:jnl_vobj cap:sizeof(jnl_vobj) written:&jnl_len]) {
        return HFT_OO_RC_GUARD_REPLAY_VERIFY_FAIL;
    }

    struct hft_oo_replay_tapes tapes = {
        .journal     = make_const_byte_span_(jnl_vobj, jnl_len),
        .checkpoint  = make_const_byte_span_(mid_vobj, mid_len),
        .final_state = make_const_byte_span_(final_vobj, final_len)
    };
    return verify_oo_full_and_checkpoint_replay_(tapes, 9000ULL, (uint32_t)chk_seq, 1u)
               ? HFT_OO_RC_OK
               : HFT_OO_RC_GUARD_REPLAY_VERIFY_FAIL;
}

veriObjC(cold, effect_io, effect_blocking)
int run_hft_oo_reference_pipeline(void) {
    int rc = check_v1_reference_scenario_();
    if (rc != HFT_OO_RC_OK) {
        return rc;
    }
    rc = check_nine_concurrent_orders_();
    if (rc != HFT_OO_RC_OK) {
        return rc;
    }
    return check_rejections_and_audit_backpressure_();
}

#ifdef VERIOBJC_EXAMPLE_MAIN
veriObjC(cold, effect_io, effect_blocking)
int main(void) {
    return run_hft_oo_reference_pipeline();
}
#endif
