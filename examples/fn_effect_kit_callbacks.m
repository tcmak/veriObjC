// examples/fn_effect_kit_callbacks.m — Task 7c.1 Effect-Carrying Function Types
// Demonstrates `veriObjC(fn_effect(...))` across all four kit callback boundaries
// (`LG-002` & `LG-003` closed at compile time with zero runtime overhead):
//   1. `<sys0/time.h>` `sys0_tick_source_fn` (`fn_effect(nolatency)`) — accepts `@pure`
//      tick reader by guarantee contravariance (`pure => nolatency`).
//   2. `<vstd/timer.h>` `vtimer_tick_source_fn` (`fn_effect(nolatency)`) — bounded spin.
//   3. `<vstd/runloop.h>` `vrunloop_poll_fn` (`fn_effect(nolatency)`) — steady pollable.
//   4. `<vstd/batch.h>` `vbatch_handler_fn` (`fn_effect(cold, effect_io, effect_blocking)`)
//      & `<host/journal_replay.h>` `rt_journal_replay_step_fn` (`fn_effect(cold, effect_io)`)
//      — accept `@nolatency` and `@cold` handlers by permission covariance.

#include "veriobjc_runtime.h"
#include <sys0/time.h>
#include <vstd/timer.h>
#include <vstd/runloop.h>
#include <vstd/batch.h>
#include <vstd/journal.h>
#include <host/journal_replay.h>

struct veriObjC(flat) kit_fill_req {
    uint32_t order_id;
    uint32_t lots;
};

struct veriObjC(flat) kit_fill_ack {
    uint32_t order_id;
    uint32_t persisted_lots;
};

vspsc_channel_def(KitOrderChan4, uint32_t, 4);
vrunloop_def(KitSteadyLoop4, 4, 8);
vbatch_exchange_def(KitAuditBatch4, struct kit_fill_req, struct kit_fill_ack, 4);
vjournal_def(KitJournal8, 8);

struct kit_demo_ctx {
    KitOrderChan4  in_chan;
    KitAuditBatch4 batch;
    KitJournal8    journal;
    uint64_t       clock_ticks;
    uint32_t       steady_lots;
    uint32_t       cold_persisted_lots;
};

// `@pure` converts to `sys0_tick_source_fn` (`fn_effect(nolatency)`)
veriObjC(pure, nolatency)
static vticks kit_read_virtual_ticks(void *raw_ctx) {
    const uint64_t *ticks = (const uint64_t *)raw_ctx;
    return (vticks){ .raw = ticks ? *ticks : 0ULL };
}

// `@nolatency` stepping reader converts to `vtimer_tick_source_fn` (`fn_effect(nolatency)`)
veriObjC(nolatency)
static vticks kit_step_spin_ticks(void *raw_ctx) {
    uint64_t *ticks = (uint64_t *)raw_ctx;
    if (!ticks) {
        return (vticks){ .raw = 0ULL };
    }
    *ticks += 5ULL;
    return (vticks){ .raw = *ticks };
}

// `@nolatency` pollable matches `vrunloop_poll_fn` (`fn_effect(nolatency)`)
veriObjC(nolatency)
static uint32_t kit_poll_orders(void *raw_ctx, vticks now, uint32_t budget) {
    struct kit_demo_ctx *ctx = (struct kit_demo_ctx *)raw_ctx;
    uint32_t items[4];
    uint32_t drained = 0u;
    if (vrunloop_drain_spsc(&ctx->in_chan, items, budget < 4u ? budget : 4u, &drained) != VRUNLOOP_OK) {
        return 0u;
    }
    for (uint32_t i = 0u; i < drained; ++i) {
        ctx->steady_lots += items[i];
        struct kit_fill_req req = { .order_id = i + 1u, .lots = items[i] };
        (void)vbatch_submit_steady(&ctx->batch, req);
        (void)vjournal_append_raw(&ctx->journal, now, VJOURNAL_SRC_SPSC_RECV, 1u, &items[i], sizeof(uint32_t));
    }
    return drained;
}

// `@nolatency` batch handler converts to permissive `vbatch_handler_fn` (`fn_effect(cold, effect_io, effect_blocking)`)
veriObjC(nolatency)
static bool kit_persist_fill_handler(const void *req_raw, void *resp_raw, void *raw_ctx) {
    const struct kit_fill_req *req = (const struct kit_fill_req *)req_raw;
    struct kit_fill_ack *ack = (struct kit_fill_ack *)resp_raw;
    uint32_t *persisted = (uint32_t *)raw_ctx;
    if (persisted) {
        *persisted += req->lots;
    }
    *ack = (struct kit_fill_ack){
        .order_id       = req->order_id,
        .persisted_lots = req->lots
    };
    return true;
}

// `@cold` replay step converts to `rt_journal_replay_step_fn` (`fn_effect(cold, effect_io)`)
veriObjC(cold)
static bool kit_replay_journal_step(const struct veriobjc_journal_record_v1 *rec, void *raw_ctx) {
    uint32_t *replayed_lots = (uint32_t *)raw_ctx;
    if (!rec || !replayed_lots || rec->payload_len != sizeof(uint32_t)) {
        return false;
    }
    uint32_t lots = 0u;
    __builtin_memcpy(&lots, rec->payload, sizeof(uint32_t));
    *replayed_lots += lots;
    return true;
}

veriObjC(nolatency)
static bool kit_execute_steady_turn(
    KitSteadyLoop4 *loop,
    const struct sys0_virtual_clock *vc,
    uint64_t *spin_ticks
) {
    vdeadline dl = vdeadline_after(sys0_virtual_clock_read(vc), (vticks){ .raw = 10ULL });
    if (vtimer_spin_until(dl, 4u, kit_step_spin_ticks, spin_ticks) != VTIMER_OK) {
        return false;
    }
    return vrunloop_step(loop, sys0_virtual_clock_read(vc), NULL) == VRUNLOOP_OK;
}

veriObjC(cold, effect_io, effect_blocking)
int run_fn_effect_kit_callbacks_demo(void) {
    static struct kit_demo_ctx ctx;
    __builtin_memset(&ctx, 0, sizeof(ctx));
    ctx.clock_ticks = 100ULL;

    vspsc_channel_init(&ctx.in_chan);
    (void)vbatch_exchange_init(&ctx.batch);
    vjournal_init(&ctx.journal, (vticks){ .raw = 100ULL });

    struct sys0_virtual_clock vc = {
        .read_fn = kit_read_virtual_ticks,
        .ctx     = &ctx.clock_ticks
    };

    KitSteadyLoop4 loop;
    vrunloop_init(&loop, (vticks){ .raw = 100ULL });
    if (vrunloop_register(&loop, kit_poll_orders, &ctx, 4u, NULL) != VRUNLOOP_OK) {
        return 1;
    }

    (void)vspsc_channel_send(&ctx.in_chan, 15u);
    (void)vspsc_channel_send(&ctx.in_chan, 25u);

    uint64_t spin_counter = 100ULL;
    if (!kit_execute_steady_turn(&loop, &vc, &spin_counter)) {
        return 2;
    }

    uint32_t drained_cold = 0u;
    if (vbatch_cold_drain_batch(
            &ctx.batch, 4u, kit_persist_fill_handler,
            &ctx.cold_persisted_lots, NULL, NULL, &drained_cold) != VBATCH_OK) {
        return 3;
    }

    static uint8_t jnl_bytes[1024] veriObjC(aligned(8));
    size_t jnl_len = 0u;
    if (vjournal_to_bytes(&ctx.journal, jnl_bytes, sizeof(jnl_bytes), &jnl_len) != VJOURNAL_OK) {
        return 4;
    }
    uint8_t expected_vobj[sizeof(struct veriobjc_tape_header) + sizeof(uint32_t)];
    size_t exp_len = veriobjc_to_bytes(
        &ctx.steady_lots, sizeof(uint32_t), 1u, 0x7C10u, expected_vobj, sizeof(expected_vobj));

    uint32_t replayed_lots = 0u;
    struct rt_journal_replay_report rep;
    if (rt_journal_replay_and_verify_vobj(
            jnl_bytes, jnl_len, kit_replay_journal_step, &replayed_lots,
            &replayed_lots, sizeof(uint32_t), 1u, 0x7C10u,
            expected_vobj, exp_len, &rep) != RT_JOURNAL_REPLAY_OK) {
        return 5;
    }

    return (ctx.steady_lots == 40u &&
            ctx.cold_persisted_lots == 40u &&
            drained_cold == 2u &&
            replayed_lots == 40u) ? 0 : 6;
}

#ifdef VERIOBJC_EXAMPLE_MAIN
int main(void) veriObjC(cold, effect_io, effect_blocking) {
    return run_fn_effect_kit_callbacks_demo();
}
#endif
