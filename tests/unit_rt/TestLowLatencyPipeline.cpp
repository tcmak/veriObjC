#include "CppUTest/TestHarness.h"
#include <string.h>

extern "C" {
#include "veriobjc_runtime.h"
#include <host/journal_replay.h>
#include "../../examples/lowlatency/feed_book_pipeline.h"
}

namespace {

struct full_replay_acc {
    hft_replay_book_state st;
};

bool apply_hft_journal_record_for_replay(
    const struct veriobjc_journal_record_v1 *rec,
    void *ctx
) {
    auto *acc = static_cast<full_replay_acc *>(ctx);
    return hft_replay_apply_journal_record(&acc->st, rec);
}

size_t serialize_hft_replay_state(
    const void *ctx,
    void *out_buf,
    size_t out_cap
) {
    const auto *acc = static_cast<const full_replay_acc *>(ctx);
    return hft_replay_serialize_vobj(&acc->st, out_buf, out_cap);
}

} // namespace

TEST_GROUP(LowLatencyPipelineTests) {};

TEST(LowLatencyPipelineTests, BootSteadyOrderBookExpiryColdBatchAndCheckpointReplayMatchBitExact) {
    alignas(64) static uint8_t arena_backing[16384];
    struct sys0_virtual_clock vclk;
    struct hft_pipeline_ctx pipe;

    CHECK_TRUE(hft_pipeline_boot_init(&pipe, &vclk, arena_backing, sizeof(arena_backing), 1000ULL));

    // Step 1 (t = 1010): Add Bid #101 (px=10000, qty=50, ttl=40 -> expires at 1050)
    //                    Add Ask #102 (px=10005, qty=40, ttl=200)
    sys0_virtual_clock_advance(&vclk, 10ULL);
    CHECK_TRUE(hft_pipeline_enqueue_wire(&pipe, (struct hft_wire_frame){
        .order_id = 101ULL, .ttl_ticks = 40ULL, .price_ticks = 10000u,
        .qty_lots = 50u, .msg_kind = HFT_MSG_ADD_BID, .instrument_id = 1u, .wire_seq = 1u
    }));
    CHECK_TRUE(hft_pipeline_enqueue_wire(&pipe, (struct hft_wire_frame){
        .order_id = 102ULL, .ttl_ticks = 200ULL, .price_ticks = 10005u,
        .qty_lots = 40u, .msg_kind = HFT_MSG_ADD_ASK, .instrument_id = 1u, .wire_seq = 2u
    }));
    CHECK_TRUE(hft_pipeline_step_steady(&pipe));

    struct hft_book_snapshot_v1 snap1 = {};
    hft_pipeline_compute_snapshot(&pipe, &snap1);
    CHECK_EQUAL(10000u, snap1.best_bid_ticks);
    CHECK_EQUAL(50u, snap1.best_bid_lots);
    CHECK_EQUAL(10005u, snap1.best_ask_ticks);
    CHECK_EQUAL(40u, snap1.best_ask_lots);
    CHECK_EQUAL(2u, snap1.active_order_count);

    // Step 2 (t = 1020): Add tighter Bid #103 (px=10002, qty=30, ttl=200)
    //                    Modify Ask #102 qty -> 60; also feed an invalid msg_kind=99 (ignored safely)
    sys0_virtual_clock_advance(&vclk, 10ULL);
    CHECK_TRUE(hft_pipeline_enqueue_wire(&pipe, (struct hft_wire_frame){
        .order_id = 103ULL, .ttl_ticks = 200ULL, .price_ticks = 10002u,
        .qty_lots = 30u, .msg_kind = HFT_MSG_ADD_BID, .instrument_id = 1u, .wire_seq = 3u
    }));
    CHECK_TRUE(hft_pipeline_enqueue_wire(&pipe, (struct hft_wire_frame){
        .order_id = 102ULL, .ttl_ticks = 0ULL, .price_ticks = 10005u,
        .qty_lots = 60u, .msg_kind = HFT_MSG_MODIFY_QTY, .instrument_id = 1u, .wire_seq = 4u
    }));
    CHECK_TRUE(hft_pipeline_enqueue_wire(&pipe, (struct hft_wire_frame){
        .order_id = 999ULL, .ttl_ticks = 0ULL, .price_ticks = 0u,
        .qty_lots = 0u, .msg_kind = 99u, .instrument_id = 1u, .wire_seq = 5u
    }));
    CHECK_TRUE(hft_pipeline_step_steady(&pipe));

    // Mark mid-run VOBJ v1 checkpoint (Task 7e.3)
    alignas(8) uint8_t mid_vobj[256];
    size_t mid_vobj_len = 0u;
    uint64_t checkpoint_seq = 0ULL;
    CHECK_TRUE(hft_pipeline_mark_checkpoint_steady(
        &pipe, mid_vobj, sizeof(mid_vobj), &mid_vobj_len, &checkpoint_seq));
    CHECK_TRUE(mid_vobj_len > sizeof(struct veriobjc_tape_header));

    // Step 3 (t = 1030): Trade 20 lots against Bid #103 at 10002 -> submits cold audit work
    sys0_virtual_clock_advance(&vclk, 10ULL);
    CHECK_TRUE(hft_pipeline_enqueue_wire(&pipe, (struct hft_wire_frame){
        .order_id = 103ULL, .ttl_ticks = 0ULL, .price_ticks = 10002u,
        .qty_lots = 20u, .msg_kind = HFT_MSG_TRADE, .instrument_id = 1u, .wire_seq = 6u
    }));
    CHECK_TRUE(hft_pipeline_step_steady(&pipe));

    // Cold side drains audit batch outside steady path
    uint32_t cold_drained = 0u;
    CHECK_TRUE(hft_pipeline_cold_drain_once(&pipe, &cold_drained));
    CHECK_TRUE(cold_drained >= 1u);

    // Step 4 (t = 1060): Advance past Bid #101 TTL (1050) + Cancel remaining Bid #103 + collect cold acks
    sys0_virtual_clock_advance(&vclk, 30ULL);
    CHECK_TRUE(hft_pipeline_enqueue_wire(&pipe, (struct hft_wire_frame){
        .order_id = 103ULL, .ttl_ticks = 0ULL, .price_ticks = 0u,
        .qty_lots = 0u, .msg_kind = HFT_MSG_CANCEL, .instrument_id = 1u, .wire_seq = 7u
    }));
    CHECK_TRUE(hft_pipeline_step_steady(&pipe));

    // Drain any final cold audit work and collect acks on t = 1065
    (void)hft_pipeline_cold_drain_once(&pipe, &cold_drained);
    sys0_virtual_clock_advance(&vclk, 5ULL);
    CHECK_TRUE(hft_pipeline_step_steady(&pipe));

    struct hft_book_snapshot_v1 final_snap = {};
    hft_pipeline_compute_snapshot(&pipe, &final_snap);
    CHECK_EQUAL(0u, final_snap.best_bid_ticks);
    CHECK_EQUAL(10005u, final_snap.best_ask_ticks);
    CHECK_EQUAL(60u, final_snap.best_ask_lots);
    CHECK_EQUAL(1u, final_snap.active_order_count);
    CHECK_EQUAL(1u, final_snap.expired_count);
    CHECK_TRUE(final_snap.acked_batches >= 1u);
    CHECK_EQUAL(200040ULL, final_snap.traded_notional);

    // Serialize final state VOBJ v1 and traffic journal VOBJ v1
    alignas(8) uint8_t final_vobj[256];
    size_t final_vobj_len = hft_pipeline_serialize_state_vobj(&pipe, final_vobj, sizeof(final_vobj));
    CHECK_TRUE(final_vobj_len > sizeof(struct veriobjc_tape_header));

    alignas(8) uint8_t journal_bytes[8192];
    size_t journal_len = hft_pipeline_export_journal_vobj(&pipe, journal_bytes, sizeof(journal_bytes));
    CHECK_TRUE(journal_len > sizeof(struct veriobjc_tape_header));

    // 1. Full-history deterministic replay (Task 7a.5)
    full_replay_acc full_acc = {};
    hft_replay_book_init(&full_acc.st, 1000ULL);
    alignas(8) uint8_t scratch_vobj[256];
    struct rt_journal_replay_report rep_full = {};
    CHECK_EQUAL(
        RT_JOURNAL_REPLAY_OK,
        rt_journal_replay_and_verify_vobj(
            journal_bytes, journal_len,
            final_vobj, final_vobj_len,
            apply_hft_journal_record_for_replay,
            serialize_hft_replay_state,
            &full_acc,
            scratch_vobj, sizeof(scratch_vobj),
            &rep_full));
    CHECK_TRUE(rep_full.records_replayed >= 6u);

    // 2. Checkpointed replay from mid-run mark (Task 7e.3: O(events since mark))
    full_replay_acc chk_acc = {};
    CHECK_TRUE(hft_replay_book_load_checkpoint_vobj(&chk_acc.st, mid_vobj, mid_vobj_len));
    struct rt_journal_replay_report rep_chk = {};
    CHECK_EQUAL(
        RT_JOURNAL_REPLAY_OK,
        rt_journal_replay_from_checkpoint_vobj(
            journal_bytes, journal_len,
            checkpoint_seq,
            mid_vobj, mid_vobj_len,
            final_vobj, final_vobj_len,
            apply_hft_journal_record_for_replay,
            serialize_hft_replay_state,
            &chk_acc,
            scratch_vobj, sizeof(scratch_vobj),
            &rep_chk));
    CHECK_TRUE(rep_chk.records_replayed > 0u);
    CHECK_TRUE(rep_chk.records_replayed < rep_full.records_replayed);
}
