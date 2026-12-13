#pragma once
#include "veriobjc_runtime.h"
#include <rt/dispatch.h>
#include <vstd/timer.h>

// ---------------------------------------------------------------------------
// <vstd/clock_sealed.h> — Closed-World `@sealed` Clock Hierarchy (Experimental)
// Layer: vstd (depends on: rt, <vstd/timer.h> — no sys0, hw, or host)
//
// Replaces `void *ctx` tick-source function pointers with a closed-world
// `@sealed` `VClock` hierarchy so `-[VClock now]` lowers to static 16-bit
// `type_tag` dispatch (0 indirect function-pointer calls) and participates in
// `VOBJC-MEM-031` / `VOBJC-DYN-019` effect checking.
// ---------------------------------------------------------------------------

#ifdef __OBJC__

__attribute__((objc_root_class))
veriObjC(sealed)
@interface VClock
- (vticks)now veriObjC(nolatency);
@end

@implementation VClock
- (vticks)now veriObjC(nolatency) {
    return (vticks){ .raw = 0ULL };
}
@end

veriObjC(sealed, final)
@interface VVirtualClock : VClock {
@private
    uint64_t current_ticks;
}
- (void)initAtTicks:(uint64_t)initial_raw veriObjC(cold);
- (void)advanceBy:(uint64_t)delta_ticks veriObjC(cold);
- (vticks)now veriObjC(nolatency);
@end

@implementation VVirtualClock
- (void)initAtTicks:(uint64_t)initial_raw veriObjC(cold) {
    self->current_ticks = initial_raw;
}
- (void)advanceBy:(uint64_t)delta_ticks veriObjC(cold) {
    self->current_ticks += delta_ticks;
}
- (vticks)now veriObjC(nolatency) {
    return (vticks){ .raw = self->current_ticks };
}
@end

veriObjC(sealed, final)
@interface VHardwareClock : VClock
- (vticks)now veriObjC(nolatency);
@end

@implementation VHardwareClock
- (vticks)now veriObjC(nolatency) {
#if defined(__x86_64__) || defined(__i386__)
    uint32_t lo = 0u;
    uint32_t hi = 0u;
    __asm__ __volatile__("lfence" ::: "memory");
    __asm__ __volatile__("rdtsc" : "=a"(lo), "=d"(hi));
    return (vticks){ .raw = ((uint64_t)hi << 32u) | (uint64_t)lo };
#elif defined(__aarch64__)
    uint64_t val = 0ULL;
    __sync_synchronize();
    __asm__ __volatile__("mrs %0, cntvct_el0" : "=r"(val));
    return (vticks){ .raw = val };
#else
    return (vticks){ .raw = 0ULL };
#endif
}
@end

veriObjC(sealed, final)
@interface VStepClock : VClock {
@private
    uint64_t current_ticks;
    uint64_t step_ticks;
}
- (void)initAtTicks:(uint64_t)initial_raw veriObjC(cold);
- (void)initAtTicks:(uint64_t)initial_raw stepBy:(uint64_t)step_raw veriObjC(cold);
- (vticks)now veriObjC(nolatency);
@end

@implementation VStepClock
- (void)initAtTicks:(uint64_t)initial_raw veriObjC(cold) {
    self->current_ticks = initial_raw;
    self->step_ticks    = 1ULL;
}
- (void)initAtTicks:(uint64_t)initial_raw stepBy:(uint64_t)step_raw veriObjC(cold) {
    self->current_ticks = initial_raw;
    self->step_ticks    = step_raw;
}
- (vticks)now veriObjC(nolatency) {
    self->current_ticks += self->step_ticks;
    return (vticks){ .raw = self->current_ticks };
}
@end

veriObjC(nolatency)
static inline vtimer_status_t vtimer_spin_until_clock(
    vdeadline dl,
    uint32_t max_polls,
    VClock *clock
) {
    if (!clock || max_polls == 0u) {
        return VTIMER_ERR_INVALID_ARG;
    }
    for (uint32_t i = 0u; i < max_polls; ++i) {
        vticks now = [clock now];
        if (vdeadline_expired(dl, now)) {
            return VTIMER_OK;
        }
    }
    return VTIMER_ERR_SPIN_BUDGET_EXHAUSTED;
}

#endif /* __OBJC__ */
