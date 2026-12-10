// runloop_step_pollables.m — Task 7a.4 & OO Refactoring Step 9 (<vstd/runloop.h>, <vstd/runloop_sealed.h>)
// Demonstrates deterministic step-based busy-poll composition over closed-world
// `@sealed` pollable objects (`vrunloop_sealed_def`) owning `vspsc_channel`,
// `vdma_ring`, and `vtimer_wheel` independently (zero shared `engine_ctx`,
// zero `void *ctx` callbacks).
//
// Build:
//   clang-23 -std=gnu23 -O2 -Werror -fblocks \
//            -Xclang -load -Xclang build/libVeriObjCPlugin.so \
//            -Xclang -add-plugin -Xclang veriobjc-check \
//            -fpass-plugin=build/libVeriObjCPlugin.so \
//            -I./rt/include -I./vstd/include \
//            -c examples/runloop_step_pollables.m \
//            -o build/runloop_step_pollables.o

#include "veriobjc_runtime.h"
#include <vstd/channel.h>
#include <vstd/io.h>
#include <vstd/timer.h>
#include <vstd/runloop.h>
#include <vstd/runloop_sealed.h>

struct veriObjC(flat) feed_tick_msg {
    uint32_t symbol_id;
    uint32_t price_ticks;
};

vspsc_channel_def(FeedCmdChan, struct feed_tick_msg, 8);
vdma_ring_def(WireRxRing, 16, 8);
vtimer_wheel_def(HeartbeatWheel, 4, 2, 8);

#define ENGINE_POLL_BATCH_CAP        4u
#define ENGINE_POLL_ERR_DRAIN_FAILED 2u

__attribute__((objc_root_class))
veriObjC(sealed)
@interface EnginePollable
- (vrunloop_poll_result_t)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency);
@end

@implementation EnginePollable
- (vrunloop_poll_result_t)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency) {
    (void)now;
    (void)budget;
    return vresult_err(vrunloop_poll_result_t, VRUNLOOP_SEALED_ERR_INVALID_STATE);
}
@end

// 1. SPSC command pollable owning its own `FeedCmdChan` and `notional_sum`
veriObjC(sealed, final)
@interface FeedCmdPollable : EnginePollable {
@private
    FeedCmdChan cmd_chan;
    uint64_t    notional_sum;
}
- (void)initChannel veriObjC(cold);
- (bool)sendCommand:(struct feed_tick_msg)msg veriObjC(nolatency);
- (uint64_t)notionalSum veriObjC(pure, nolatency);
- (vrunloop_poll_result_t)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency);
@end

@implementation FeedCmdPollable
- (void)initChannel veriObjC(cold) {
    vspsc_channel_init(&self->cmd_chan);
    self->notional_sum = 0ULL;
}
- (bool)sendCommand:(struct feed_tick_msg)msg veriObjC(nolatency) {
    return vspsc_channel_send(&self->cmd_chan, msg);
}
- (uint64_t)notionalSum veriObjC(pure, nolatency) {
    return self->notional_sum;
}
- (vrunloop_poll_result_t)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency) {
    (void)now;
    struct feed_tick_msg batch[ENGINE_POLL_BATCH_CAP];
    uint32_t cap = (budget <= ENGINE_POLL_BATCH_CAP) ? budget : ENGINE_POLL_BATCH_CAP;
    uint32_t drained = 0u;
    if (vrunloop_drain_spsc(&self->cmd_chan, batch, cap, &drained) != VRUNLOOP_OK) {
        return vresult_err(vrunloop_poll_result_t, ENGINE_POLL_ERR_DRAIN_FAILED);
    }
    for (uint32_t i = 0u; i < drained; ++i) {
        self->notional_sum += (uint64_t)batch[i].price_ticks;
    }
    return vresult_ok(vrunloop_poll_result_t, drained);
}
@end

// 2. Wire DMA ring pollable owning its own `WireRxRing` and `frames_seen`
veriObjC(sealed, final)
@interface WireRxPollable : EnginePollable {
@private
    WireRxRing rx_ring;
    uint32_t   frames_seen;
}
- (void)initRing veriObjC(cold);
- (bool)submitPacket:(const void *)pkt len:(uint32_t)bytes veriObjC(nolatency);
- (uint32_t)framesSeen veriObjC(pure, nolatency);
- (vrunloop_poll_result_t)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency);
@end

@implementation WireRxPollable
- (void)initRing veriObjC(cold) {
    vdma_ring_init(&self->rx_ring);
    self->frames_seen = 0u;
}
- (bool)submitPacket:(const void *)pkt len:(uint32_t)bytes veriObjC(nolatency) {
    return vdma_ring_submit(&self->rx_ring, pkt, bytes);
}
- (uint32_t)framesSeen veriObjC(pure, nolatency) {
    return self->frames_seen;
}
- (vrunloop_poll_result_t)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency) {
    (void)now;
    uint8_t frames[ENGINE_POLL_BATCH_CAP][16];
    uint32_t lens[ENGINE_POLL_BATCH_CAP];
    uint32_t cap = (budget <= ENGINE_POLL_BATCH_CAP) ? budget : ENGINE_POLL_BATCH_CAP;
    uint32_t drained = 0u;
    if (vrunloop_drain_dma_ring(&self->rx_ring, &frames[0][0], 16u, cap, lens, &drained) != VRUNLOOP_OK) {
        return vresult_err(vrunloop_poll_result_t, ENGINE_POLL_ERR_DRAIN_FAILED);
    }
    self->frames_seen += drained;
    return vresult_ok(vrunloop_poll_result_t, drained);
}
@end

// 3. Heartbeat timer wheel pollable owning its own `HeartbeatWheel` and `heartbeats_fired`
veriObjC(sealed, final)
@interface HeartbeatTimerPollable : EnginePollable {
@private
    HeartbeatWheel timers;
    uint32_t       heartbeats_fired;
}
- (void)initAtTick:(vticks)start_tick veriObjC(cold);
- (bool)scheduleSlot:(uint32_t)slot deadline:(vdeadline)dl veriObjC(nolatency);
- (uint32_t)heartbeatsFired veriObjC(pure, nolatency);
- (vrunloop_poll_result_t)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency);
@end

@implementation HeartbeatTimerPollable
- (void)initAtTick:(vticks)start_tick veriObjC(cold) {
    vtimer_wheel_init(&self->timers, start_tick);
    self->heartbeats_fired = 0u;
}
- (bool)scheduleSlot:(uint32_t)slot deadline:(vdeadline)dl veriObjC(nolatency) {
    return vtimer_wheel_schedule(&self->timers, slot, dl) == VTIMER_OK;
}
- (uint32_t)heartbeatsFired veriObjC(pure, nolatency) {
    return self->heartbeats_fired;
}
- (vrunloop_poll_result_t)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency) {
    uint32_t expired[ENGINE_POLL_BATCH_CAP];
    uint32_t cap = (budget <= ENGINE_POLL_BATCH_CAP) ? budget : ENGINE_POLL_BATCH_CAP;
    uint32_t fired = 0u;
    if (vrunloop_poll_timers(&self->timers, now, expired, cap, &fired) != VRUNLOOP_OK) {
        return vresult_err(vrunloop_poll_result_t, ENGINE_POLL_ERR_DRAIN_FAILED);
    }
    self->heartbeats_fired += fired;
    return vresult_ok(vrunloop_poll_result_t, fired);
}
@end

vrunloop_sealed_def(SteadyObjectEngine, EnginePollable, 3)

vrunloop_status_t run_runloop_example_demo(void) veriObjC(cold) {
    static uint8_t arena_mem[4096] veriObjC(aligned(64));
    struct veriobjc_stack arena;
    veriobjc_stack_init(&arena, arena_mem, sizeof(arena_mem));

    FeedCmdPollable        *cmd_poll  = veriobjc_alloc_sealed(FeedCmdPollable, &arena);
    WireRxPollable         *wire_poll = veriobjc_alloc_sealed(WireRxPollable, &arena);
    HeartbeatTimerPollable *hb_poll   = veriobjc_alloc_sealed(HeartbeatTimerPollable, &arena);
    SteadyObjectEngine     *loop      = veriobjc_alloc_sealed(SteadyObjectEngine, &arena);
    if (!cmd_poll || !wire_poll || !hb_poll || !loop) {
        return VRUNLOOP_ERR_INVALID_ARG;
    }

    [cmd_poll initChannel];
    [wire_poll initRing];
    [hb_poll initAtTick:(vticks){ .raw = 0ULL }];
    if (![loop initAtTick:(vticks){ .raw = 0ULL }]) {
        return VRUNLOOP_ERR_INVALID_ARG;
    }

    if (![loop registerPollable:cmd_poll budget:ENGINE_POLL_BATCH_CAP] ||
        ![loop registerPollable:wire_poll budget:ENGINE_POLL_BATCH_CAP] ||
        ![loop registerPollable:hb_poll budget:ENGINE_POLL_BATCH_CAP]) {
        return VRUNLOOP_ERR_INVALID_ARG;
    }

    if (![cmd_poll sendCommand:(struct feed_tick_msg){ .symbol_id = 1u, .price_ticks = 1050u }] ||
        ![cmd_poll sendCommand:(struct feed_tick_msg){ .symbol_id = 2u, .price_ticks = 2050u }]) {
        return VRUNLOOP_ERR_INVALID_ARG;
    }

    const uint8_t pkt[4] = { 0xAAu, 0xBBu, 0xCCu, 0xDDu };
    if (![wire_poll submitPacket:pkt len:sizeof(pkt)]) {
        return VRUNLOOP_ERR_INVALID_ARG;
    }

    vdeadline hb = vdeadline_after((vticks){ .raw = 0ULL }, (vticks){ .raw = 25ULL });
    if (![hb_poll scheduleSlot:0u deadline:hb]) {
        return VRUNLOOP_ERR_INVALID_ARG;
    }

    struct vrunloop_step_result tr1;
    vrunloop_sealed_step_result_t s1 = [loop stepAt:(vticks){ .raw = 10ULL } trace:&tr1];
    if (vresult_is_ok(s1)) {
        if (vresult_unwrap_checked(s1) != 3u || tr1.total_work != 3u) {
            return VRUNLOOP_ERR_INVALID_ARG;
        }
    } else {
        return VRUNLOOP_ERR_INVALID_ARG;
    }

    struct vrunloop_step_result tr2;
    vrunloop_sealed_step_result_t s2 = [loop stepAt:(vticks){ .raw = 25ULL } trace:&tr2];
    if (vresult_is_ok(s2)) {
        if (vresult_unwrap_checked(s2) != 1u ||
            [cmd_poll notionalSum] != 3100ULL ||
            [wire_poll framesSeen] != 1u ||
            [hb_poll heartbeatsFired] != 1u) {
            return VRUNLOOP_ERR_INVALID_ARG;
        }
    } else {
        return VRUNLOOP_ERR_INVALID_ARG;
    }
    return VRUNLOOP_OK;
}

#ifdef VERIOBJC_EXAMPLE_MAIN
int main(void) veriObjC(cold) {
    return (run_runloop_example_demo() == VRUNLOOP_OK) ? 0 : 1;
}
#endif
