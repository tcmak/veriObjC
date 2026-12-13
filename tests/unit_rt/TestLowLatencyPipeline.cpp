#include "CppUTest/TestHarness.h"
#include <string.h>

extern "C" {
#include "veriobjc_runtime.h"
#include <veriobjc_host_io.h>
#include <host/journal_replay.h>
#include <host/latency_gate.h>
#include <host/survivor_report.h>
#include "../../examples/lowlatency/feed_book_pipeline.h"
#include "HftOoPipelineProbe.h"
}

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
    struct hft_persisted_state_v1 full_st = {};
    hft_replay_state_init(&full_st, 1000ULL);
    struct rt_journal_replay_report rep_full = {};
    CHECK_EQUAL(
        RT_JOURNAL_REPLAY_OK,
        rt_journal_replay_and_verify_vobj(
            journal_bytes, journal_len,
            hft_replay_apply_journal_record, &full_st,
            &full_st, sizeof(full_st), 1u, HFT_BOOK_SNAPSHOT_V1_TAG,
            final_vobj, final_vobj_len,
            &rep_full));
    CHECK_TRUE(rep_full.records_replayed >= 6u);

    // 2. Checkpointed replay from mid-run mark (Task 7e.3: O(events since mark))
    struct hft_persisted_state_v1 chk_st = {};
    struct rt_journal_replay_report rep_chk = {};
    CHECK_EQUAL(
        RT_JOURNAL_REPLAY_OK,
        rt_journal_replay_from_checkpoint_vobj(
            journal_bytes, journal_len,
            static_cast<uint32_t>(checkpoint_seq),
            mid_vobj, mid_vobj_len,
            hft_replay_apply_journal_record, &chk_st,
            &chk_st, sizeof(chk_st), 1u, HFT_BOOK_SNAPSHOT_V1_TAG,
            final_vobj, final_vobj_len,
            &rep_chk));
    CHECK_TRUE(rep_chk.records_replayed > 0u);
    CHECK_TRUE(rep_chk.records_replayed < rep_full.records_replayed);
}

TEST(LowLatencyPipelineTests, GoldenPipelineFixturesAndSurvivorGateVerifyBitExact) {
    alignas(8) static uint8_t jnl_stage[8192];
    alignas(8) static uint8_t ckpt_stage[512];
    alignas(8) static uint8_t final_stage[512];

    veriobjc_host_io_result jnl_io = veriobjc_host_load_file_staged(
        VERIOBJC_SOURCE_DIR "/fixtures/journal_v1/accept/hft_pipeline_v1.bin",
        jnl_stage, sizeof(jnl_stage));
    veriobjc_host_io_result ckpt_io = veriobjc_host_load_file_staged(
        VERIOBJC_SOURCE_DIR "/fixtures/journal_v1/accept/hft_pipeline_v1_ckpt.bin",
        ckpt_stage, sizeof(ckpt_stage));
    veriobjc_host_io_result final_io = veriobjc_host_load_file_staged(
        VERIOBJC_SOURCE_DIR "/fixtures/journal_v1/accept/hft_pipeline_v1_state.bin",
        final_stage, sizeof(final_stage));

    CHECK_TRUE(vresult_is_ok(jnl_io));
    CHECK_TRUE(vresult_is_ok(ckpt_io));
    CHECK_TRUE(vresult_is_ok(final_io));

    struct veriobjc_host_byte_slice jnl_sl   = vresult_unwrap_checked(jnl_io);
    struct veriobjc_host_byte_slice ckpt_sl  = vresult_unwrap_checked(ckpt_io);
    struct veriobjc_host_byte_slice final_sl = vresult_unwrap_checked(final_io);

    // 1. Full replay against committed golden files
    struct hft_persisted_state_v1 full_st = {};
    hft_replay_state_init(&full_st, 1000ULL);
    struct rt_journal_replay_report rep_full = {};
    CHECK_EQUAL(
        RT_JOURNAL_REPLAY_OK,
        rt_journal_replay_and_verify_vobj(
            jnl_sl.data, jnl_sl.len,
            hft_replay_apply_journal_record, &full_st,
            &full_st, sizeof(full_st), 1u, HFT_BOOK_SNAPSHOT_V1_TAG,
            final_sl.data, final_sl.len,
            &rep_full));

    // 2. Checkpointed replay from seq=6 against committed golden files
    struct hft_persisted_state_v1 ckpt_st = {};
    struct rt_journal_replay_report rep_ckpt = {};
    CHECK_EQUAL(
        RT_JOURNAL_REPLAY_OK,
        rt_journal_replay_from_checkpoint_vobj(
            jnl_sl.data, jnl_sl.len,
            6u,
            ckpt_sl.data, ckpt_sl.len,
            hft_replay_apply_journal_record, &ckpt_st,
            &ckpt_st, sizeof(ckpt_st), 1u, HFT_BOOK_SNAPSHOT_V1_TAG,
            final_sl.data, final_sl.len,
            &rep_ckpt));
    CHECK_TRUE(rep_ckpt.records_replayed < rep_full.records_replayed);

    // 3. Exhaustive single-byte mutation sweep on committed hft_pipeline_v1.bin
    alignas(8) uint8_t mutated[8192];
    for (size_t b = 0u; b < jnl_sl.len; ++b) {
        memcpy(mutated, jnl_sl.data, jnl_sl.len);
        mutated[b] ^= 0x01u;
        struct hft_persisted_state_v1 bad_st = {};
        hft_replay_state_init(&bad_st, 1000ULL);
        struct rt_journal_replay_report rep_bad = {};
        CHECK_TRUE(
            rt_journal_replay_and_verify_vobj(
                mutated, jnl_sl.len,
                hft_replay_apply_journal_record, &bad_st,
                &bad_st, sizeof(bad_st), 1u, HFT_BOOK_SNAPSHOT_V1_TAG,
                final_sl.data, final_sl.len,
                &rep_bad) != RT_JOURNAL_REPLAY_OK);
    }

    // 4. Live survivor report baseline parsing & injected-regression diff (Task 7f.1)
    alignas(8) static uint8_t surv_stage[8192];
    veriobjc_host_io_result surv_io = veriobjc_host_load_file_staged(
        VERIOBJC_SOURCE_DIR "/fixtures/survivor_7b_pipeline_v1.txt",
        surv_stage, sizeof(surv_stage) - 1u);
    CHECK_TRUE(vresult_is_ok(surv_io));
    struct veriobjc_host_byte_slice surv_sl = vresult_unwrap_checked(surv_io);
    surv_stage[surv_sl.len] = '\0';
    const char *report_txt = reinterpret_cast<const char *>(surv_stage);

    // Parse live compiler report lines for `hft_poll_market_data_rx` and `hft_pipeline_hot_step`
    auto parse_fn_snapshot = [&](const char *fn_name, struct rt_survivor_snapshot *out_snap) -> bool {
        *out_snap = {};
        out_snap->function_or_kernel = fn_name;
        out_snap->kernel_tier = RT_BENCH_TIER_CORE;
        out_snap->dsp_mode = RT_BENCH_DSP_ZERO;
        bool saw_effects = false;
        bool saw_branches = false;
        char eff_prefix[128];
        char br_prefix[128];
        snprintf(eff_prefix, sizeof(eff_prefix), "[VeriObjC --effects-report] Function: %s | ", fn_name);
        snprintf(br_prefix, sizeof(br_prefix), "[VeriObjC --branch-report] Function: %s | ", fn_name);

        const char *p = report_txt;
        while (*p != '\0') {
            const char *eol = strchr(p, '\n');
            size_t len = eol ? static_cast<size_t>(eol - p) : strlen(p);
            if (strncmp(p, eff_prefix, strlen(eff_prefix)) == 0) {
                saw_effects = true;
                const char *rest = p + strlen(eff_prefix);
                if (strncmp(rest, "Survivors: 0", 12u) != 0) {
                    out_snap->effect_survivors++;
                    if (strstr(rest, "@alloc") && strstr(rest, "@alloc") < p + len) {
                        out_snap->alloc_survivors++;
                    }
                }
            } else if (strncmp(p, br_prefix, strlen(br_prefix)) == 0) {
                unsigned prov = 0u, hint = 0u, unprov = 0u;
                if (sscanf(p + strlen(br_prefix),
                           "Proven: %u | Hinted: %u | Unproven: %u",
                           &prov, &hint, &unprov) == 3) {
                    saw_branches = true;
                    out_snap->proven_branches = prov;
                    out_snap->hinted_branches = hint;
                    out_snap->unproven_branches = unprov;
                }
            }
            if (!eol) break;
            p = eol + 1;
        }
        return saw_effects && saw_branches;
    };

    struct rt_survivor_snapshot rx_parsed = {};
    struct rt_survivor_snapshot hot_parsed = {};
    CHECK_TRUE(parse_fn_snapshot("hft_poll_market_data_rx", &rx_parsed));
    CHECK_TRUE(parse_fn_snapshot("hft_pipeline_hot_step", &hot_parsed));

    struct rt_survivor_snapshot rx_expected = {
        .function_or_kernel  = "hft_poll_market_data_rx",
        .effect_survivors    = 0u,
        .alloc_survivors     = 0u,
        .proven_branches     = 0u,
        .hinted_branches     = 0u,
        .unproven_branches   = 15u,
        .mono_instantiations = 0u,
        .mono_code_bytes     = 0u,
        .hw_luts             = 0u,
        .hw_ffs              = 0u,
        .hw_brams            = 0u,
        .hw_dsp_blocks       = 0u,
        .kernel_tier         = RT_BENCH_TIER_CORE,
        .dsp_mode            = RT_BENCH_DSP_ZERO
    };
    struct rt_survivor_snapshot hot_expected = rx_expected;
    hot_expected.function_or_kernel = "hft_pipeline_hot_step";
    hot_expected.unproven_branches = 1u;

    struct rt_survivor_diff_result sdiff = {};
    CHECK_EQUAL(RT_SURVIVOR_DIFF_OK, rt_survivor_diff_audit(&rx_expected, &rx_parsed, &sdiff));
    CHECK_EQUAL(RT_SURVIVOR_DIFF_OK, rt_survivor_diff_audit(&hot_expected, &hot_parsed, &sdiff));

    // Injected survivor regressions MUST fail closed
    struct rt_survivor_snapshot regressed_eff = hot_parsed;
    regressed_eff.effect_survivors = 1u;
    CHECK_EQUAL(RT_SURVIVOR_DIFF_NEW_EFFECT_SITE,
                rt_survivor_diff_audit(&hot_expected, &regressed_eff, &sdiff));

    struct rt_survivor_snapshot regressed_br = rx_parsed;
    regressed_br.unproven_branches = rx_expected.unproven_branches + 1u;
    CHECK_EQUAL(RT_SURVIVOR_DIFF_NEW_UNPROVEN_BRANCH,
                rt_survivor_diff_audit(&rx_expected, &regressed_br, &sdiff));
}

TEST(LowLatencyPipelineTests, ObjectStylePollableHierarchyMatchesGoldenFixturesBitExact) {
    alignas(8) static uint8_t expected_jnl[8192];
    alignas(8) static uint8_t expected_ckpt[512];
    alignas(8) static uint8_t expected_final[512];

    veriobjc_host_io_result jnl_io = veriobjc_host_load_file_staged(
        VERIOBJC_SOURCE_DIR "/fixtures/journal_v1/accept/hft_pipeline_v1.bin",
        expected_jnl, sizeof(expected_jnl));
    veriobjc_host_io_result ckpt_io = veriobjc_host_load_file_staged(
        VERIOBJC_SOURCE_DIR "/fixtures/journal_v1/accept/hft_pipeline_v1_ckpt.bin",
        expected_ckpt, sizeof(expected_ckpt));
    veriobjc_host_io_result final_io = veriobjc_host_load_file_staged(
        VERIOBJC_SOURCE_DIR "/fixtures/journal_v1/accept/hft_pipeline_v1_state.bin",
        expected_final, sizeof(expected_final));

    CHECK_TRUE(vresult_is_ok(jnl_io));
    CHECK_TRUE(vresult_is_ok(ckpt_io));
    CHECK_TRUE(vresult_is_ok(final_io));

    struct veriobjc_host_byte_slice jnl_sl   = vresult_unwrap_checked(jnl_io);
    struct veriobjc_host_byte_slice ckpt_sl  = vresult_unwrap_checked(ckpt_io);
    struct veriobjc_host_byte_slice final_sl = vresult_unwrap_checked(final_io);

    alignas(8) static uint8_t oo_jnl[8192];
    alignas(8) static uint8_t oo_ckpt[512];
    alignas(8) static uint8_t oo_final[512];
    size_t oo_jnl_len = 0u;
    size_t oo_ckpt_len = 0u;
    size_t oo_final_len = 0u;
    uint64_t oo_ckpt_seq = 0ULL;

    CHECK_TRUE(hft_oo_probe_run_reference_feed(
        oo_jnl, sizeof(oo_jnl), &oo_jnl_len,
        oo_ckpt, sizeof(oo_ckpt), &oo_ckpt_len,
        oo_final, sizeof(oo_final), &oo_final_len,
        &oo_ckpt_seq));

    CHECK_EQUAL(6ULL, oo_ckpt_seq);
    CHECK_EQUAL(jnl_sl.len, oo_jnl_len);
    CHECK_EQUAL(ckpt_sl.len, oo_ckpt_len);
    CHECK_EQUAL(final_sl.len, oo_final_len);
    MEMCMP_EQUAL(jnl_sl.data, oo_jnl, jnl_sl.len);
    MEMCMP_EQUAL(ckpt_sl.data, oo_ckpt, ckpt_sl.len);
    MEMCMP_EQUAL(final_sl.data, oo_final, final_sl.len);
}

TEST(LowLatencyPipelineTests, ObjectStyleOrderBookNineOrdersFullBookRejectionAndJournalErrorChecks) {
    struct hft_oo_probe_nine_report nine_rep = {};
    CHECK_TRUE(hft_oo_probe_run_nine_orders_and_replay(&nine_rep));
    CHECK_EQUAL(9u, nine_rep.live_active_orders);
    CHECK_EQUAL(10099u, nine_rep.live_best_bid_ticks);
    CHECK_EQUAL(9u, nine_rep.replayed_active_orders);
    CHECK_EQUAL(10099u, nine_rep.replayed_best_bid_ticks);
    CHECK_TRUE(nine_rep.compat_v1_rejected_truncation);
    CHECK_TRUE(nine_rep.full_replay_ok);
    CHECK_TRUE(nine_rep.ckpt_replay_ok);
    CHECK_EQUAL(1u, nine_rep.full_state_builds);
    CHECK_EQUAL(1u, nine_rep.ckpt_state_builds);
    CHECK_TRUE(nine_rep.ckpt_records_replayed > 0u);
    CHECK_TRUE(nine_rep.ckpt_records_replayed < nine_rep.full_records_replayed);

    struct hft_oo_probe_capacity_report cap_rep = {};
    CHECK_TRUE(hft_oo_probe_run_full_book_and_journal_error_checks(&cap_rep));
    CHECK_EQUAL(64u, cap_rep.max_orders_constant);
    CHECK_EQUAL(cap_rep.max_orders_constant, cap_rep.live_active_orders);
    CHECK_EQUAL(cap_rep.max_orders_constant, cap_rep.replayed_active_orders);
    CHECK_TRUE(cap_rep.direct_add_when_full_returned_err);
    CHECK_TRUE(cap_rep.rejected_adds >= 2u);
    CHECK_TRUE(cap_rep.full_book_replay_ok);
    CHECK_TRUE(cap_rep.step_failed_closed_on_journal_full);
}

TEST(LowLatencyPipelineTests, UnoverriddenBasePollableFailsClosed) {
    bool poll_returned_err = false;
    uint32_t poll_err_code = 0u;
    bool runloop_rejected  = false;

    CHECK_TRUE(hft_oo_probe_unoverridden_pollable_fails_closed(
        &poll_returned_err, &poll_err_code, &runloop_rejected));
    CHECK_TRUE(poll_returned_err);
    CHECK_EQUAL(1u, poll_err_code);
    CHECK_TRUE(runloop_rejected);
}

TEST(LowLatencyPipelineTests, SweepA2Full64BitOrderIdsSurviveSnapshotAndCheckpointReplay) {
    struct hft_oo_probe_a2_report rep = {};
    CHECK_TRUE(hft_oo_probe_sweep_a2_64bit_order_ids(&rep));
    CHECK_EQUAL(1u, rep.live_active_orders);
    CHECK_EQUAL(10010u, rep.live_best_bid_ticks);
    CHECK_TRUE(rep.full_replay_ok);
    CHECK_TRUE(rep.ckpt_replay_ok);
}

TEST(LowLatencyPipelineTests, SweepA3CanonicalJournalFirstOrderingNeverDivergesOnFailedAppend) {
    struct hft_oo_probe_a3_report rep = {};
    CHECK_TRUE(hft_oo_probe_sweep_a3_journal_first_invariants(&rep));
    CHECK_EQUAL(1u, rep.live_rejected_adds);
    CHECK_EQUAL(1u, rep.replayed_rejected_adds);
    CHECK_TRUE(rep.rejected_add_replay_matches);
    CHECK_TRUE(rep.failed_append_replay_matches_live);
}

TEST(LowLatencyPipelineTests, SweepA4TimerWheelRefusalFailsAddNeverTimerless) {
    struct hft_oo_probe_a4_report rep = {};
    CHECK_TRUE(hft_oo_probe_sweep_a4_timer_refusal_fails_add(&rep));
    CHECK_EQUAL(0u, rep.live_active_orders);
    CHECK_TRUE(rep.live_rejected_adds >= 1u);
    CHECK_TRUE(rep.replay_ok);
}

TEST(LowLatencyPipelineTests, SweepA6UnknownOrderModifyAndCancelTrackedAndReplayMatches) {
    struct hft_oo_probe_a6_report rep = {};
    CHECK_TRUE(hft_oo_probe_sweep_a6_unknown_modify_and_cancel(&rep));
    CHECK_EQUAL(1u, rep.live_unknown_modifies);
    CHECK_EQUAL(1u, rep.live_unknown_cancels);
    CHECK_EQUAL(1u, rep.replayed_unknown_modifies);
    CHECK_EQUAL(1u, rep.replayed_unknown_cancels);
    CHECK_TRUE(rep.replay_ok);
}

TEST(LowLatencyPipelineTests, SweepA1SlotReclamationAcross65AddCancelCycles) {
    struct hft_oo_probe_a1_report rep = {};
    CHECK_TRUE(hft_oo_probe_sweep_a1_slot_reclamation_65_cycles(&rep));
    CHECK_EQUAL(1u, rep.live_active_orders);
    CHECK_EQUAL(10555u, rep.live_best_bid_ticks);
    CHECK_TRUE(rep.full_replay_ok);
    CHECK_TRUE(rep.ckpt_replay_ok);
}

TEST(LowLatencyPipelineTests, SweepB8StandardizedErrorProtocolPropagatesDistinctPollableErrors) {
    struct hft_oo_probe_b8_report rep = {};
    CHECK_TRUE(hft_oo_probe_sweep_b8_error_protocol(&rep));
    CHECK_EQUAL(1u, rep.invalid_state_step_err);
    CHECK_EQUAL(2u, rep.journal_full_step_err);
    CHECK_EQUAL(3u, rep.clock_regression_step_err);
    CHECK_EQUAL(5u, rep.unknown_trade_err);
    CHECK_EQUAL(7u, rep.matched_trade_lots);
    CHECK_TRUE(rep.null_snapshot_returned_false);
    CHECK_TRUE(rep.valid_snapshot_returned_true);
    CHECK_TRUE(rep.errors_are_distinct);
}

TEST(LowLatencyPipelineTests, Step2JournalFirstHoldsForTimerExpiryAndBatchAcksOnJournalFull) {
    struct hft_oo_probe_step2_report rep = {};
    CHECK_TRUE(hft_oo_probe_step2_journal_first_all_sources(&rep));
    CHECK_EQUAL(2u, rep.timer_step_err);
    CHECK_EQUAL(2u, rep.live_active_after_failed_expiry);
    CHECK_TRUE(rep.expiry_replay_matches_live);
    CHECK_EQUAL(2u, rep.ack_step_err);
    CHECK_EQUAL(1u, rep.unconsumed_acks_after_failed_poll);
    CHECK_TRUE(rep.ack_replay_matches_live);
}

TEST(LowLatencyPipelineTests, Step7UnknownModifyCancelTradeEmitZeroTobTicks) {
    struct hft_oo_probe_step7_report rep = {};
    CHECK_TRUE(hft_oo_probe_step7_slice_fixes(&rep));
    CHECK_EQUAL(0u, rep.tob_records_after_unknown_events);
    CHECK_EQUAL(1u, rep.tob_records_after_real_add);
    CHECK_EQUAL(4u, rep.dropped_tob_ticks_after_burst);
    CHECK_TRUE(rep.replay_ok);
}

TEST(LowLatencyPipelineTests, FableReview1HonestOutcomesRejectionsAndRxBackpressure) {
    struct hft_oo_probe_fable1_report rep = {};
    CHECK_TRUE(hft_oo_probe_fable1_honest_outcomes_and_backpressure(&rep));
    CHECK_TRUE(rep.corrupt_journal_prepare_rejected);
    CHECK_TRUE(rep.forged_timer_expire_aborted_replay);
    CHECK_TRUE(rep.zero_qty_modify_rejected);
    CHECK_EQUAL(35u, rep.active_order_qty_after_zero_modify);
    CHECK_EQUAL(1u, rep.live_unknown_cancels);
    CHECK_EQUAL(1u, rep.replayed_unknown_cancels);
    CHECK_EQUAL(1u, rep.live_unknown_trades);
    CHECK_EQUAL(1u, rep.replayed_unknown_trades);
    CHECK_EQUAL(1u, rep.live_timer_refused_adds);
    CHECK_EQUAL(1u, rep.replayed_timer_refused_adds);
    CHECK_TRUE(rep.unknown_cancel_replay_ok);
    CHECK_TRUE(rep.audit_full_step_returned_err);
    CHECK_EQUAL(6u, rep.audit_full_step_err_code);
    CHECK_EQUAL(0u, rep.audit_full_journal_bytes_delta);
    CHECK_EQUAL(120u, rep.audit_full_book_lots_during_stall);
    CHECK_EQUAL(100u, rep.audit_full_book_lots_after_drain_retry);
    CHECK_EQUAL(1u, rep.journal_full_rx_frames_preserved);
}

TEST(LowLatencyPipelineTests, FableReview2CheckpointReplayPreservesNonZeroTickAndAckCount) {
    struct hft_oo_probe_fable2_report rep = {};
    CHECK_TRUE(hft_oo_probe_fable2_checkpoint_preserves_tick_and_acks(&rep));
    CHECK_EQUAL(3030ULL, rep.ckpt_tick);
    CHECK_EQUAL(1u, rep.ckpt_acked_batches);
    CHECK_TRUE(rep.shim_ckpt_replay_ok);
    CHECK_EQUAL(3030ULL, rep.shim_replayed_last_tick);
    CHECK_EQUAL(1u, rep.shim_replayed_acked_batches);
    CHECK_TRUE(rep.direct_replayer_ok);
    CHECK_EQUAL(3030ULL, rep.direct_replayed_last_tick);
    CHECK_EQUAL(1u, rep.direct_replayed_acked_batches);
}

TEST(LowLatencyPipelineTests, SealedClockHierarchyAndStepClockFullCoverage) {
    CHECK_TRUE(hft_oo_probe_sealed_clocks_full_coverage());
}

TEST(LowLatencyPipelineTests, Task7f8ByteWireParserRejectsTruncatedOversizedAndUnknownFrames) {
    struct hft_oo_probe_7f8_wire_report rep = {};
    CHECK_TRUE(hft_oo_probe_7f8_wire_byte_parser_and_negatives(&rep));
    CHECK_TRUE(rep.all_valid_kinds_roundtrip_ok);
    CHECK_TRUE(rep.null_and_header_trunc_rejected);
    CHECK_TRUE(rep.add_and_mod_trunc_rejected);
    CHECK_TRUE(rep.oversized_and_trailing_rejected);
    CHECK_TRUE(rep.unknown_kind_rejected);
    CHECK_TRUE(rep.pipeline_bad_ingress_rejected);
    CHECK_TRUE(rep.replayer_corrupt_wire_rejected);
}

TEST(LowLatencyPipelineTests, Task7f8SeededThousandMessageByteFeedMatchesCommittedGoldensBitExact) {
    alignas(8) static uint8_t live_jnl[327680];
    alignas(8) static uint8_t live_ckpt[4096];
    alignas(8) static uint8_t live_final[4096];
    size_t live_jnl_len = 0u;
    size_t live_ckpt_len = 0u;
    size_t live_final_len = 0u;
    struct hft_oo_probe_7f8_feed_report rep = {};

    CHECK_TRUE(hft_oo_probe_7f8_run_thousand_msg_feed(
        &rep,
        live_jnl, sizeof(live_jnl), &live_jnl_len,
        live_ckpt, sizeof(live_ckpt), &live_ckpt_len,
        live_final, sizeof(live_final), &live_final_len));

    CHECK_TRUE(rep.total_wire_messages >= 1000u);
    CHECK_TRUE(rep.ckpt_active_orders >= 9u);
    CHECK_TRUE(rep.final_active_orders >= 9u);
    CHECK_TRUE(rep.duplicate_id_adds >= 10u);
    CHECK_TRUE(rep.capacity_rejected_adds >= 8u);
    CHECK_TRUE(rep.unknown_cancels >= 15u);
    CHECK_TRUE(rep.unknown_modifies >= 10u);
    CHECK_TRUE(rep.unknown_trades >= 10u);
    CHECK_TRUE(rep.expired_orders >= 10u);
    CHECK_TRUE(rep.acked_batches >= 20u);
    CHECK_TRUE(rep.full_replay_ok);
    CHECK_TRUE(rep.ckpt_replay_ok);
    CHECK_TRUE(rep.ckpt_records_replayed > 0u);
    CHECK_TRUE(rep.ckpt_records_replayed < rep.full_records_replayed);

    alignas(8) static uint8_t gold_jnl[327680];
    alignas(8) static uint8_t gold_ckpt[4096];
    alignas(8) static uint8_t gold_final[4096];
    veriobjc_host_io_result jnl_io = veriobjc_host_load_file_staged(
        VERIOBJC_SOURCE_DIR "/fixtures/journal_v1/accept/hft_pipeline_oo_v15.bin",
        gold_jnl, sizeof(gold_jnl));
    veriobjc_host_io_result ckpt_io = veriobjc_host_load_file_staged(
        VERIOBJC_SOURCE_DIR "/fixtures/journal_v1/accept/hft_pipeline_oo_v15_ckpt.bin",
        gold_ckpt, sizeof(gold_ckpt));
    veriobjc_host_io_result final_io = veriobjc_host_load_file_staged(
        VERIOBJC_SOURCE_DIR "/fixtures/journal_v1/accept/hft_pipeline_oo_v15_state.bin",
        gold_final, sizeof(gold_final));

    CHECK_TRUE(vresult_is_ok(jnl_io));
    CHECK_TRUE(vresult_is_ok(ckpt_io));
    CHECK_TRUE(vresult_is_ok(final_io));

    struct veriobjc_host_byte_slice jnl_sl   = vresult_unwrap_checked(jnl_io);
    struct veriobjc_host_byte_slice ckpt_sl  = vresult_unwrap_checked(ckpt_io);
    struct veriobjc_host_byte_slice final_sl = vresult_unwrap_checked(final_io);

    CHECK_EQUAL(jnl_sl.len, live_jnl_len);
    CHECK_EQUAL(ckpt_sl.len, live_ckpt_len);
    CHECK_EQUAL(final_sl.len, live_final_len);
    MEMCMP_EQUAL(jnl_sl.data, live_jnl, live_jnl_len);
    MEMCMP_EQUAL(ckpt_sl.data, live_ckpt, live_ckpt_len);
    MEMCMP_EQUAL(final_sl.data, live_final, live_final_len);
}
