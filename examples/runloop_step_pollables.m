// runloop_step_pollables.m — Task 7a.4 Positive Example (<vstd/runloop.h>)
// Demonstrates deterministic step-based busy-poll composition over
// vspsc_channel (Task 3.8), vdma_ring (Task 3.11), and vtimer_wheel (Task 7a.3)
// with bounded per-pollable budgets (`lmax` contract) on a virtual tick clock.
//
// Build:
//   clang-23 -std=gnu23 -O2 -Werror -fblocks \
//            -Xclang -load -Xclang build/libVeriObjCPlugin.so \
//            -Xclang -add-plugin -Xclang veriobjc-check \
//            -I./rt/include -I./vstd/include \
//            -c examples/runloop_step_pollables.m \
//            -o build/runloop_step_pollables.o

#include "veriobjc_runtime.h"
#include <vstd/channel.h>
#include <vstd/io.h>
#include <vstd/timer.h>
#include <vstd/runloop.h>

struct __attribute__((annotate("objc_flat"))) feed_tick_msg {
    uint32_t symbol_id;
    uint32_t price_ticks;
};

vspsc_channel_def(FeedCmdChan, struct feed_tick_msg, 8);
vdma_ring_def(WireRxRing, 16, 8);
vtimer_wheel_def(HeartbeatWheel, 4, 2, 8);
vrunloop_def(SteadyEngine, 3, 4);

struct engine_ctx {
    FeedCmdChan    cmd_chan;
    WireRxRing     rx_ring;
    HeartbeatWheel timers;
    uint64_t       notional_sum;
    uint32_t       frames_seen;
    uint32_t       heartbeats_fired;
};

veriobjc_nolatency
static uint32_t poll_feed_cmds(void *ctx, vticks now, uint32_t budget) {
    (void)now;
    struct engine_ctx *st = (struct engine_ctx *)ctx;
    struct feed_tick_msg batch[4];
    uint32_t drained = 0u;
    if (vrunloop_drain_spsc(&st->cmd_chan, batch, budget, &drained) != VRUNLOOP_OK) {
        return 0u;
    }
    for (uint32_t i = 0u; i < drained; ++i) {
        st->notional_sum += (uint64_t)batch[i].price_ticks;
    }
    return drained;
}

veriobjc_nolatency
static uint32_t poll_wire_rx(void *ctx, vticks now, uint32_t budget) {
    (void)now;
    struct engine_ctx *st = (struct engine_ctx *)ctx;
    uint8_t frames[4][16];
    uint32_t lens[4];
    uint32_t drained = 0u;
    if (vrunloop_drain_dma_ring(&st->rx_ring, &frames[0][0], 16u, budget, lens, &drained) != VRUNLOOP_OK) {
        return 0u;
    }
    st->frames_seen += drained;
    return drained;
}

veriobjc_nolatency
static uint32_t poll_heartbeats(void *ctx, vticks now, uint32_t budget) {
    struct engine_ctx *st = (struct engine_ctx *)ctx;
    uint32_t expired[4];
    uint32_t fired = 0u;
    if (vrunloop_poll_timers(&st->timers, now, expired, budget, &fired) != VRUNLOOP_OK) {
        return 0u;
    }
    st->heartbeats_fired += fired;
    return fired;
}

veriobjc_nolatency
static vrunloop_status_t steady_step_once(SteadyEngine *loop, vticks now, struct vrunloop_step_result *trace) {
    return vrunloop_step(loop, now, trace);
}

vrunloop_status_t run_runloop_example_demo(void) {
    struct engine_ctx st;
    vspsc_channel_init(&st.cmd_chan);
    vdma_ring_init(&st.rx_ring);
    vtimer_wheel_init(&st.timers, (vticks){ .raw = 0ULL });
    st.notional_sum = 0ULL;
    st.frames_seen = 0u;
    st.heartbeats_fired = 0u;

    SteadyEngine loop;
    vrunloop_init(&loop, (vticks){ .raw = 0ULL });
    if (vrunloop_register(&loop, poll_feed_cmds, &st, 4u, NULL) != VRUNLOOP_OK) {
        return VRUNLOOP_ERR_INVALID_ARG;
    }
    if (vrunloop_register(&loop, poll_wire_rx, &st, 4u, NULL) != VRUNLOOP_OK) {
        return VRUNLOOP_ERR_INVALID_ARG;
    }
    if (vrunloop_register(&loop, poll_heartbeats, &st, 4u, NULL) != VRUNLOOP_OK) {
        return VRUNLOOP_ERR_INVALID_ARG;
    }

    struct feed_tick_msg m1 = { .symbol_id = 1u, .price_ticks = 1050u };
    struct feed_tick_msg m2 = { .symbol_id = 2u, .price_ticks = 2050u };
    (void)vspsc_channel_send(&st.cmd_chan, m1);
    (void)vspsc_channel_send(&st.cmd_chan, m2);

    const uint8_t pkt[4] = { 0xAAu, 0xBBu, 0xCCu, 0xDDu };
    (void)vdma_ring_submit(&st.rx_ring, pkt, 4u);

    vdeadline hb = vdeadline_after((vticks){ .raw = 0ULL }, (vticks){ .raw = 25ULL });
    if (vtimer_wheel_schedule(&st.timers, 0u, hb) != VTIMER_OK) {
        return VRUNLOOP_ERR_INVALID_ARG;
    }

    struct vrunloop_step_result tr1;
    struct vrunloop_step_result tr2;
    vrunloop_status_t rc = steady_step_once(&loop, (vticks){ .raw = 10ULL }, &tr1);
    if (rc != VRUNLOOP_OK || tr1.total_work != 3u) {
        return VRUNLOOP_ERR_INVALID_ARG;
    }

    rc = steady_step_once(&loop, (vticks){ .raw = 25ULL }, &tr2);
    if (rc != VRUNLOOP_OK || tr2.total_work != 1u || st.notional_sum != 3100ULL || st.heartbeats_fired != 1u) {
        return VRUNLOOP_ERR_INVALID_ARG;
    }
    return VRUNLOOP_OK;
}

#ifdef VERIOBJC_EXAMPLE_MAIN
int main(void) {
    return (run_runloop_example_demo() == VRUNLOOP_OK) ? 0 : 1;
}
#endif
