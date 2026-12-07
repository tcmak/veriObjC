// Banned: calling POSIX usleep() inside a @nolatency deadline wait
// instead of using bounded vtimer_spin_until.
// Expected diagnostic: "Banned blocking I/O in @nolatency context"

#include "veriobjc_runtime.h"
#include <vstd/timer.h>

extern int usleep(unsigned int usec);

veriObjC(nolatency)
void bad_blocking_wait(vdeadline dl) {
    (void)dl;
    // ERROR: blocking POSIX call in @nolatency context
    usleep(1000);
}
