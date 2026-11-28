// Valid VeriObjC: hierarchical timing wheel with deadlines and bounded spin.
// All operations are pure integer math over vticks strong types — no @cold
// required, no blocking I/O, no dynamic dispatch.

#include "veriobjc_runtime.h"
#include <vstd/timer.h>

// Define a 64-slot × 2-level wheel with 8 max timers
vtimer_wheel_def(AppWheel, 6, 2, 8);

// A virtual tick source (not @cold: pure in-memory operation)
static vticks test_poll_tick(void *ctx) {
    uint64_t *counter = (uint64_t *)ctx;
    (*counter)++;
    return (vticks){ .raw = *counter };
}

// @nolatency: timer wheel operations are pure integer math
__attribute__((annotate("objc_nolatency")))
static void steady_timer_check(AppWheel *wheel) {
    uint32_t expired[8];
    uint32_t count = 0u;

    // Advance to current virtual tick — pure integer, no I/O
    vtimer_wheel_advance(wheel, (vticks){ .raw = 1000ULL },
                         expired, 8u, &count);

    // Schedule a future deadline — pure integer
    vdeadline d = vdeadline_after((vticks){ .raw = 1000ULL },
                                  (vticks){ .raw = 50ULL });
    vtimer_wheel_schedule(wheel, 0u, d);
}

// @nolatency: bounded spin is allowed (no POSIX, no blocking)
__attribute__((annotate("objc_nolatency")))
static vtimer_status_t steady_bounded_wait(vdeadline d) {
    uint64_t counter = 1000ULL;
    return vtimer_spin_until(d, 100u, test_poll_tick, &counter);
}

// Boot-time setup (not @nolatency)
static void boot_setup(AppWheel *wheel) {
    vtimer_wheel_init(wheel, (vticks){ .raw = 0ULL });
}
