// Banned: calling POSIX usleep() inside a @nolatency deadline wait
// instead of using bounded vtimer_spin_until (<vstd/timer.h>).
//
// 100% valid stock Objective-C that compiles cleanly under plain clang-23 -Werror,
// but VeriObjC rejects it with:
//   "Banned blocking I/O in @nolatency context"
//
// Task 7a.3: <vstd/timer.h>

#include "veriobjc_runtime.h"
#include <vstd/timer.h>

extern int usleep(unsigned int usec);

__attribute__((annotate("objc_nolatency")))
void valid_objc_timer_bad_blocking_wait(vdeadline dl) {
    (void)dl;
    usleep(1000u);
}
