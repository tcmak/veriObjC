// pipeline_batch_drain.m — Block 7b Belief-Test Example #4 (exercises Task 7e.4)
// Provenance: OS-seam hot/cold phase barrier (`<vstd/batch.h>` + `<host/batch_worker.h>`),
//   paired with negative corpus `examples/banned/valid_objc_pipeline_cold_drain_in_steady.m`
//   (100% VeriObjC-native design; zero external code).

#include "feed_book_pipeline.h"
#include <host/batch_worker.h>

// Steady `@nolatency` path submits fills and polls acks with zero OS/blocking calls
veriobjc_nolatency
static bool steady_feed_trade_and_poll(
    struct hft_pipeline_ctx *pipe,
    uint64_t order_id,
    uint32_t price_ticks,
    uint32_t lots
) {
    if (!hft_pipeline_enqueue_wire(pipe, (struct hft_wire_frame){
            order_id, 0ULL, price_ticks, lots, HFT_MSG_TRADE, 1u, 1u })) {
        return false;
    }
    return hft_pipeline_step_steady(pipe);
}

// Quarantined `@cold @io @blocking` worker drains the SPSC batch exchange
veriobjc_cold veriobjc_effect_io veriobjc_effect_blocking
static bool cold_side_drain_with_yield(
    struct hft_pipeline_ctx *pipe,
    struct rt_batch_os_wait_config *wait_cfg,
    uint32_t *out_processed
) {
    return vbatch_cold_drain_batch(
               &pipe->audit_batch, 16u, hft_cold_audit_handler_,
               &pipe->cold_persisted_lots,
               rt_batch_os_yield_or_sleep_cold, wait_cfg,
               out_processed) == VBATCH_OK;
}

veriobjc_cold veriobjc_effect_io veriobjc_effect_blocking
int run_pipeline_batch_drain_belief(void) {
    static uint8_t arena_mem[16384] __attribute__((aligned(64)));
    static struct hft_pipeline_ctx pipe;
    static struct sys0_virtual_clock vclk;

    if (!hft_pipeline_boot_init(&pipe, &vclk, arena_mem, sizeof(arena_mem), 500ULL)) {
        return 1;
    }

    // Seed resting Bid #501 of 100 lots at 9950
    sys0_virtual_clock_advance(&vclk, 5ULL);
    if (!hft_pipeline_enqueue_wire(&pipe, (struct hft_wire_frame){
            501ULL, 500ULL, 9950u, 100u, HFT_MSG_ADD_BID, 1u, 1u }) ||
        !hft_pipeline_step_steady(&pipe)) {
        return 2;
    }

    // Execute two steady trades (30 + 45 = 75 lots) -> enqueues 2 cold audit items
    sys0_virtual_clock_advance(&vclk, 5ULL);
    if (!steady_feed_trade_and_poll(&pipe, 501ULL, 9950u, 30u)) {
        return 3;
    }
    sys0_virtual_clock_advance(&vclk, 5ULL);
    if (!steady_feed_trade_and_poll(&pipe, 501ULL, 9950u, 45u)) {
        return 4;
    }

    // Cold worker drains both items, then exercises empty-queue OS yield on 2nd poll
    struct rt_batch_os_wait_config wait_cfg = { .sleep_ns = 0u, .reserved_pad = 0u, .wait_calls = 0ULL };
    uint32_t drained = 0u;
    if (!cold_side_drain_with_yield(&pipe, &wait_cfg, &drained) || drained != 2u) {
        return 5;
    }
    if (!cold_side_drain_with_yield(&pipe, &wait_cfg, &drained) || drained != 0u || wait_cfg.wait_calls != 1ULL) {
        return 6;
    }

    // Next steady runloop step collects both completion acks over the return SPSC channel
    sys0_virtual_clock_advance(&vclk, 5ULL);
    if (!hft_pipeline_step_steady(&pipe)) {
        return 7;
    }

    struct hft_book_snapshot_v1 snap;
    hft_pipeline_compute_snapshot(&pipe, &snap);
    if (pipe.cold_persisted_lots != 75ULL || snap.acked_batches != 2u || snap.best_bid_lots != 25u) {
        return 8;
    }
    return 0;
}

#ifdef VERIOBJC_EXAMPLE_MAIN
veriobjc_cold veriobjc_effect_io veriobjc_effect_blocking
int main(void) {
    return run_pipeline_batch_drain_belief();
}
#endif
