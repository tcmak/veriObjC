// pipeline_batch_drain.m — Block 7b Belief-Test Example #4 (OO Migration, Step 8)
// Provenance: OS-seam hot/cold phase barrier (`<vstd/batch.h>` + `pipeline_platform_shims.h`)
//   over `@final` `HftFeedPipeline` (`hft_oo_create_pipeline`), `VVirtualClock`, and
//   typed `struct hft_oo_cold_wait_config`, paired with negative corpus
//   `examples/banned/valid_objc_pipeline_cold_drain_in_steady.m`
//   (100% VeriObjC-native design; zero external code; zero `#if` inside program logic).

#include "feed_book_pipeline_oo.h"
#include "classes/hft_oo_unity.m"
#include "pipeline_platform_shims.h"

struct veriObjC(flat) hft_batch_drain_metrics {
    uint32_t first_drained;
    uint32_t second_drained;
    uint64_t wait_calls;
    uint64_t persisted_lots;
    uint16_t acked_batches;
    uint16_t _pad;
    uint32_t best_bid_lots;
};

// Steady `@nolatency` path submits fills and polls acks with zero OS/blocking calls
veriObjC(nolatency)
static bool steady_feed_trade_and_poll(
    HftFeedPipeline *pipeline,
    uint64_t order_id,
    uint32_t price_ticks,
    uint32_t lots,
    uint32_t wire_seq
) {
    return hft_step_ok([pipeline hotStep:(struct hft_wire_frame){
        .order_id      = order_id,
        .ttl_ticks     = 0ULL,
        .price_ticks   = price_ticks,
        .qty_lots      = lots,
        .msg_kind      = HFT_MSG_TRADE,
        .instrument_id = 1u,
        .wire_seq      = wire_seq
    }]);
}

veriObjC(cold, effect_io, effect_blocking)
int run_pipeline_batch_drain_with_metrics(
    uint8_t *out_jnl,
    size_t jnl_cap,
    size_t *out_jnl_len,
    struct hft_batch_drain_metrics *out_metrics
) {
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
    [vclk initAtTicks:500ULL];

    HftFeedPipeline *pipeline =
        hft_oo_create_pipeline(&boot_arena, boot_cap, vclk, 500ULL);
    if (!pipeline) {
        return 1;
    }

    // Seed resting Bid #501 of 100 lots at 9950
    [vclk advanceBy:5ULL];
    if (!hft_step_ok([pipeline hotStep:(struct hft_wire_frame){
            .order_id      = 501ULL,
            .ttl_ticks     = 500ULL,
            .price_ticks   = 9950u,
            .qty_lots      = 100u,
            .msg_kind      = HFT_MSG_ADD_BID,
            .instrument_id = 1u,
            .wire_seq      = 1u }])) {
        return 2;
    }

    // Execute two steady trades (30 + 45 = 75 lots) -> enqueues 2 cold audit items
    [vclk advanceBy:5ULL];
    if (!steady_feed_trade_and_poll(pipeline, 501ULL, 9950u, 30u, 2u)) {
        return 3;
    }
    [vclk advanceBy:5ULL];
    if (!steady_feed_trade_and_poll(pipeline, 501ULL, 9950u, 45u, 3u)) {
        return 4;
    }

    // Cold worker drains both items, then exercises empty-queue wait shim on 2nd poll
    struct hft_oo_cold_wait_config wait_cfg = {
        .sleep_ns     = 0u,
        .reserved_pad = 0u,
        .wait_calls   = 0ULL
    };
    uint32_t first_drained = 0u;
    if (![pipeline drainColdAuditWithWait:&wait_cfg outDrained:&first_drained] ||
        first_drained != 2u) {
        return 5;
    }
    uint32_t second_drained = 99u;
    if (![pipeline drainColdAuditWithWait:&wait_cfg outDrained:&second_drained] ||
        second_drained != 0u || wait_cfg.wait_calls != 1ULL) {
        return 6;
    }

    // Next steady runloop step collects both completion acks over the return SPSC channel
    [vclk advanceBy:5ULL];
    if (!hft_step_ok([pipeline stepSteady])) {
        return 7;
    }

    struct hft_book_snapshot_v1 snap = {};
    uint64_t persisted_lots = [pipeline coldPersistedLots];
    if (![pipeline computeSnapshot:&snap] ||
        persisted_lots != 75ULL || snap.acked_batches != 2u || snap.best_bid_lots != 25u) {
        return 8;
    }

    if (out_metrics) {
        *out_metrics = (struct hft_batch_drain_metrics){
            .first_drained  = first_drained,
            .second_drained = second_drained,
            .wait_calls     = wait_cfg.wait_calls,
            .persisted_lots = persisted_lots,
            .acked_batches  = snap.acked_batches,
            ._pad           = 0u,
            .best_bid_lots  = snap.best_bid_lots
        };
    }

    if (out_jnl && out_jnl_len) {
        size_t w = 0u;
        if (![pipeline exportJournalVobj:out_jnl cap:jnl_cap written:&w] || w == 0u) {
            return 9;
        }
        *out_jnl_len = w;
    }
    return 0;
}

veriObjC(cold, effect_io, effect_blocking)
int run_pipeline_batch_drain_to_journal(uint8_t *out_jnl, size_t jnl_cap, size_t *out_jnl_len) {
    return run_pipeline_batch_drain_with_metrics(
        out_jnl, jnl_cap, out_jnl_len, (struct hft_batch_drain_metrics *)NULL);
}

veriObjC(cold, effect_io, effect_blocking)
int run_pipeline_batch_drain_belief(void) {
    return run_pipeline_batch_drain_to_journal(NULL, 0u, NULL);
}

#ifdef VERIOBJC_EXAMPLE_MAIN
veriObjC(cold, effect_io, effect_blocking)
int main(void) {
    return run_pipeline_batch_drain_belief();
}
#endif
