// sealed_pollable_effect_dispatch.m — Task 7f.4 Step 0 Positive Showcase Example
// Demonstrates:
//   1. Closed-world `@sealed` method effect checking across polymorphic base-pointer
//      message sends (`[p pollAtTick:budget:]`) inside `veriObjC(nolatency)`.
//   2. Fail-closed override restatement (`VOBJC-DYN-019`): subclasses explicitly
//      restate `veriObjC(nolatency)` (or covariantly tighten with `veriObjC(pure, nolatency)`).
//   3. Standalone linking without `-lobjc` (`0` `objc_msgSend`, `0` steady survivors).

#include "veriobjc_runtime.h"
#include "rt/dispatch.h"
#include "vstd/span.h"

__attribute__((objc_root_class))
veriObjC(sealed)
@interface DemoPollable {
@public
    uint32_t poll_id;
}
- (uint32_t)pollAtTick:(uint64_t)now budget:(uint32_t)max_work veriObjC(nolatency);
- (void)seedCold:(uint32_t)id_val veriObjC(cold);
@end

@implementation DemoPollable
- (uint32_t)pollAtTick:(uint64_t)now budget:(uint32_t)max_work veriObjC(nolatency) {
    (void)now;
    (void)max_work;
    return 0u;
}
- (void)seedCold:(uint32_t)id_val veriObjC(cold) {
    self->poll_id = id_val;
}
@end

veriObjC(sealed, final)
@interface DemoTimerPollable : DemoPollable {
@public
    uint64_t deadline_tick;
    uint32_t expired_count;
}
- (uint32_t)pollAtTick:(uint64_t)now budget:(uint32_t)max_work veriObjC(nolatency);
@end

@implementation DemoTimerPollable
- (uint32_t)pollAtTick:(uint64_t)now budget:(uint32_t)max_work veriObjC(nolatency) {
    if (max_work == 0u || now < self->deadline_tick) {
        return 0u;
    }
    self->expired_count += 1u;
    self->deadline_tick = now + 25ULL;
    return 1u;
}
@end

veriObjC(sealed, final)
@interface DemoBatchAckPollable : DemoPollable {
@public
    uint32_t queued_acks;
}
- (uint32_t)pollAtTick:(uint64_t)now budget:(uint32_t)max_work veriObjC(nolatency);
@end

@implementation DemoBatchAckPollable
- (uint32_t)pollAtTick:(uint64_t)now budget:(uint32_t)max_work veriObjC(nolatency) {
    (void)now;
    uint32_t n = (self->queued_acks <= max_work) ? self->queued_acks : max_work;
    self->queued_acks -= n;
    return n;
}
@end

vspan_def(DemoPollableSpan, DemoPollable *);

veriObjC(nolatency)
uint32_t run_demo_pollable_step(DemoPollableSpan pollables, uint64_t now_tick) {
    uint32_t work = 0u;
    for (size_t i = 0u; i < pollables.len; ++i) {
        DemoPollable **slot = vspan_at(&pollables, i);
        if (slot && *slot) {
            work += [*slot pollAtTick:now_tick budget:4u];
        }
    }
    return work;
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
    [(DemoPollable *)tmr seedCold:1u];
    [(DemoPollable *)ack seedCold:2u];
    tmr->deadline_tick = 100ULL;
    ack->queued_acks   = 3u;

    DemoPollable *items[2] = { (DemoPollable *)tmr, (DemoPollable *)ack };
    DemoPollableSpan span = vspan_from_array(DemoPollableSpan, items);

    uint32_t w0 = run_demo_pollable_step(span, 90ULL);  // 0 timer + 3 acks = 3
    uint32_t w1 = run_demo_pollable_step(span, 100ULL); // 1 timer + 0 acks = 1
    return (w0 == 3u && w1 == 1u && tmr->expired_count == 1u && ack->queued_acks == 0u) ? 0 : 2;
}

#ifdef VERIOBJC_EXAMPLE_MAIN
veriObjC(cold)
int main(void) {
    return run_sealed_pollable_effect_demo();
}
#endif
