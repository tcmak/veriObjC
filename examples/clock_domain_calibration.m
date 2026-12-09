// clock_domain_calibration.m — Task 7a.1 & OO Refactoring Steps 5/10 (<sys0/time.h>, <vstd/clock_sealed.h>)
// Demonstrates typed clock domains (vticks, vns) with @cold boot calibration
// owned inside `@final` `LatencyProbe` (`@private` `sys0_clock_cal`, zero globals)
// and deterministic `VVirtualClock` reads (`0` `void *ctx` tick callbacks).
//
// Build:
//   clang-23 -std=gnu23 -O2 -Werror -fblocks \
//            -Xclang -load -Xclang build/libVeriObjCPlugin.so \
//            -Xclang -add-plugin -Xclang veriobjc-check \
//            -fpass-plugin=build/libVeriObjCPlugin.so \
//            -I./rt/include -I./vstd/include -I./sys0/include \
//            -c examples/clock_domain_calibration.m \
//            -o build/clock_domain_calibration.o

#include "veriobjc_runtime.h"
#include <sys0/time.h>
#include <vstd/clock_sealed.h>

__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface LatencyProbe {
@private
    struct sys0_clock_cal cal;
}
- (bool)initWithFrequencyHz:(uint64_t)freq_hz epoch:(vticks)epoch veriObjC(cold);
- (vns)measureDelta:(vticks)start end:(vticks)end veriObjC(pure, nolatency);
- (vns)measureDeltaRounded:(vticks)start end:(vticks)end veriObjC(pure, nolatency);
- (vticks)nsToTicks:(vns)ns_val veriObjC(pure, nolatency);
@end

@implementation LatencyProbe
- (bool)initWithFrequencyHz:(uint64_t)freq_hz epoch:(vticks)epoch veriObjC(cold) {
    return sys0_clock_cal_init(&self->cal, freq_hz, epoch);
}

- (vns)measureDelta:(vticks)start end:(vticks)end veriObjC(pure, nolatency) {
    vticks delta = vticks_sub(end, start);
    return sys0_ticks_to_ns(&self->cal, delta);
}

- (vns)measureDeltaRounded:(vticks)start end:(vticks)end veriObjC(pure, nolatency) {
    vticks delta = vticks_sub(end, start);
    return sys0_ticks_to_ns_round(&self->cal, delta);
}

- (vticks)nsToTicks:(vns)ns_val veriObjC(pure, nolatency) {
    return sys0_ns_to_ticks(&self->cal, ns_val);
}
@end

veriObjC(nolatency)
static vticks steady_sample_clock(VClock *clock) {
    return clock ? [clock now] : (vticks){ .raw = 0ULL };
}

int run_clock_domain_calibration_demo(void) veriObjC(cold) {
    alignas(64) uint8_t backing[256];
    struct veriobjc_stack arena;
    veriobjc_stack_init(&arena, backing, sizeof(backing));

    VVirtualClock *vclk = veriobjc_alloc_sealed(VVirtualClock, &arena);
    LatencyProbe *probe = veriobjc_alloc_sealed(LatencyProbe, &arena);
    if (!vclk || !probe) {
        return 1;
    }
    [vclk initAtTicks:0ULL];
    if (![probe initWithFrequencyHz:3000000000ULL epoch:steady_sample_clock(vclk)]) {
        return 2;
    }

    [vclk advanceBy:1000ULL];
    vticks start = steady_sample_clock(vclk);

    [vclk advanceBy:300ULL];
    vticks end = steady_sample_clock(vclk);

    vns elapsed = [probe measureDelta:start end:end];
    vns rounded = [probe measureDeltaRounded:start end:end];
    vticks back = [probe nsToTicks:elapsed];
    return (elapsed.raw == 100ULL && rounded.raw == 100ULL && back.raw == 300ULL) ? 0 : 3;
}

#ifdef VERIOBJC_EXAMPLE_MAIN
#include <stdio.h>

int main(void) veriObjC(cold, effect_io) {
    int rc = run_clock_domain_calibration_demo();
    if (rc != 0) {
        return rc;
    }
    printf("Clock domain calibration example passed.\n");
    return 0;
}
#endif
