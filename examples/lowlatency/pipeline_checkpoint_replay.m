// pipeline_checkpoint_replay.m — Block 7b Belief-Test Example #5 (OO Migration, Step 8)
// Provenance: Savine, *Modern Computational Finance* (Wiley 2019) Ch. 13 checkpointing
//   + Tasks 7a.5 / 7e.3 O(events since mark) deterministic state replay over
//   `@final` `HftFeedPipeline`, `VVirtualClock`, and a single reused `HftReplayer`
//   (100% VeriObjC-native design; zero external code; zero `#if` inside program logic).

#include "feed_book_pipeline_oo.h"
#include "classes/hft_oo_unity.m"
#include "pipeline_platform_shims.h"

veriObjC(cold, effect_io, effect_blocking)
int run_pipeline_checkpoint_replay_to_journal(uint8_t *out_jnl, size_t jnl_cap, size_t *out_jnl_len) {
    static uint8_t arena_mem[65536] veriObjC(aligned(64));
    varena_cap boot_cap;
    struct veriobjc_stack boot_arena;
    if (!hft_oo_bind_pinned_arena(arena_mem, sizeof(arena_mem), &boot_cap, &boot_arena)) {
        return 1;
    }
    VVirtualClock *vclk = veriobjc_alloc_sealed(VVirtualClock, &boot_arena);
    if (!vclk) {
        return 1;
    }
    [vclk initAtTicks:2000ULL];

    HftFeedPipeline *pipeline =
        hft_oo_create_pipeline(&boot_arena, boot_cap, vclk, 2000ULL);
    if (!pipeline) {
        return 1;
    }

    // Epoch 1 (t = 2010): Seed Bid #1 (px=5000, qty=80, TTL=100) + Ask #2 (px=5010, qty=70, TTL=400)
    [vclk advanceBy:10ULL];
    if (!hft_step_ok([pipeline enqueueWireFrame:(struct hft_wire_frame){
            .order_id = 1ULL, .ttl_ticks = 100ULL, .price_ticks = 5000u,
            .qty_lots = 80u, .msg_kind = HFT_MSG_ADD_BID, .instrument_id = 1u, .wire_seq = 1u }]) ||
        !hft_step_ok([pipeline enqueueWireFrame:(struct hft_wire_frame){
            .order_id = 2ULL, .ttl_ticks = 400ULL, .price_ticks = 5010u,
            .qty_lots = 70u, .msg_kind = HFT_MSG_ADD_ASK, .instrument_id = 1u, .wire_seq = 2u }]) ||
        !hft_step_ok([pipeline stepSteady])) {
        return 2;
    }

    // Checkpoint #1 at t = 2010
    static uint8_t ckpt1_vobj[2048] veriObjC(aligned(8));
    size_t ckpt1_len = 0u;
    uint64_t ckpt1_seq = 0ULL;
    if (![pipeline markCheckpointSteady:ckpt1_vobj
                                    cap:sizeof(ckpt1_vobj)
                                written:&ckpt1_len
                                    seq:&ckpt1_seq]) {
        return 3;
    }

    // Epoch 2 (t = 2030): Add Bid #3 (px=5004, qty=40) + Trade 25 lots on Bid #3
    [vclk advanceBy:20ULL];
    if (!hft_step_ok([pipeline enqueueWireFrame:(struct hft_wire_frame){
            .order_id = 3ULL, .ttl_ticks = 400ULL, .price_ticks = 5004u,
            .qty_lots = 40u, .msg_kind = HFT_MSG_ADD_BID, .instrument_id = 1u, .wire_seq = 3u }]) ||
        !hft_step_ok([pipeline enqueueWireFrame:(struct hft_wire_frame){
            .order_id = 3ULL, .ttl_ticks = 0ULL, .price_ticks = 5004u,
            .qty_lots = 25u, .msg_kind = HFT_MSG_TRADE, .instrument_id = 1u, .wire_seq = 4u }]) ||
        !hft_step_ok([pipeline stepSteady])) {
        return 4;
    }

    uint32_t cold_n = 0u;
    if (![pipeline drainColdAuditOnce:&cold_n]) {
        return 5;
    }

    // Checkpoint #2 at t = 2030 (after Epoch 2 mutations)
    static uint8_t ckpt2_vobj[2048] veriObjC(aligned(8));
    size_t ckpt2_len = 0u;
    uint64_t ckpt2_seq = 0ULL;
    if (![pipeline markCheckpointSteady:ckpt2_vobj
                                    cap:sizeof(ckpt2_vobj)
                                written:&ckpt2_len
                                    seq:&ckpt2_seq]) {
        return 6;
    }

    // Epoch 3 (t = 2120): Expire Bid #1 (deadline 2110) + Modify Ask #2 qty -> 90 + collect batch ack
    [vclk advanceBy:90ULL];
    if (!hft_step_ok([pipeline enqueueWireFrame:(struct hft_wire_frame){
            .order_id = 2ULL, .ttl_ticks = 0ULL, .price_ticks = 5010u,
            .qty_lots = 90u, .msg_kind = HFT_MSG_MODIFY_QTY, .instrument_id = 1u, .wire_seq = 5u }]) ||
        !hft_step_ok([pipeline stepSteady])) {
        return 7;
    }

    static uint8_t final_vobj[2048] veriObjC(aligned(8));
    size_t final_len = 0u;
    static uint8_t jnl_vobj[8192] veriObjC(aligned(8));
    size_t jnl_len = 0u;
    if (![pipeline serializeStateVobj:final_vobj cap:sizeof(final_vobj) written:&final_len] ||
        ![pipeline exportJournalVobj:jnl_vobj cap:sizeof(jnl_vobj) written:&jnl_len]) {
        return 7;
    }

    // Allocate ONE HftReplayer + HftOrderBook pair and reuse it across all 4 replays via explicit reset
    static uint8_t replay_mem[8192] veriObjC(aligned(64));
    struct veriobjc_stack replay_arena;
    veriobjc_stack_init(&replay_arena, replay_mem, sizeof(replay_mem));
    HftOrderBook *replay_book = veriobjc_alloc_sealed(HftOrderBook, &replay_arena);
    HftReplayer  *replayer    = veriobjc_alloc_sealed(HftReplayer, &replay_arena);
    if (!replay_book || !replayer ||
        ![replayer initWithBook:replay_book arena:&replay_arena initialTicks:2000ULL]) {
        return 8;
    }
    struct hft_oo_replayer_cb_box box = { .replayer = replayer };
    static struct hft_oo_persisted_state working_st;

    // 1. Full replay from t = 2000
    struct hft_shim_replay_summary rep_full = {};
    if (![replayer prepareFullJournal:jnl_vobj len:jnl_len initialTicks:2000ULL outState:&working_st] ||
        hft_shim_verify_full_replay(
            jnl_vobj, jnl_len,
            hft_oo_replayer_step_adapter, &box,
            &working_st, sizeof(working_st), HFT_OO_SCHEMA_VERSION, HFT_OO_BOOK_SNAPSHOT_TAG,
            final_vobj, final_len, &rep_full) != HFT_SHIM_REPLAY_OK) {
        return 8;
    }

    // 2. Checkpoint #1 replay (reuses same `replayer` via `prepareCheckpointJournal:` reset)
    struct hft_shim_replay_summary rep_c1 = {};
    if (![replayer prepareCheckpointJournal:jnl_vobj len:jnl_len workingState:&working_st] ||
        hft_shim_verify_checkpoint_replay(
            jnl_vobj, jnl_len, (uint32_t)ckpt1_seq, ckpt1_vobj, ckpt1_len,
            hft_oo_replayer_step_adapter, &box,
            &working_st, sizeof(working_st), HFT_OO_SCHEMA_VERSION, HFT_OO_BOOK_SNAPSHOT_TAG,
            final_vobj, final_len, &rep_c1) != HFT_SHIM_REPLAY_OK) {
        return 9;
    }

    // 3. Checkpoint #2 replay (reuses same `replayer` via `prepareCheckpointJournal:` reset)
    struct hft_shim_replay_summary rep_c2 = {};
    if (![replayer prepareCheckpointJournal:jnl_vobj len:jnl_len workingState:&working_st] ||
        hft_shim_verify_checkpoint_replay(
            jnl_vobj, jnl_len, (uint32_t)ckpt2_seq, ckpt2_vobj, ckpt2_len,
            hft_oo_replayer_step_adapter, &box,
            &working_st, sizeof(working_st), HFT_OO_SCHEMA_VERSION, HFT_OO_BOOK_SNAPSHOT_TAG,
            final_vobj, final_len, &rep_c2) != HFT_SHIM_REPLAY_OK) {
        return 10;
    }

    // Strict O(since mark) monotonicity: later checkpoints replay strictly fewer records
    if (!(rep_c2.records_replayed > 0u &&
          rep_c2.records_replayed < rep_c1.records_replayed &&
          rep_c1.records_replayed < rep_full.records_replayed)) {
        return 11;
    }

    // 4. Tampered checkpoint image must fail closed (`HFT_SHIM_REPLAY_ERR_CHECKPOINT_MISMATCH`)
    ckpt2_vobj[ckpt2_len - 1u] ^= 0x55u;
    struct hft_shim_replay_summary rep_bad = {};
    if (![replayer prepareCheckpointJournal:jnl_vobj len:jnl_len workingState:&working_st] ||
        hft_shim_verify_checkpoint_replay(
            jnl_vobj, jnl_len, (uint32_t)ckpt2_seq, ckpt2_vobj, ckpt2_len,
            hft_oo_replayer_step_adapter, &box,
            &working_st, sizeof(working_st), HFT_OO_SCHEMA_VERSION, HFT_OO_BOOK_SNAPSHOT_TAG,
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

veriObjC(cold, effect_io, effect_blocking)
int run_pipeline_checkpoint_replay_belief(void) {
    return run_pipeline_checkpoint_replay_to_journal(NULL, 0u, NULL);
}

#ifdef VERIOBJC_EXAMPLE_MAIN
veriObjC(cold, effect_io, effect_blocking)
int main(void) {
    return run_pipeline_checkpoint_replay_belief();
}
#endif
