// sealed_pollable_effect_dispatch.m — Task 7f.4 Step 0 Positive Showcase Example
// Demonstrates:
//   1. Closed-world `@sealed` method effect checking across polymorphic base-pointer
//      message sends (`[*slot pollAtTick:budget:]`) inside `veriObjC(nolatency)`.
//   2. Fail-closed override restatement (`VOBJC-DYN-019`), `@private` ivar encapsulation,
//      and a fail-closed base `-pollAtTick:budget:` returning `vresult`.
//   3. Standalone linking without `-lobjc` (`0` `objc_msgSend`, `0` steady survivors).

#include "veriobjc_runtime.h"
#include "rt/dispatch.h"
#include "vstd/result.h"
#include "vstd/span.h"

#define DEMO_POLL_ERR_UNOVERRIDDEN 1u
#define DEMO_POLL_STEP_BUDGET      4u
#define DEMO_TIMER_INTERVAL_TICKS  25ULL

vresult_def(DemoPollResult, uint32_t, uint32_t);

__attribute__((objc_root_class))
veriObjC(sealed)
@interface DemoPollable
- (DemoPollResult)pollAtTick:(uint64_t)now budget:(uint32_t)max_work veriObjC(nolatency);
@end

@implementation DemoPollable
- (DemoPollResult)pollAtTick:(uint64_t)now budget:(uint32_t)max_work veriObjC(nolatency) {
    (void)now;
    (void)max_work;
    return vresult_err(DemoPollResult, DEMO_POLL_ERR_UNOVERRIDDEN);
}
@end

veriObjC(sealed, final)
@interface DemoTimerPollable : DemoPollable {
@private
    uint64_t deadline_tick;
    uint32_t expired_count;
}
- (void)initWithDeadlineTick:(uint64_t)initial_deadline veriObjC(cold);
- (uint32_t)expiredCount veriObjC(pure, nolatency);
- (DemoPollResult)pollAtTick:(uint64_t)now budget:(uint32_t)max_work veriObjC(nolatency);
@end

@implementation DemoTimerPollable
- (void)initWithDeadlineTick:(uint64_t)initial_deadline veriObjC(cold) {
    self->deadline_tick = initial_deadline;
    self->expired_count = 0u;
}
- (uint32_t)expiredCount veriObjC(pure, nolatency) {
    return self->expired_count;
}
- (DemoPollResult)pollAtTick:(uint64_t)now budget:(uint32_t)max_work veriObjC(nolatency) {
    if (max_work == 0u || now < self->deadline_tick) {
        return vresult_ok(DemoPollResult, 0u);
    }
    self->expired_count += 1u;
    self->deadline_tick = now + DEMO_TIMER_INTERVAL_TICKS;
    return vresult_ok(DemoPollResult, 1u);
}
@end

veriObjC(sealed, final)
@interface DemoBatchAckPollable : DemoPollable {
@private
    uint32_t queued_acks;
}
- (void)initWithQueuedAcks:(uint32_t)initial_acks veriObjC(cold);
- (uint32_t)remainingAcks veriObjC(pure, nolatency);
- (DemoPollResult)pollAtTick:(uint64_t)now budget:(uint32_t)max_work veriObjC(nolatency);
@end

@implementation DemoBatchAckPollable
- (void)initWithQueuedAcks:(uint32_t)initial_acks veriObjC(cold) {
    self->queued_acks = initial_acks;
}
- (uint32_t)remainingAcks veriObjC(pure, nolatency) {
    return self->queued_acks;
}
- (DemoPollResult)pollAtTick:(uint64_t)now budget:(uint32_t)max_work veriObjC(nolatency) {
    (void)now;
    uint32_t n = (self->queued_acks <= max_work) ? self->queued_acks : max_work;
    self->queued_acks -= n;
    return vresult_ok(DemoPollResult, n);
}
@end

vspan_def(DemoPollableSpan, DemoPollable *);

veriObjC(nolatency)
DemoPollResult run_demo_pollable_step(DemoPollableSpan pollables, uint64_t now_tick) {
    uint32_t work = 0u;
    for (size_t i = 0u; i < pollables.len; ++i) {
        DemoPollable **slot = vspan_at(&pollables, i);
        if (slot && *slot) {
            DemoPollResult res = [*slot pollAtTick:now_tick budget:DEMO_POLL_STEP_BUDGET];
            if (vresult_is_ok(res)) {
                work += vresult_unwrap_checked(res);
            } else {
                return vresult_err(DemoPollResult, res.err);
            }
        }
    }
    return vresult_ok(DemoPollResult, work);
}

veriObjC(cold)
int run_sealed_pollable_effect_demo(void) {
    static uint8_t arena_mem[512] veriObjC(aligned(64));
    struct veriobjc_stack arena;
    veriobjc_stack_init(&arena, arena_mem, sizeof(arena_mem));

    VERIOBJC_SCOPED_STACK(&arena);
    DemoTimerPollable    *tmr = veriobjc_alloc_sealed(DemoTimerPollable, &arena);
    DemoBatchAckPollable *ack = veriobjc_alloc_sealed(DemoBatchAckPollable, &arena);
    if (!tmr || !ack) {
        return 1;
    }
    [tmr initWithDeadlineTick:100ULL];
    [ack initWithQueuedAcks:3u];

    DemoPollable *items[2] = { (DemoPollable *)tmr, (DemoPollable *)ack };
    DemoPollableSpan span = vspan_from_array(DemoPollableSpan, items);

    DemoPollResult r0 = run_demo_pollable_step(span, 90ULL);
    if (vresult_is_ok(r0)) {
        uint32_t w0 = vresult_unwrap_checked(r0);
        DemoPollResult r1 = run_demo_pollable_step(span, 100ULL);
        if (vresult_is_ok(r1)) {
            uint32_t w1 = vresult_unwrap_checked(r1);
            return (w0 == 3u && w1 == 1u &&
                    [tmr expiredCount] == 1u && [ack remainingAcks] == 0u) ? 0 : 2;
        }
    }
    return 2;
}

#ifdef VERIOBJC_EXAMPLE_MAIN
veriObjC(cold)
int main(void) {
    return run_sealed_pollable_effect_demo();
}
#endif
