// pipeline_oo.m — Object-Style Flagship HFT Feed-Handler Slice
//
// Counterpart to `examples/lowlatency/pipeline.m` implemented over
// `feed_book_pipeline_oo.h` (+ `feed_book_pipeline_compat_v1.h` for V1 goldens):
//   - Flat `veriObjC(flat)` structs for fixed-layout wire frames, book orders,
//     TOB ticks, snapshots, and persisted states.
//   - `@sealed` / `@final` classes for stateful components (`HftFeedPipeline`,
//     `HftPollableRunloop`, `HftOrderBook`, `HftLedger`, `HftAuditChannel`,
//     `HftReplayer`, `<vstd/clock_sealed.h>` `VClock`/`VVirtualClock`, and
//     `HftPollable` -> `HftQuoteTimerPollable`, `HftMarketDataRxPollable`,
//     `HftBatchAckPollable`).
//   - Uses `pipeline_platform_shims.h` ("one program, two shim sets") so the
//     same Objective-C source compiles and links in both hosted CI and the
//     `-ffreestanding -nostdlibinc -mno-sse -nostdlib` bare-metal gate.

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

struct hft_oo_replay_harness {
    struct veriobjc_stack *arena;
    HftOrderBook          *book;
    HftReplayer           *replayer;
};

enum hft_oo_driver_rc {
    HFT_OO_RC_OK                             = 0,
    HFT_OO_RC_REF_ARENA_BIND_FAIL            = 1,
    HFT_OO_RC_REF_CLOCK_ALLOC_FAIL           = 2,
    HFT_OO_RC_REF_PIPELINE_BOOT_FAIL         = 3,
    HFT_OO_RC_REF_EPOCH1_STEP_FAIL           = 4,
    HFT_OO_RC_REF_EPOCH2_STEP_FAIL           = 5,
    HFT_OO_RC_REF_CHECKPOINT_MARK_FAIL       = 6,
    HFT_OO_RC_REF_TRADE_STEP_FAIL            = 7,
    HFT_OO_RC_REF_COLD_DRAIN_FAIL            = 8,
    HFT_OO_RC_REF_CANCEL_STEP_FAIL           = 9,
    HFT_OO_RC_REF_STATE_SERIALIZE_FAIL       = 10,
    HFT_OO_RC_REF_JOURNAL_EXPORT_FAIL        = 11,
    HFT_OO_RC_REF_REPLAY_VERIFY_FAIL         = 12,
    HFT_OO_RC_NINE_ARENA_BIND_FAIL           = 20,
    HFT_OO_RC_NINE_CLOCK_ALLOC_FAIL          = 21,
    HFT_OO_RC_NINE_PIPELINE_BOOT_FAIL        = 22,
    HFT_OO_RC_NINE_BATCH1_STEP_FAIL          = 23,
    HFT_OO_RC_NINE_CHECKPOINT_MARK_FAIL      = 24,
    HFT_OO_RC_NINE_BATCH2_STEP_FAIL          = 25,
    HFT_OO_RC_NINE_SNAPSHOT_MISMATCH         = 26,
    HFT_OO_RC_NINE_COMPAT_OVERFLOW_NOT_CAUGHT = 27,
    HFT_OO_RC_NINE_STATE_SERIALIZE_FAIL      = 28,
    HFT_OO_RC_NINE_JOURNAL_EXPORT_FAIL       = 29,
    HFT_OO_RC_NINE_REPLAY_VERIFY_FAIL        = 30
};

// Standalone steady-path hot step entry point for `--effects-report` & `llvm-objdump` audit
veriObjC(nolatency)
bool hft_oo_pipeline_hot_step(HftFeedPipeline *pipeline, struct hft_wire_frame wire_msg) {
    return pipeline && hft_step_ok([pipeline hotStep:wire_msg]);
}

veriObjC(pure, nolatency)
static HftConstByteSpan make_const_byte_span_(const uint8_t *buf, size_t len) {
    return (HftConstByteSpan){ .data = buf, .len = len };
}

veriObjC(cold)
static bool init_oo_replay_harness_(
    struct hft_oo_replay_harness harness,
    void *backing,
    size_t backing_bytes,
    uint64_t initial_ticks
) {
    if (!harness.arena || !backing || !harness.book || !harness.replayer) {
        return false;
    }
    (void)backing_bytes;
    return [harness.replayer initWithBook:harness.book
                                    arena:harness.arena
                             initialTicks:initial_ticks];
}

// Macro expands `veriobjc_alloc_sealed` in the owning `@cold` frame (LG-011).
#define HFT_OO_SETUP_REPLAY_HARNESS(arena_var, backing_arr, initial_ticks_val, out_harness_var) \
    veriobjc_stack_init(&(arena_var), (backing_arr), sizeof(backing_arr)); \
    struct hft_oo_replay_harness out_harness_var = { \
        .arena    = &(arena_var), \
        .book     = veriobjc_alloc_sealed(HftOrderBook, &(arena_var)), \
        .replayer = veriobjc_alloc_sealed(HftReplayer, &(arena_var)) \
    }; \
    bool out_harness_var##_ok = init_oo_replay_harness_( \
        (out_harness_var), (backing_arr), sizeof(backing_arr), (initial_ticks_val))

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
    struct hft_oo_replay_tapes tapes,
    uint64_t initial_ticks,
    uint32_t chk_seq,
    uint32_t expected_active_orders
) {
    static uint8_t replay_mem[8192] veriObjC(aligned(64));
    struct veriobjc_stack replay_arena;
    HFT_OO_SETUP_REPLAY_HARNESS(replay_arena, replay_mem, initial_ticks, harness);
    if (!harness_ok) {
        return false;
    }

    static struct hft_oo_persisted_state full_st;
    struct hft_shim_replay_summary rep_full = {};
    struct hft_oo_replayer_cb_box box = { .replayer = harness.replayer };
    if (![harness.replayer prepareFullJournal:tapes.journal.data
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
    if (![harness.replayer prepareCheckpointJournal:tapes.journal.data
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
    HFT_OO_SETUP_REPLAY_HARNESS(v1_arena, v1_mem, initial_ticks, harness);
    if (!harness_ok) {
        return false;
    }

    struct hft_persisted_state_v1 full_st;
    struct hft_oo_compat_v1_replay_ctx v1_rctx_full;
    struct hft_shim_replay_summary rep_full = {};
    if (!hft_oo_compat_v1_replay_init(
            &v1_rctx_full, harness.replayer, harness.book, harness.arena,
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
               &v1_rctx_chk, harness.replayer, harness.book, harness.arena,
               tapes.journal.data, tapes.journal.len, &chk_st, 0ULL, true) &&
           hft_shim_verify_checkpoint_replay(
               tapes.journal.data, tapes.journal.len, chk_seq,
               tapes.checkpoint.data, tapes.checkpoint.len,
               hft_oo_compat_v1_replay_apply_journal_record, &v1_rctx_chk,
               &chk_st, sizeof(chk_st), HFT_OO_SCHEMA_VERSION, HFT_BOOK_SNAPSHOT_V1_TAG,
               tapes.final_state.data, tapes.final_state.len, &rep_chk) == HFT_SHIM_REPLAY_OK;
}

veriObjC(cold, effect_io, effect_blocking)
static int verify_nine_concurrent_orders_oo_(void) {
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
    HftFeedPipeline *pipeline =
        hft_oo_create_pipeline(&boot_arena, boot_cap, vclk, 5000ULL);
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

    struct hft_book_snapshot_v1 live_snap;
    if (![pipeline computeSnapshot:&live_snap] ||
        live_snap.active_order_count != 9u || live_snap.best_bid_ticks != 10099u) {
        return HFT_OO_RC_NINE_SNAPSHOT_MISMATCH;
    }

    uint8_t compat_buf[256] veriObjC(aligned(8));
    if (hft_oo_compat_v1_serialize_state(pipeline, compat_buf, sizeof(compat_buf)) != 0u) {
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

veriObjC(cold, effect_io, effect_blocking)
int run_hft_oo_reference_pipeline(void) {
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
    HftFeedPipeline *pipeline =
        hft_oo_create_pipeline(&boot_arena, boot_cap, vclk, 1000ULL);
    if (!pipeline) {
        return HFT_OO_RC_REF_PIPELINE_BOOT_FAIL;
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
        return HFT_OO_RC_REF_EPOCH1_STEP_FAIL;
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
        return HFT_OO_RC_REF_EPOCH2_STEP_FAIL;
    }

    static uint8_t mid_vobj[256] veriObjC(aligned(8));
    size_t mid_vobj_len = 0u;
    uint64_t chk_seq = 0ULL;
    if (!hft_oo_compat_v1_mark_checkpoint(
            pipeline, mid_vobj, sizeof(mid_vobj), &mid_vobj_len, &chk_seq)) {
        return HFT_OO_RC_REF_CHECKPOINT_MARK_FAIL;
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
        return HFT_OO_RC_REF_TRADE_STEP_FAIL;
    }

    uint32_t cold_done = 0u;
    if (![pipeline drainColdAuditOnce:&cold_done] || cold_done == 0u) {
        return HFT_OO_RC_REF_COLD_DRAIN_FAIL;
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
        return HFT_OO_RC_REF_CANCEL_STEP_FAIL;
    }

    static uint8_t final_vobj[256] veriObjC(aligned(8));
    size_t final_vobj_len =
        hft_oo_compat_v1_serialize_state(pipeline, final_vobj, sizeof(final_vobj));
    if (final_vobj_len == 0u) {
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
    if (!verify_compat_v1_full_and_checkpoint_replay_(tapes, 1000ULL, (uint32_t)chk_seq)) {
        return HFT_OO_RC_REF_REPLAY_VERIFY_FAIL;
    }
    return verify_nine_concurrent_orders_oo_();
}

#ifdef VERIOBJC_EXAMPLE_MAIN
veriObjC(cold, effect_io, effect_blocking)
int main(void) {
    return run_hft_oo_reference_pipeline();
}
#endif
