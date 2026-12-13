// pipeline_oo.m — Object-Style Flagship HFT Feed-Handler Slice (`Task 7f.8` `v1.5`)
//
// Executable story of the object-style low-latency pipeline (`feed_book_pipeline_oo.h`),
// structured into three named behaviour checks:
//   1. `check_v15_seeded_byte_feed_scenario_` — variable-length little-endian byte
//      wire framing (`16B` CANCEL, `24B` MODIFY/TRADE, `32B` ADD), malformed frame
//      rejection (truncated, oversized, unknown kind), deterministic seeded 1,200-message
//      session (duplicate IDs, unknown cancels/modifies/trades, 64-slot full-book burst
//      + capacity rejections, TTL expiries, mid-run checkpoint, periodic cold audit drain),
//      and bit-exact full & checkpoint replay via `HftReplayer`.
//   2. `check_nine_concurrent_orders_` — 9 live orders across a mid-run
//      checkpoint (`HFT_OO_MAX_ORDERS = 64`) and bit-exact full & checkpoint replay
//      reusing one `HftReplayer`.
//   3. `check_rejections_and_audit_backpressure_` — wire-reachable rejections
//      counted symmetrically across live & replay, plus pre-drain audit-full
//      back-pressure preserving `rx_ring` byte frames until cold drain completes.

#include "feed_book_pipeline_oo.h"
#include "feed_book_pipeline_compat_v1.h"
#include "pipeline_platform_shims.h"

#if defined(VERIOBJC_EXAMPLE_MAIN) && !defined(VERIOBJC_BAREMETAL_BUILD)
#include <stdio.h>
#include <string.h>
#endif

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
    HFT_OO_RC_REF_WIRE_NEGATIVE_FAIL          = 4,
    HFT_OO_RC_REF_SEEDED_FEED_FAIL            = 5,
    HFT_OO_RC_REF_INVARIANT_MISMATCH          = 6,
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

static uint8_t g_v15_journal_vobj[HFT_OO_JOURNAL_TAPE_CAP] veriObjC(aligned(8));
static size_t  g_v15_journal_len = 0u;
static uint8_t g_v15_ckpt_vobj[4096] veriObjC(aligned(8));
static size_t  g_v15_ckpt_len = 0u;
static uint64_t g_v15_ckpt_seq = 0ULL;
static uint8_t g_v15_final_vobj[4096] veriObjC(aligned(8));
static size_t  g_v15_final_len = 0u;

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
        struct hft_wire_packet pkt;
        if (!hft_oo_encode_wire_frame(&frame, &pkt) ||
            !hft_step_ok([pipeline enqueueWireBytes:pkt.bytes len:pkt.byte_len])) {
            return false;
        }
    }
    return true;
}

veriObjC(nolatency)
static bool verify_malformed_wire_packets_fail_closed_(HftFeedPipeline *pipeline) {
    uint8_t trunc_hdr[15] = { 16u, (uint8_t)HFT_MSG_CANCEL };
    uint8_t trunc_add[24] = { 24u, (uint8_t)HFT_MSG_ADD_BID };
    uint8_t over_can[24]  = { 24u, (uint8_t)HFT_MSG_CANCEL };
    uint8_t over_max[33]  = { 33u, (uint8_t)HFT_MSG_ADD_BID };
    uint8_t bad_kind[16]  = { 16u, 99u };

    if (vresult_is_ok(hft_oo_parse_wire_bytes(NULL, 16u)) ||
        vresult_is_ok(hft_oo_parse_wire_bytes(trunc_hdr, sizeof(trunc_hdr))) ||
        vresult_is_ok(hft_oo_parse_wire_bytes(trunc_add, sizeof(trunc_add))) ||
        vresult_is_ok(hft_oo_parse_wire_bytes(over_can, sizeof(over_can))) ||
        vresult_is_ok(hft_oo_parse_wire_bytes(over_max, sizeof(over_max))) ||
        vresult_is_ok(hft_oo_parse_wire_bytes(bad_kind, sizeof(bad_kind)))) {
        return false;
    }
    if (hft_step_ok([pipeline enqueueWireBytes:trunc_hdr len:(uint32_t)sizeof(trunc_hdr)]) ||
        hft_step_ok([pipeline enqueueWireBytes:over_max len:(uint32_t)sizeof(over_max)]) ||
        hft_step_ok([pipeline hotStepBytes:bad_kind len:(uint32_t)sizeof(bad_kind)])) {
        return false;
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
           chk_st.summary.active_order_count == expected_active_orders &&
           rep_chk.records_replayed > 0u &&
           rep_chk.records_replayed < rep_full.records_replayed;
}

// Story 1: Variable-length little-endian byte framing, malformed-frame rejection,
//          deterministic seeded 1,200-message feed, and bit-exact full & checkpoint replay.
veriObjC(cold, effect_io, effect_blocking)
static int check_v15_seeded_byte_feed_scenario_(void) {
    static uint8_t arena_backing[HFT_OO_BOOT_ARENA_BYTES] veriObjC(aligned(64));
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

    if (!verify_malformed_wire_packets_fail_closed_(pipeline)) {
        return HFT_OO_RC_REF_WIRE_NEGATIVE_FAIL;
    }

    struct hft_book_snapshot_v1 ckpt_snap = {};
    if (!hft_oo_run_seeded_v15_feed(
            pipeline, vclk,
            g_v15_ckpt_vobj, sizeof(g_v15_ckpt_vobj), &g_v15_ckpt_len, &g_v15_ckpt_seq, &ckpt_snap,
            g_v15_final_vobj, sizeof(g_v15_final_vobj), &g_v15_final_len,
            g_v15_journal_vobj, sizeof(g_v15_journal_vobj), &g_v15_journal_len)) {
        return HFT_OO_RC_REF_SEEDED_FEED_FAIL;
    }

    struct hft_book_snapshot_v1 final_snap = {};
    if (![pipeline computeSnapshot:&final_snap] ||
        ckpt_snap.active_order_count < 9u ||
        final_snap.active_order_count < 9u ||
        [pipeline duplicateIdAddCount] < 10u ||
        [pipeline rejectedAddCount] < 8u ||
        [pipeline unknownCancelCount] < 15u ||
        [pipeline unknownModifyCount] < 10u ||
        [pipeline unknownTradeCount] < 10u ||
        final_snap.expired_count < 10u ||
        final_snap.acked_batches < 20u) {
        return HFT_OO_RC_REF_INVARIANT_MISMATCH;
    }

    struct hft_oo_replay_tapes tapes = {
        .journal     = make_const_byte_span_(g_v15_journal_vobj, g_v15_journal_len),
        .checkpoint  = make_const_byte_span_(g_v15_ckpt_vobj, g_v15_ckpt_len),
        .final_state = make_const_byte_span_(g_v15_final_vobj, g_v15_final_len)
    };
    return verify_oo_full_and_checkpoint_replay_(
               tapes, 1000ULL, (uint32_t)g_v15_ckpt_seq, final_snap.active_order_count)
               ? HFT_OO_RC_OK
               : HFT_OO_RC_REF_REPLAY_VERIFY_FAIL;
}

// Story 2: 9 concurrent active orders across a mid-run checkpoint (`HFT_OO_MAX_ORDERS = 64`),
//          proving legacy 8-slot V1 overflow is caught and OO replay matches bit-exact.
veriObjC(cold, effect_io, effect_blocking)
static int check_nine_concurrent_orders_(void) {
    static uint8_t arena_backing[HFT_OO_BOOT_ARENA_BYTES] veriObjC(aligned(64));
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

// Story 3: Counted wire rejections (duplicate ID + unknown modify/cancel/trade) + pre-drain
//          audit back-pressure (stalled trade remains queued in `rx_ring` until cold audit drains).
veriObjC(cold, effect_io, effect_blocking)
static int check_rejections_and_audit_backpressure_(void) {
    static uint8_t arena_backing[HFT_OO_BOOT_ARENA_BYTES] veriObjC(aligned(64));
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
        !hft_step_ok([pipeline enqueueWireFrame:hft_frame_bid(900ULL, 9955u, 50u, 0ULL, seq++)]) ||
        !hft_step_ok([pipeline stepSteady]) ||
        [pipeline duplicateIdAddCount] != 1u ||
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
    int rc = check_v15_seeded_byte_feed_scenario_();
    if (rc != HFT_OO_RC_OK) {
        return rc;
    }
    rc = check_nine_concurrent_orders_();
    if (rc != HFT_OO_RC_OK) {
        return rc;
    }
    return check_rejections_and_audit_backpressure_();
}

#if defined(VERIOBJC_EXAMPLE_MAIN) && !defined(VERIOBJC_BAREMETAL_BUILD)
veriObjC(cold, effect_io, effect_blocking)
static bool write_binary_fixture_(const char *path, const uint8_t *buf, size_t len) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        return false;
    }
    size_t nw = fwrite(buf, 1u, len, fp);
    fclose(fp);
    return nw == len;
}

veriObjC(cold, effect_io, effect_blocking)
int main(int argc, char **argv) {
    int rc = run_hft_oo_reference_pipeline();
    if (rc != HFT_OO_RC_OK) {
        return rc;
    }
    if (argc == 3 && strcmp(argv[1], "--write-goldens") == 0) {
        static char p_jnl[512];
        static char p_ckpt[512];
        static char p_state[512];
        static char p_jnl_json[512];
        static char p_ckpt_json[512];
        static char p_state_json[512];
        snprintf(p_jnl, sizeof(p_jnl), "%s/hft_pipeline_oo_v15.bin", argv[2]);
        snprintf(p_ckpt, sizeof(p_ckpt), "%s/hft_pipeline_oo_v15_ckpt.bin", argv[2]);
        snprintf(p_state, sizeof(p_state), "%s/hft_pipeline_oo_v15_state.bin", argv[2]);
        snprintf(p_jnl_json, sizeof(p_jnl_json), "%s/hft_pipeline_oo_v15.json", argv[2]);
        snprintf(p_ckpt_json, sizeof(p_ckpt_json), "%s/hft_pipeline_oo_v15_ckpt.json", argv[2]);
        snprintf(p_state_json, sizeof(p_state_json), "%s/hft_pipeline_oo_v15_state.json", argv[2]);

        if (!write_binary_fixture_(p_jnl, g_v15_journal_vobj, g_v15_journal_len) ||
            !write_binary_fixture_(p_ckpt, g_v15_ckpt_vobj, g_v15_ckpt_len) ||
            !write_binary_fixture_(p_state, g_v15_final_vobj, g_v15_final_len)) {
            return 90;
        }

        const struct veriobjc_tape_header *jnl_hdr =
            (const struct veriobjc_tape_header *)g_v15_journal_vobj;
        const struct veriobjc_tape_header *ckpt_hdr =
            (const struct veriobjc_tape_header *)g_v15_ckpt_vobj;
        const struct veriobjc_tape_header *state_hdr =
            (const struct veriobjc_tape_header *)g_v15_final_vobj;
        uint32_t rec_cnt = 0u;
        uint32_t final_chain_hash = 0u;
        if (vjournal_validate_bytes(
                g_v15_journal_vobj, g_v15_journal_len, &rec_cnt, &final_chain_hash) != VJOURNAL_OK) {
            return 91;
        }

        FILE *fj = fopen(p_jnl_json, "wb");
        if (!fj) return 92;
        fprintf(fj,
                "{\n"
                "  \"fixture\": \"accept/hft_pipeline_oo_v15.bin\",\n"
                "  \"expected\": \"accept\",\n"
                "  \"error_code\": \"RT_JOURNAL_REPLAY_OK\",\n"
                "  \"type_tag_hex\": \"0x%04x\",\n"
                "  \"elem_size\": %u,\n"
                "  \"elem_count\": %u,\n"
                "  \"checkpoint_seq\": %llu,\n"
                "  \"byte_length\": %zu,\n"
                "  \"tape_checksum_hex\": \"0x%08x\",\n"
                "  \"final_chain_hash_hex\": \"0x%08x\"\n"
                "}\n",
                (unsigned)jnl_hdr->type_tag,
                (unsigned)jnl_hdr->elem_size,
                (unsigned)jnl_hdr->elem_count,
                (unsigned long long)g_v15_ckpt_seq,
                g_v15_journal_len,
                (unsigned)jnl_hdr->checksum,
                (unsigned)final_chain_hash);
        fclose(fj);

        FILE *fc = fopen(p_ckpt_json, "wb");
        if (!fc) return 93;
        fprintf(fc,
                "{\n"
                "  \"fixture\": \"accept/hft_pipeline_oo_v15_ckpt.bin\",\n"
                "  \"expected\": \"accept\",\n"
                "  \"role\": \"checkpoint_vobj_v1_state\",\n"
                "  \"checkpoint_seq\": %llu,\n"
                "  \"type_tag_hex\": \"0x%04x\",\n"
                "  \"elem_size\": %u,\n"
                "  \"elem_count\": %u,\n"
                "  \"byte_length\": %zu,\n"
                "  \"checksum_hex\": \"0x%08x\"\n"
                "}\n",
                (unsigned long long)g_v15_ckpt_seq,
                (unsigned)ckpt_hdr->type_tag,
                (unsigned)ckpt_hdr->elem_size,
                (unsigned)ckpt_hdr->elem_count,
                g_v15_ckpt_len,
                (unsigned)ckpt_hdr->checksum);
        fclose(fc);

        FILE *fs = fopen(p_state_json, "wb");
        if (!fs) return 94;
        fprintf(fs,
                "{\n"
                "  \"fixture\": \"accept/hft_pipeline_oo_v15_state.bin\",\n"
                "  \"expected\": \"accept\",\n"
                "  \"role\": \"expected_final_vobj_v1_state\",\n"
                "  \"type_tag_hex\": \"0x%04x\",\n"
                "  \"elem_size\": %u,\n"
                "  \"elem_count\": %u,\n"
                "  \"byte_length\": %zu,\n"
                "  \"checksum_hex\": \"0x%08x\"\n"
                "}\n",
                (unsigned)state_hdr->type_tag,
                (unsigned)state_hdr->elem_size,
                (unsigned)state_hdr->elem_count,
                g_v15_final_len,
                (unsigned)state_hdr->checksum);
        fclose(fs);
    }
    return HFT_OO_RC_OK;
}
#elif defined(VERIOBJC_EXAMPLE_MAIN)
veriObjC(cold)
int main(void) {
    return run_hft_oo_reference_pipeline();
}
#endif
