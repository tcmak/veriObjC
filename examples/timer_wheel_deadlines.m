// timer_wheel_deadlines.m — Task 7a.3 & OO Refactoring Step 5 (<vstd/timer.h>, <vstd/clock_sealed.h>)
// Demonstrates constant-bounds hierarchical timing wheel scheduling over vticks
// strong types with fail-closed diagnostics, @nolatency steady-state paths, and
// closed-world @sealed VClock spin polling (zero `void *ctx` tick callbacks).
//
// Build:
//   clang-23 -std=gnu23 -O2 -Werror -fblocks \
//            -Xclang -load -Xclang build/libVeriObjCPlugin.so \
//            -Xclang -add-plugin -Xclang veriobjc-check \
//            -fpass-plugin=build/libVeriObjCPlugin.so \
//            -I./rt/include -I./vstd/include \
//            -c examples/timer_wheel_deadlines.m \
//            -o build/timer_wheel_deadlines.o

#include "veriobjc_runtime.h"
#include <vstd/timer.h>
#include <vstd/clock_sealed.h>

// Define a 64-slot × 2-level wheel with 8 max timers (horizon = 4096 ticks)
vtimer_wheel_def(AppWheel, 6, 2, 8);

// Deterministic stepping VClock subclass advancing 1 tick per poll (zero `void *ctx`)
veriObjC(sealed, final)
@interface PollStepClock : VClock {
@private
    uint64_t counter;
}
- (void)initAtTicks:(uint64_t)initial_raw veriObjC(cold);
- (vticks)now veriObjC(nolatency);
@end

@implementation PollStepClock
- (void)initAtTicks:(uint64_t)initial_raw veriObjC(cold) {
    self->counter = initial_raw;
}
- (vticks)now veriObjC(nolatency) {
    self->counter += 1ULL;
    return (vticks){ .raw = self->counter };
}
@end

// @nolatency: timer wheel advance + schedule are pure integer bit-shift/mask ops
veriObjC(nolatency)
static vtimer_status_t steady_timer_step(AppWheel *wheel, vticks now, uint32_t *out_fired) {
    uint32_t expired[8];
    uint32_t count = 0u;

    vtimer_status_t rc = vtimer_wheel_advance(wheel, now, expired, 8u, &count);
    if (rc != VTIMER_OK && rc != VTIMER_OK_PARTIAL) {
        return rc;
    }
    *out_fired = count;

    vdeadline next_dl = vdeadline_after(now, (vticks){ .raw = 50ULL });
    return vtimer_wheel_schedule(wheel, 0u, next_dl);
}

// @nolatency: bounded spin wait over @sealed VClock (zero OS calls, zero `void *ctx`)
veriObjC(nolatency)
static vtimer_status_t steady_bounded_wait(vdeadline dl, VClock *clock) {
    return vtimer_spin_until_clock(dl, 100u, clock);
}

vtimer_status_t run_timer_wheel_demo(void) veriObjC(cold) {
    alignas(64) uint8_t backing[256];
    struct veriobjc_stack arena;
    veriobjc_stack_init(&arena, backing, sizeof(backing));

    PollStepClock *poll_clock = veriobjc_alloc_sealed(PollStepClock, &arena);
    if (!poll_clock) {
        return VTIMER_ERR_INVALID_ARG;
    }
    [poll_clock initAtTicks:1000ULL];

    AppWheel wheel;
    vtimer_wheel_init(&wheel, (vticks){ .raw = 0ULL });

    // Schedule two timers: slot 1 at tick 100 (Level 1) and slot 2 at tick 200
    vdeadline d1 = vdeadline_after((vticks){ .raw = 0ULL }, (vticks){ .raw = 100ULL });
    vdeadline d2 = vdeadline_after((vticks){ .raw = 0ULL }, (vticks){ .raw = 200ULL });
    if (vtimer_wheel_schedule(&wheel, 1u, d1) != VTIMER_OK) {
        return VTIMER_ERR_INVALID_ARG;
    }
    if (vtimer_wheel_schedule(&wheel, 2u, d2) != VTIMER_OK) {
        return VTIMER_ERR_INVALID_ARG;
    }

    // Cancel slot 1 before expiry
    if (vtimer_wheel_cancel(&wheel, 1u) != VTIMER_OK) {
        return VTIMER_ERR_INVALID_ARG;
    }

    // Horizon overflow check: 10000 >= 4096 fails closed
    vdeadline far = vdeadline_after((vticks){ .raw = 0ULL }, (vticks){ .raw = 10000ULL });
    if (vtimer_wheel_schedule(&wheel, 3u, far) != VTIMER_ERR_HORIZON_OVERFLOW) {
        return VTIMER_ERR_INVALID_ARG;
    }

    // Run steady-state advance to tick 250 (fires slot 2, schedules slot 0 at 300)
    uint32_t fired = 0u;
    vtimer_status_t rc = steady_timer_step(&wheel, (vticks){ .raw = 250ULL }, &fired);
    if (rc != VTIMER_OK || fired != 1u) {
        return VTIMER_ERR_INVALID_ARG;
    }

    // Bounded spin wait until virtual tick 1005
    vdeadline spin_dl = vdeadline_after((vticks){ .raw = 1000ULL }, (vticks){ .raw = 5ULL });
    return steady_bounded_wait(spin_dl, poll_clock);
}

#ifdef VERIOBJC_EXAMPLE_MAIN
int main(void) veriObjC(cold) {
    return (run_timer_wheel_demo() == VTIMER_OK) ? 0 : 1;
}
#endif
