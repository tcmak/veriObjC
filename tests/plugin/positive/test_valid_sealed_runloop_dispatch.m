// Positive plugin test (OO Refactoring Plan 2 Step 9 — <vstd/runloop_sealed.h>):
// Verifies `vrunloop_sealed_def(Name, BaseClass, N)` dispatches closed-world
// `@sealed` pollables in `veriObjC(nolatency)` with zero `void *ctx` callbacks.

#include <vstd/runloop_sealed.h>

__attribute__((objc_root_class))
veriObjC(sealed)
@interface ValidRlPollable
- (vrunloop_poll_result_t)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency);
@end

@implementation ValidRlPollable
- (vrunloop_poll_result_t)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency) {
    (void)now;
    (void)budget;
    return vresult_err(vrunloop_poll_result_t, VRUNLOOP_SEALED_ERR_INVALID_STATE);
}
@end

veriObjC(sealed, final)
@interface CounterRlPollable : ValidRlPollable {
@private
    uint32_t pending;
}
- (void)initWithPending:(uint32_t)n veriObjC(cold);
- (vrunloop_poll_result_t)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency);
@end

@implementation CounterRlPollable
- (void)initWithPending:(uint32_t)n veriObjC(cold) {
    self->pending = n;
}
- (vrunloop_poll_result_t)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency) {
    (void)now;
    uint32_t take = (self->pending <= budget) ? self->pending : budget;
    self->pending -= take;
    return vresult_ok(vrunloop_poll_result_t, take);
}
@end

vrunloop_sealed_def(ValidSealedRunloop2, ValidRlPollable, 2)

veriObjC(nolatency)
vrunloop_sealed_step_result_t steady_step_sealed_runloop(
    ValidSealedRunloop2 *loop,
    vticks now,
    struct vrunloop_step_result *out_trace
) {
    return [loop stepAt:now trace:out_trace];
}
