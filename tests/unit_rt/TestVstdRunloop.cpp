#include "CppUTest/TestHarness.h"
#include <string.h>

extern "C" {
#include "veriobjc_runtime.h"
#include <vstd/channel.h>
#include <vstd/io.h>
#include <vstd/timer.h>
#include <vstd/runloop.h>
}

// ---------------------------------------------------------------------------
// Composed primitives for Task 7a.4 deterministic virtual-clock testing
// (Rule 10: zero wall-clock or hardware rdtsc reads)
// ---------------------------------------------------------------------------

struct __attribute__((annotate("objc_flat"))) rl_cmd_msg {
    uint32_t seq;
    uint32_t value;
};

vspsc_channel_def(RlCmdChan, struct rl_cmd_msg, 8);
vdma_ring_def(RlRxRing, 16, 8);
vtimer_wheel_def(RlTimerWheel, 4, 2, 8);
vrunloop_def(RlEngine, 4, 4);

struct rl_pipeline_ctx {
    RlCmdChan    chan;
    RlRxRing     ring;
    RlTimerWheel wheel;
    uint64_t     acc_value;
    uint32_t     rx_bytes_total;
    uint32_t     timers_fired_total;
};

static uint32_t poll_cmd_chan(void *ctx, vticks now, uint32_t budget) {
    (void)now;
    struct rl_pipeline_ctx *p = (struct rl_pipeline_ctx *)ctx;
    struct rl_cmd_msg batch[4];
    uint32_t drained = 0u;
    if (vrunloop_drain_spsc(&p->chan, batch, budget, &drained) != VRUNLOOP_OK) {
        return 0u;
    }
    for (uint32_t i = 0u; i < drained; ++i) {
        p->acc_value += (uint64_t)batch[i].value;
    }
    return drained;
}

static uint32_t poll_rx_ring(void *ctx, vticks now, uint32_t budget) {
    (void)now;
    struct rl_pipeline_ctx *p = (struct rl_pipeline_ctx *)ctx;
    uint8_t frames[4][16];
    uint32_t lens[4];
    uint32_t drained = 0u;
    if (vrunloop_drain_dma_ring(&p->ring, &frames[0][0], 16u, budget, lens, &drained) != VRUNLOOP_OK) {
        return 0u;
    }
    for (uint32_t i = 0u; i < drained; ++i) {
        p->rx_bytes_total += lens[i];
    }
    return drained;
}

static uint32_t poll_timers(void *ctx, vticks now, uint32_t budget) {
    struct rl_pipeline_ctx *p = (struct rl_pipeline_ctx *)ctx;
    uint32_t expired[4];
    uint32_t fired = 0u;
    if (vrunloop_poll_timers(&p->wheel, now, expired, budget, &fired) != VRUNLOOP_OK) {
        return 0u;
    }
    p->timers_fired_total += fired;
    return fired;
}

static uint32_t rogue_overbudget_pollable(void *ctx, vticks now, uint32_t budget) {
    (void)ctx;
    (void)now;
    return budget + 1u; // Violates lmax contract -> must fail closed!
}

TEST_GROUP(VstdRunloopGroup) {};

TEST(VstdRunloopGroup, InitAndNullGuards) {
    RlEngine loop;
    vrunloop_init(&loop, (vticks){ .raw = 100ULL });
    UNSIGNED_LONGS_EQUAL(100ULL, loop.core.now.raw);
    UNSIGNED_LONGS_EQUAL(0u, loop.core.pollable_count);
    UNSIGNED_LONGS_EQUAL(4u, loop.core.max_pollables);
    UNSIGNED_LONGS_EQUAL(4u, loop.core.max_work_per_pollable);
    UNSIGNED_LONGS_EQUAL(0ULL, loop.core.step_seq);

    // Null guards
    vrunloop_init((RlEngine *)NULL, (vticks){ .raw = 0ULL });
    CHECK_EQUAL(VRUNLOOP_ERR_INVALID_ARG,
                vrunloop_register((RlEngine *)NULL, poll_cmd_chan, NULL, 2u, NULL));
    CHECK_EQUAL(VRUNLOOP_ERR_INVALID_ARG,
                vrunloop_step((RlEngine *)NULL, (vticks){ .raw = 1ULL }, NULL));
}

TEST(VstdRunloopGroup, RegisterValidAndUnboundedRejected) {
    RlEngine loop;
    vrunloop_init(&loop, (vticks){ .raw = 0ULL });

    // Null poll_fn rejected
    CHECK_EQUAL(VRUNLOOP_ERR_INVALID_ARG,
                vrunloop_register(&loop, NULL, NULL, 2u, NULL));

    // Zero budget rejected
    CHECK_EQUAL(VRUNLOOP_ERR_BUDGET_ZERO,
                vrunloop_register(&loop, poll_cmd_chan, NULL, 0u, NULL));

    // Unbounded / over-ceiling budget (> MaxWorkPerPollable = 4) rejected fail-closed
    CHECK_EQUAL(VRUNLOOP_ERR_BUDGET_EXCEEDED,
                vrunloop_register(&loop, poll_cmd_chan, NULL, 5u, NULL));
    CHECK_EQUAL(VRUNLOOP_ERR_BUDGET_EXCEEDED,
                vrunloop_register(&loop, poll_cmd_chan, NULL, UINT32_MAX, NULL));

    // Register up to MaxPollables = 4
    for (uint32_t i = 0u; i < 4u; ++i) {
        uint32_t id = 99u;
        CHECK_EQUAL(VRUNLOOP_OK,
                    vrunloop_register(&loop, poll_cmd_chan, NULL, 4u, &id));
        UNSIGNED_LONGS_EQUAL(i, id);
    }

    // 5th pollable rejected with CAPACITY_FULL
    CHECK_EQUAL(VRUNLOOP_ERR_CAPACITY_FULL,
                vrunloop_register(&loop, poll_cmd_chan, NULL, 4u, NULL));
}

static void run_deterministic_scenario(struct vrunloop_step_result out_traces[4],
                                       struct rl_pipeline_ctx *out_ctx) {
    struct rl_pipeline_ctx ctx;
    memset(&ctx, 0, sizeof(ctx));
    vspsc_channel_init(&ctx.chan);
    vdma_ring_init(&ctx.ring);
    vtimer_wheel_init(&ctx.wheel, (vticks){ .raw = 0ULL });

    RlEngine loop;
    vrunloop_init(&loop, (vticks){ .raw = 0ULL });
    CHECK_EQUAL(VRUNLOOP_OK, vrunloop_register(&loop, poll_cmd_chan, &ctx, 4u, NULL));
    CHECK_EQUAL(VRUNLOOP_OK, vrunloop_register(&loop, poll_rx_ring, &ctx, 2u, NULL));
    CHECK_EQUAL(VRUNLOOP_OK, vrunloop_register(&loop, poll_timers, &ctx, 4u, NULL));

    // Enqueue 6 SPSC messages (exceeds per-step budget 4 -> splits 4 + 2 across steps 1 & 2)
    for (uint32_t i = 1u; i <= 6u; ++i) {
        struct rl_cmd_msg m = { .seq = i, .value = i * 10u };
        CHECK_TRUE(vspsc_channel_send(&ctx.chan, m));
    }

    // Submit 3 DMA frames of 5 bytes each (exceeds per-step budget 2 -> splits 2 + 1)
    const uint8_t payload5[5] = { 1u, 2u, 3u, 4u, 5u };
    CHECK_TRUE(vdma_ring_submit(&ctx.ring, payload5, 5u));
    CHECK_TRUE(vdma_ring_submit(&ctx.ring, payload5, 5u));
    CHECK_TRUE(vdma_ring_submit(&ctx.ring, payload5, 5u));

    // Schedule 2 timers at virtual tick 30
    CHECK_EQUAL(VTIMER_OK,
                vtimer_wheel_schedule(&ctx.wheel, 0u, (vdeadline){ .expiry = { .raw = 30ULL } }));
    CHECK_EQUAL(VTIMER_OK,
                vtimer_wheel_schedule(&ctx.wheel, 1u, (vdeadline){ .expiry = { .raw = 30ULL } }));

    const uint64_t ticks[4] = { 10ULL, 20ULL, 30ULL, 40ULL };
    for (uint32_t s = 0u; s < 4u; ++s) {
        CHECK_EQUAL(VRUNLOOP_OK,
                    vrunloop_step(&loop, (vticks){ .raw = ticks[s] }, &out_traces[s]));
    }
    *out_ctx = ctx;
}

TEST(VstdRunloopGroup, DeterministicComposedStepTraceAcrossRuns) {
    struct vrunloop_step_result traces_a[4];
    struct vrunloop_step_result traces_b[4];
    struct rl_pipeline_ctx ctx_a;
    struct rl_pipeline_ctx ctx_b;

    run_deterministic_scenario(traces_a, &ctx_a);
    run_deterministic_scenario(traces_b, &ctx_b);

    // Step 0 (tick 10): 4 SPSC msgs + 2 DMA frames + 0 timers = 6 work
    UNSIGNED_LONGS_EQUAL(1ULL, traces_a[0].step_seq);
    UNSIGNED_LONGS_EQUAL(6u, traces_a[0].total_work);
    UNSIGNED_LONGS_EQUAL(4u, traces_a[0].per_pollable_work[0]);
    UNSIGNED_LONGS_EQUAL(2u, traces_a[0].per_pollable_work[1]);
    UNSIGNED_LONGS_EQUAL(0u, traces_a[0].per_pollable_work[2]);

    // Step 1 (tick 20): remaining 2 SPSC msgs + remaining 1 DMA frame + 0 timers = 3 work
    UNSIGNED_LONGS_EQUAL(2ULL, traces_a[1].step_seq);
    UNSIGNED_LONGS_EQUAL(3u, traces_a[1].total_work);
    UNSIGNED_LONGS_EQUAL(2u, traces_a[1].per_pollable_work[0]);
    UNSIGNED_LONGS_EQUAL(1u, traces_a[1].per_pollable_work[1]);
    UNSIGNED_LONGS_EQUAL(0u, traces_a[1].per_pollable_work[2]);

    // Step 2 (tick 30): 0 SPSC + 0 DMA + 2 timers expired = 2 work
    UNSIGNED_LONGS_EQUAL(3ULL, traces_a[2].step_seq);
    UNSIGNED_LONGS_EQUAL(2u, traces_a[2].total_work);
    UNSIGNED_LONGS_EQUAL(2u, traces_a[2].per_pollable_work[2]);

    // Step 3 (tick 40): idle step = 0 work
    UNSIGNED_LONGS_EQUAL(4ULL, traces_a[3].step_seq);
    UNSIGNED_LONGS_EQUAL(0u, traces_a[3].total_work);

    UNSIGNED_LONGS_EQUAL(210ULL, ctx_a.acc_value);
    UNSIGNED_LONGS_EQUAL(15u, ctx_a.rx_bytes_total);
    UNSIGNED_LONGS_EQUAL(2u, ctx_a.timers_fired_total);

    // Bit-identical determinism across independent runs
    LONGS_EQUAL(0, memcmp(traces_a, traces_b, sizeof(traces_a)));
    UNSIGNED_LONGS_EQUAL(ctx_a.acc_value, ctx_b.acc_value);
    UNSIGNED_LONGS_EQUAL(ctx_a.rx_bytes_total, ctx_b.rx_bytes_total);
    UNSIGNED_LONGS_EQUAL(ctx_a.timers_fired_total, ctx_b.timers_fired_total);
}

TEST(VstdRunloopGroup, StepClockRegressionNullTraceAndRoguePollable) {
    RlEngine loop;
    vrunloop_init(&loop, (vticks){ .raw = 50ULL });

    // Clock regression rejected fail-closed
    CHECK_EQUAL(VRUNLOOP_ERR_CLOCK_REGRESSION,
                vrunloop_step(&loop, (vticks){ .raw = 49ULL }, NULL));

    // Step with NULL trace pointer succeeds when valid
    CHECK_EQUAL(VRUNLOOP_OK,
                vrunloop_step(&loop, (vticks){ .raw = 50ULL }, NULL));

    // Rogue pollable returning > budget fails closed
    CHECK_EQUAL(VRUNLOOP_OK,
                vrunloop_register(&loop, rogue_overbudget_pollable, NULL, 3u, NULL));
    CHECK_EQUAL(VRUNLOOP_ERR_BUDGET_EXCEEDED,
                vrunloop_step(&loop, (vticks){ .raw = 51ULL }, NULL));
}

TEST(VstdRunloopGroup, DirectDrainAdaptersEdgeCases) {
    RlCmdChan chan;
    vspsc_channel_init(&chan);
    struct rl_cmd_msg out_msgs[4];
    uint32_t count = 0u;

    CHECK_EQUAL(VRUNLOOP_ERR_INVALID_ARG,
                vrunloop_drain_spsc((RlCmdChan *)NULL, out_msgs, 2u, &count));
    CHECK_EQUAL(VRUNLOOP_ERR_INVALID_ARG,
                vrunloop_drain_spsc(&chan, (struct rl_cmd_msg *)NULL, 2u, &count));
    CHECK_EQUAL(VRUNLOOP_ERR_BUDGET_ZERO,
                vrunloop_drain_spsc(&chan, out_msgs, 0u, &count));
    CHECK_EQUAL(VRUNLOOP_ERR_BUDGET_EXCEEDED,
                vrunloop_drain_spsc(&chan, out_msgs, VRUNLOOP_LMAX_CAP + 1u, &count));
    // NULL out_count allowed
    CHECK_EQUAL(VRUNLOOP_OK,
                vrunloop_drain_spsc(&chan, out_msgs, 2u, NULL));

    RlRxRing ring;
    vdma_ring_init(&ring);
    uint8_t frames[2][16];
    uint32_t lens[2];

    CHECK_EQUAL(VRUNLOOP_ERR_INVALID_ARG,
                vrunloop_drain_dma_ring((RlRxRing *)NULL, &frames[0][0], 16u, 2u, lens, &count));
    CHECK_EQUAL(VRUNLOOP_ERR_INVALID_ARG,
                vrunloop_drain_dma_ring(&ring, NULL, 16u, 2u, lens, &count));
    CHECK_EQUAL(VRUNLOOP_ERR_INVALID_ARG,
                vrunloop_drain_dma_ring(&ring, &frames[0][0], 0u, 2u, lens, &count));
    CHECK_EQUAL(VRUNLOOP_ERR_INVALID_ARG,
                vrunloop_drain_dma_ring(&ring, &frames[0][0], 16u, 2u, NULL, &count));
    CHECK_EQUAL(VRUNLOOP_ERR_BUDGET_ZERO,
                vrunloop_drain_dma_ring(&ring, &frames[0][0], 16u, 0u, lens, &count));
    CHECK_EQUAL(VRUNLOOP_ERR_BUDGET_EXCEEDED,
                vrunloop_drain_dma_ring(&ring, &frames[0][0], 16u, VRUNLOOP_LMAX_CAP + 1u, lens, &count));
    CHECK_EQUAL(VRUNLOOP_OK,
                vrunloop_drain_dma_ring(&ring, &frames[0][0], 16u, 2u, lens, NULL));

    RlTimerWheel wheel;
    vtimer_wheel_init(&wheel, (vticks){ .raw = 10ULL });
    uint32_t expired[2];

    CHECK_EQUAL(VRUNLOOP_ERR_INVALID_ARG,
                vrunloop_poll_timers((RlTimerWheel *)NULL, (vticks){ .raw = 10ULL }, expired, 2u, &count));
    CHECK_EQUAL(VRUNLOOP_ERR_INVALID_ARG,
                vrunloop_poll_timers(&wheel, (vticks){ .raw = 10ULL }, NULL, 2u, &count));
    CHECK_EQUAL(VRUNLOOP_ERR_BUDGET_ZERO,
                vrunloop_poll_timers(&wheel, (vticks){ .raw = 10ULL }, expired, 0u, &count));
    CHECK_EQUAL(VRUNLOOP_ERR_BUDGET_EXCEEDED,
                vrunloop_poll_timers(&wheel, (vticks){ .raw = 10ULL }, expired, VRUNLOOP_LMAX_CAP + 1u, &count));
    CHECK_EQUAL(VRUNLOOP_ERR_CLOCK_REGRESSION,
                vrunloop_poll_timers(&wheel, (vticks){ .raw = 5ULL }, expired, 2u, &count));

    // Partial timer drain (3 timers at tick 12, budget = 2 => VTIMER_OK_PARTIAL mapped cleanly to VRUNLOOP_OK)
    for (uint32_t i = 0u; i < 3u; ++i) {
        CHECK_EQUAL(VTIMER_OK,
                    vtimer_wheel_schedule(&wheel, i, (vdeadline){ .expiry = { .raw = 12ULL } }));
    }
    CHECK_EQUAL(VRUNLOOP_OK,
                vrunloop_poll_timers(&wheel, (vticks){ .raw = 12ULL }, expired, 2u, &count));
    UNSIGNED_LONGS_EQUAL(2u, count);
    CHECK_EQUAL(VRUNLOOP_OK,
                vrunloop_poll_timers(&wheel, (vticks){ .raw = 12ULL }, expired, 2u, NULL));
}
