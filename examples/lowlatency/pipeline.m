// pipeline.m — FROZEN CALLBACK BASELINE (Task 7b.1 Flagship HFT Feed-Handler)
// Status (Step 8 / A3): Frozen C/callback baseline retained for comparison vs.
//   `pipeline_oo.m` and live `--effects-report` survivor baseline diffing;
//   scheduled for removal in Tasks `7f.8`/`7f.9` after golden regeneration.
//
// Composes strictly shipped 7a + 7e primitives with zero compiler edits:
//   - Boot (`@cold @io`): clock calibration (`7a.1`), sealed capabilities (`7a.2`).
//   - Steady (`@nolatency`): `vrunloop_step` (`7a.4`) over wire `vdma_ring`
//     (`3.11`), `vblocklist` resting order book (`7e.1`), `vtimer_wheel` TTL
//     expiry (`7a.3`), `vjournal` + mid-run `VOBJ v1` checkpoint (`7a.5`/`7e.3`),
//     and non-blocking `vbatch_exchange` submission/ack polling (`7e.4`).
//   - Cold (`@cold @io @blocking`): quarantined batch audit drain (`7e.4`).
//   - Counterpart: `examples/lowlatency/pipeline_oo.m` (`feed_book_pipeline_oo.h`).

#include "feed_book_pipeline.h"
#include <host/journal_replay.h>

// Standalone steady-path hot step entry point for `--effects-report` & `llvm-objdump` audit
veriObjC(nolatency)
bool hft_pipeline_hot_step(struct hft_pipeline_ctx *pipe, struct hft_wire_frame wire_msg) {
    if (!hft_pipeline_enqueue_wire(pipe, wire_msg)) {
        return false;
    }
    return hft_pipeline_step_steady(pipe);
}

veriObjC(cold, effect_io, effect_blocking)
int run_hft_reference_pipeline(void) {
    static uint8_t arena_backing[16384] __attribute__((aligned(64)));
    static struct hft_pipeline_ctx pipe;
    static struct sys0_virtual_clock vclk;

    if (!hft_pipeline_boot_init(&pipe, &vclk, arena_backing, sizeof(arena_backing), 1000ULL)) {
        return 1;
    }

    // Tick 1010: resting Bid #101 (TTL 40 -> expires 1050) + resting Ask #102 (TTL 200)
    sys0_virtual_clock_advance(&vclk, 10ULL);
    if (!hft_pipeline_enqueue_wire(&pipe, (struct hft_wire_frame){
            101ULL, 40ULL, 10000u, 50u, HFT_MSG_ADD_BID, 1u, 1u }) ||
        !hft_pipeline_enqueue_wire(&pipe, (struct hft_wire_frame){
            102ULL, 200ULL, 10005u, 40u, HFT_MSG_ADD_ASK, 1u, 2u }) ||
        !hft_pipeline_step_steady(&pipe)) {
        return 2;
    }

    // Tick 1020: tighter Bid #103 + Modify Ask #102 -> mark VOBJ v1 checkpoint
    sys0_virtual_clock_advance(&vclk, 10ULL);
    if (!hft_pipeline_enqueue_wire(&pipe, (struct hft_wire_frame){
            103ULL, 200ULL, 10002u, 30u, HFT_MSG_ADD_BID, 1u, 3u }) ||
        !hft_pipeline_enqueue_wire(&pipe, (struct hft_wire_frame){
            102ULL, 0ULL, 10005u, 60u, HFT_MSG_MODIFY_QTY, 1u, 4u }) ||
        !hft_pipeline_step_steady(&pipe)) {
        return 3;
    }

    uint8_t mid_vobj[256] __attribute__((aligned(8)));
    size_t mid_vobj_len = 0u;
    uint64_t chk_seq = 0ULL;
    if (!hft_pipeline_mark_checkpoint_steady(
            &pipe, mid_vobj, sizeof(mid_vobj), &mid_vobj_len, &chk_seq)) {
        return 4;
    }

    // Tick 1030: Trade 20 lots on Bid #103 -> cold drain -> Tick 1060 expire #101 + cancel #103
    sys0_virtual_clock_advance(&vclk, 10ULL);
    if (!hft_pipeline_hot_step(&pipe, (struct hft_wire_frame){
            103ULL, 0ULL, 10002u, 20u, HFT_MSG_TRADE, 1u, 5u })) {
        return 5;
    }

    uint32_t cold_done = 0u;
    if (!hft_pipeline_cold_drain_once(&pipe, &cold_done) || cold_done == 0u) {
        return 6;
    }

    sys0_virtual_clock_advance(&vclk, 30ULL);
    if (!hft_pipeline_hot_step(&pipe, (struct hft_wire_frame){
            103ULL, 0ULL, 0u, 0u, HFT_MSG_CANCEL, 1u, 6u })) {
        return 7;
    }

    // Verify full-history AND mid-checkpoint replay both match final VOBJ v1 bytes bit-exact
    uint8_t final_vobj[256] __attribute__((aligned(8)));
    size_t final_vobj_len = hft_pipeline_serialize_state_vobj(&pipe, final_vobj, sizeof(final_vobj));
    static uint8_t journal_vobj[8192] __attribute__((aligned(8)));
    size_t journal_len = hft_pipeline_export_journal_vobj(&pipe, journal_vobj, sizeof(journal_vobj));

    struct hft_persisted_state_v1 full_st;
    hft_replay_state_init(&full_st, 1000ULL);
    struct rt_journal_replay_report rep_full;
    if (rt_journal_replay_and_verify_vobj(
            journal_vobj, journal_len,
            hft_replay_apply_journal_record, &full_st,
            &full_st, sizeof(full_st), 1u, HFT_BOOK_SNAPSHOT_V1_TAG,
            final_vobj, final_vobj_len, &rep_full) != RT_JOURNAL_REPLAY_OK) {
        return 8;
    }

    struct hft_persisted_state_v1 chk_st;
    __builtin_memset(&chk_st, 0, sizeof(chk_st));
    struct rt_journal_replay_report rep_chk;
    if (rt_journal_replay_from_checkpoint_vobj(
            journal_vobj, journal_len, (uint32_t)chk_seq, mid_vobj, mid_vobj_len,
            hft_replay_apply_journal_record, &chk_st,
            &chk_st, sizeof(chk_st), 1u, HFT_BOOK_SNAPSHOT_V1_TAG,
            final_vobj, final_vobj_len, &rep_chk) != RT_JOURNAL_REPLAY_OK) {
        return 9;
    }

    return 0;
}

#ifdef VERIOBJC_EXAMPLE_MAIN
veriObjC(cold, effect_io, effect_blocking)
int main(void) {
    return run_hft_reference_pipeline();
}
#endif
