// Negative plugin test (OO Refactoring Plan 2 Step 5 — <vstd/clock_sealed.h>):
// A VClock subclass whose `-now` calls a blocking function (`usleep`) is rejected
// both inside its `veriObjC(nolatency)` override body (`VOBJC-MEM-015`) and across
// closed-world `VClock *` dispatch from `veriObjC(nolatency)` callers (`VOBJC-MEM-031`).

#include <vstd/clock_sealed.h>

extern int usleep(unsigned int usec);

veriObjC(sealed, final)
@interface BlockingSleepClock : VClock {
@private
    uint64_t ticks;
}
- (vticks)now veriObjC(nolatency);
@end

@implementation BlockingSleepClock
- (vticks)now veriObjC(nolatency) {
    (void)usleep(1u);
    return (vticks){ .raw = self->ticks };
}
@end

veriObjC(nolatency)
vtimer_status_t illegal_spin_with_blocking_clock(VClock *clock, vdeadline dl) {
    vticks probe = [clock now];
    if (vdeadline_expired(dl, probe)) {
        return VTIMER_OK;
    }
    return vtimer_spin_until_clock(dl, 4u, clock);
}
