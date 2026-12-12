// valid_objc_runloop_cold_callback_registration.m — Task 7c.1 (VOBJC-META-015, LG-002 / LG-003)
// Valid stock Objective-C (-Werror clean); rejected by VeriObjCPlugin at the
// registration site because a `veriObjC(cold, effect_io)` pollable callback
// does not satisfy `vrunloop_poll_fn`'s `veriObjC(fn_effect(nolatency))` type.
#include "veriobjc_runtime.h"
#include <vstd/runloop.h>

vrunloop_def(CorpusFnEffectLoop4, 4, 8);

veriObjC(cold, effect_io)
static uint32_t corpus_cold_io_pollable(void *ctx, vticks now, uint32_t budget) {
    (void)ctx;
    (void)now;
    (void)budget;
    return 0u;
}

veriObjC(cold)
vrunloop_status_t corpus_register_cold_pollable_into_steady_runloop(CorpusFnEffectLoop4 *loop) {
    return vrunloop_register(loop, corpus_cold_io_pollable, NULL, 4u, NULL);
}
