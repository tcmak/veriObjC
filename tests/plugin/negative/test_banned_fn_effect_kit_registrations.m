// Task 7c.1 (§1.1 #7 & §1.4, Red -> Green): Kit boundary registration checks.
// Registering non-conforming callbacks into `vrunloop_register`,
// `sys0_virtual_clock`, `vtimer_spin_until`, `rt_journal_replay_and_verify_vobj`
// (rejecting `@blocking` where `fn_effect(cold, effect_io)` forbids blocking),
// or registering an unannotated `@blocking` wait callback into `vbatch_cold_drain_batch`
// must fail at the registration/conversion site with VOBJC-META-015.
#include "veriobjc_runtime.h"
#include <sys0/time.h>
#include <vstd/timer.h>
#include <vstd/runloop.h>
#include <vstd/batch.h>
#include <host/journal_replay.h>

vrunloop_def(NegKitLoop4, 4, 8);
struct veriObjC(flat) neg_kit_req { uint32_t x; };
struct veriObjC(flat) neg_kit_ack { uint32_t y; };
vbatch_exchange_def(NegKitBatch4, struct neg_kit_req, struct neg_kit_ack, 4);

veriObjC(cold, effect_io)
static uint32_t illegal_cold_poll_cb(void *ctx, vticks now, uint32_t budget) {
    (void)ctx; (void)now; (void)budget;
    return 0u;
}

veriObjC(cold, effect_blocking)
static vticks illegal_blocking_tick_cb(void *ctx) {
    (void)ctx;
    return (vticks){ .raw = 0ULL };
}

veriObjC(cold, effect_io, effect_blocking)
static bool illegal_blocking_replay_step(
    const struct veriobjc_journal_record_v1 *rec,
    void *ctx
) {
    (void)rec; (void)ctx;
    return true;
}

veriObjC(effect_shared_retain, cold)
static void illegal_shared_retain_wait_cb(void *wait_ctx) {
    (void)wait_ctx;
}

veriObjC(nolatency)
static bool clean_handler(const void *req, void *resp, void *ctx) {
    (void)req; (void)resp; (void)ctx;
    return true;
}

veriObjC(cold, effect_io, effect_blocking)
void test_kit_registration_rejections(NegKitLoop4 *loop, NegKitBatch4 *ex) {
    (void)vrunloop_register(loop, illegal_cold_poll_cb, NULL, 4u, NULL);

    struct sys0_virtual_clock vc = {
        .read_fn = illegal_blocking_tick_cb,
        .ctx     = NULL
    };
    (void)vc;

    vdeadline dl = { .expiry = { .raw = 10ULL } };
    (void)vtimer_spin_until(dl, 4u, illegal_blocking_tick_cb, NULL);

    (void)rt_journal_replay_and_verify_vobj(
        NULL, 0u, illegal_blocking_replay_step, NULL,
        NULL, 4u, 1u, 0x1111u, NULL, 0u, NULL);

    (void)vbatch_cold_drain_batch(
        ex, 4u, clean_handler, NULL, illegal_shared_retain_wait_cb, NULL, NULL);
}

typedef void (*steady_idle_hook_fn)(void *ctx) veriObjC(fn_effect(nolatency));

veriObjC(effect_blocking)
static void blocking_wait_cb(void *wait_ctx) {
    (void)wait_ctx;
}

veriObjC(nolatency)
void steady_rejects_blocking_wait_callback_registration(vbatch_cold_wait_fn cold_wait_ptr) {
    steady_idle_hook_fn s0 = blocking_wait_cb;
    steady_idle_hook_fn s1 = cold_wait_ptr;
    (void)s0;
    (void)s1;
}
