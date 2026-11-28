// Valid VeriObjC (Task 7a.4): deterministic step-based runloop composing
// vspsc_channel, vdma_ring, and vtimer_wheel on an injected virtual clock.

#include "veriobjc_runtime.h"
#include <vstd/channel.h>
#include <vstd/io.h>
#include <vstd/timer.h>
#include <vstd/runloop.h>

struct __attribute__((annotate("objc_flat"))) step_event_t {
    uint32_t id;
    uint32_t qty;
};

vspsc_channel_def(StepEventChan, struct step_event_t, 8);
vdma_ring_def(StepFrameRing, 32, 8);
vtimer_wheel_def(StepTimerWheel, 4, 2, 8);
vrunloop_def(StepRunloop, 4, 4);

struct step_engine_state {
    StepEventChan  chan;
    StepFrameRing  ring;
    StepTimerWheel timers;
    uint64_t       total_qty;
};

veriobjc_nolatency
static uint32_t poll_events_nolatency(void *ctx, vticks now, uint32_t budget) {
    (void)now;
    struct step_engine_state *st = (struct step_engine_state *)ctx;
    struct step_event_t batch[4];
    uint32_t drained = 0u;
    if (vrunloop_drain_spsc(&st->chan, batch, budget, &drained) != VRUNLOOP_OK) {
        return 0u;
    }
    for (uint32_t i = 0u; i < drained; ++i) {
        st->total_qty += (uint64_t)batch[i].qty;
    }
    return drained;
}

veriobjc_nolatency
vrunloop_status_t run_steady_step(StepRunloop *loop, vticks now, struct vrunloop_step_result *trace) {
    return vrunloop_step(loop, now, trace);
}

vrunloop_status_t init_step_engine(StepRunloop *loop, struct step_engine_state *st) {
    vspsc_channel_init(&st->chan);
    vdma_ring_init(&st->ring);
    vtimer_wheel_init(&st->timers, (vticks){ .raw = 0ULL });
    st->total_qty = 0ULL;
    vrunloop_init(loop, (vticks){ .raw = 0ULL });
    return vrunloop_register(loop, poll_events_nolatency, st, 4u, NULL);
}
