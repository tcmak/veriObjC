// Banned: calling POSIX usleep() inside a @nolatency deadline wait
// instead of using bounded vtimer_spin_until.
// Expected diagnostic: "Banned blocking I/O in @nolatency context"

#include "veriobjc_runtime.h"

extern int usleep(unsigned int usec);

__attribute__((annotate("objc_nolatency")))
static void bad_blocking_wait(void) {
    // ERROR: blocking POSIX call in @nolatency context
    usleep(1000);
}
