// pipeline_checkpoint_replay.m — Block 7b Belief-Test Example #5 (exercises Task 7e.3 & Task 7f.2)
// Provenance: Savine, *Modern Computational Finance* (Wiley 2019) Ch. 13 checkpointing
//   + Tasks 7a.5 / 7e.3 O(events since mark) deterministic state replay
//   (100% VeriObjC-native design; zero external code; zero `#if` inside program logic).

#include "feed_book_pipeline.h"
#include "pipeline_platform_shims.h"

veriobjc_cold veriobjc_effect_io veriobjc_effect_blocking
int run_pipeline_checkpoint_replay_to_journal(uint8_t *out_jnl, size_t jnl_cap, size_t *out_jnl_len) {
    static uint8_t arena_mem[16384] __attribute__((aligned(64)));
    static struct hft_pipeline_ctx pipe;
    static struct sys0_virtual_clock vclk;

    if (!hft_pipeline_boot_init(&pipe, &vclk, arena_mem, sizeof(arena_mem), 2000ULL)) {
        return 1;
    }

    // Epoch 1 (t = 2010): Seed Bid #1 (px=5000, qty=80) + Ask #2 (px=5010, qty=70)
    sys0_virtual_clock_advance(&vclk, 10ULL);
    if (!hft_pipeline_enqueue_wire(&pipe, (struct hft_wire_frame){
            1ULL, 100ULL, 5000u, 80u, HFT_MSG_ADD_BID, 1u, 1u }) ||
        !hft_pipeline_enqueue_wire(&pipe, (struct hft_wire_frame){
            2ULL, 400ULL, 5010u, 70u, HFT_MSG_ADD_ASK, 1u, 2u }) ||
        !hft_pipeline_step_steady(&pipe)) {
        return 2;
    }

    // Checkpoint #1 at t = 2010
    uint8_t ckpt1_vobj[256] __attribute__((aligned(8)));
    size_t ckpt1_len = 0u;
    uint64_t ckpt1_seq = 0ULL;
    if (!hft_pipeline_mark_checkpoint_steady(
            &pipe, ckpt1_vobj, sizeof(ckpt1_vobj), &ckpt1_len, &ckpt1_seq)) {
        return 3;
    }

    // Epoch 2 (t = 2030): Add Bid #3 (px=5004, qty=40) + Trade 25 lots on Bid #3
    sys0_virtual_clock_advance(&vclk, 20ULL);
    if (!hft_pipeline_enqueue_wire(&pipe, (struct hft_wire_frame){
            3ULL, 400ULL, 5004u, 40u, HFT_MSG_ADD_BID, 1u, 3u }) ||
        !hft_pipeline_enqueue_wire(&pipe, (struct hft_wire_frame){
            3ULL, 0ULL, 5004u, 25u, HFT_MSG_TRADE, 1u, 4u }) ||
        !hft_pipeline_step_steady(&pipe)) {
        return 4;
    }

    uint32_t cold_n = 0u;
    if (!hft_pipeline_cold_drain_once(&pipe, &cold_n)) {
        return 5;
    }

    // Checkpoint #2 at t = 2030 (after Epoch 2 mutations)
    uint8_t ckpt2_vobj[256] __attribute__((aligned(8)));
    size_t ckpt2_len = 0u;
    uint64_t ckpt2_seq = 0ULL;
    if (!hft_pipeline_mark_checkpoint_steady(
            &pipe, ckpt2_vobj, sizeof(ckpt2_vobj), &ckpt2_len, &ckpt2_seq)) {
        return 6;
    }

    // Epoch 3 (t = 2120): Expire Bid #1 (deadline 2110) + Modify Ask #2 qty -> 90 + collect batch ack
    sys0_virtual_clock_advance(&vclk, 90ULL);
    if (!hft_pipeline_enqueue_wire(&pipe, (struct hft_wire_frame){
            2ULL, 0ULL, 5010u, 90u, HFT_MSG_MODIFY_QTY, 1u, 5u }) ||
        !hft_pipeline_step_steady(&pipe)) {
        return 7;
    }

    uint8_t final_vobj[256] __attribute__((aligned(8)));
    size_t final_len = hft_pipeline_serialize_state_vobj(&pipe, final_vobj, sizeof(final_vobj));
    static uint8_t jnl_vobj[8192] __attribute__((aligned(8)));
    size_t jnl_len = hft_pipeline_export_journal_vobj(&pipe, jnl_vobj, sizeof(jnl_vobj));

    // Verify full replay, Checkpoint #1 replay, AND Checkpoint #2 replay all match bit-exact
    struct hft_persisted_state_v1 st_full;
    hft_replay_state_init(&st_full, 2000ULL);
    struct hft_shim_replay_summary rep_full;
    if (hft_shim_verify_full_replay(
            jnl_vobj, jnl_len,
            hft_replay_apply_journal_record, &st_full,
            &st_full, sizeof(st_full), 1u, HFT_BOOK_SNAPSHOT_V1_TAG,
            final_vobj, final_len, &rep_full) != HFT_SHIM_REPLAY_OK) {
        return 8;
    }

    struct hft_persisted_state_v1 st_c1 = {};
    struct hft_shim_replay_summary rep_c1;
    if (hft_shim_verify_checkpoint_replay(
            jnl_vobj, jnl_len, (uint32_t)ckpt1_seq, ckpt1_vobj, ckpt1_len,
            hft_replay_apply_journal_record, &st_c1,
            &st_c1, sizeof(st_c1), 1u, HFT_BOOK_SNAPSHOT_V1_TAG,
            final_vobj, final_len, &rep_c1) != HFT_SHIM_REPLAY_OK) {
        return 9;
    }

    struct hft_persisted_state_v1 st_c2 = {};
    struct hft_shim_replay_summary rep_c2;
    if (hft_shim_verify_checkpoint_replay(
            jnl_vobj, jnl_len, (uint32_t)ckpt2_seq, ckpt2_vobj, ckpt2_len,
            hft_replay_apply_journal_record, &st_c2,
            &st_c2, sizeof(st_c2), 1u, HFT_BOOK_SNAPSHOT_V1_TAG,
            final_vobj, final_len, &rep_c2) != HFT_SHIM_REPLAY_OK) {
        return 10;
    }

    // Strict O(since mark) monotonicity: later checkpoints replay strictly fewer records
    if (!(rep_c2.records_replayed > 0u &&
          rep_c2.records_replayed < rep_c1.records_replayed &&
          rep_c1.records_replayed < rep_full.records_replayed)) {
        return 11;
    }

    // Tampered checkpoint image must fail closed (`HFT_SHIM_REPLAY_ERR_CHECKPOINT_MISMATCH`)
    ckpt2_vobj[ckpt2_len - 1u] ^= 0x55u;
    struct hft_persisted_state_v1 st_bad = {};
    struct hft_shim_replay_summary rep_bad;
    if (hft_shim_verify_checkpoint_replay(
            jnl_vobj, jnl_len, (uint32_t)ckpt2_seq, ckpt2_vobj, ckpt2_len,
            hft_replay_apply_journal_record, &st_bad,
            &st_bad, sizeof(st_bad), 1u, HFT_BOOK_SNAPSHOT_V1_TAG,
            final_vobj, final_len, &rep_bad) != HFT_SHIM_REPLAY_ERR_CHECKPOINT_MISMATCH) {
        return 12;
    }

    if (out_jnl && out_jnl_len) {
        if (jnl_cap < jnl_len) {
            return 13;
        }
        __builtin_memcpy(out_jnl, jnl_vobj, jnl_len);
        *out_jnl_len = jnl_len;
    }

    return 0;
}

veriobjc_cold veriobjc_effect_io veriobjc_effect_blocking
int run_pipeline_checkpoint_replay_belief(void) {
    return run_pipeline_checkpoint_replay_to_journal(NULL, 0u, NULL);
}

#ifdef VERIOBJC_EXAMPLE_MAIN
veriobjc_cold veriobjc_effect_io veriobjc_effect_blocking
int main(void) {
    return run_pipeline_checkpoint_replay_belief();
}
#endif
