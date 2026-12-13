// Positive plugin test (OO Refactoring Plan 2 Step 5 — <vstd/clock_sealed.h>):
// Verifies closed-world `@sealed` `VClock` dispatch (`VVirtualClock`, `VHardwareClock`,
// and a deterministic stepping `VClock` subclass) plus `vtimer_spin_until_clock`
// inside `veriObjC(nolatency)` code with zero `void *ctx` callbacks.

#include <vstd/clock_sealed.h>

veriObjC(nolatency)
vticks steady_read_any_clock(VClock *clock) {
    return clock ? [clock now] : (vticks){ .raw = 0ULL };
}

veriObjC(nolatency)
vtimer_status_t steady_spin_on_clock(VClock *clock, vdeadline dl) {
    return vtimer_spin_until_clock(dl, 16u, clock);
}

int run_valid_sealed_clock_test(void) veriObjC(cold) {
    alignas(64) uint8_t backing[512];
    struct veriobjc_stack arena;
    veriobjc_stack_init(&arena, backing, sizeof(backing));

    VVirtualClock *vclk = veriobjc_alloc_sealed(VVirtualClock, &arena);
    VStepClock *sclk = veriobjc_alloc_sealed(VStepClock, &arena);
    VHardwareClock *hclk = veriobjc_alloc_sealed(VHardwareClock, &arena);
    if (!vclk || !sclk || !hclk) {
        return 1;
    }

    [vclk initAtTicks:100ULL];
    [vclk advanceBy:25ULL];
    [sclk initAtTicks:1000ULL];

    vticks t0 = steady_read_any_clock(vclk);
    if (t0.raw != 125ULL) {
        return 2;
    }
    (void)steady_read_any_clock(hclk);

    vdeadline dl = vdeadline_after((vticks){ .raw = 1000ULL }, (vticks){ .raw = 5ULL });
    return (steady_spin_on_clock(sclk, dl) == VTIMER_OK) ? 0 : 3;
}
