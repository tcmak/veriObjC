// Banned (Task 7a.4): calling blocking POSIX read() inside a @nolatency
// runloop step pollable. Rejected by the shipped Task 2.8.1 effect gate.

#include "veriobjc_runtime.h"
#include <vstd/runloop.h>

extern long read(int fd, void *buf, size_t count);

veriObjC(nolatency)
uint32_t bad_runloop_blocking_pollable(void *ctx, vticks now, uint32_t budget) {
    (void)ctx;
    (void)now;
    (void)budget;
    uint8_t scratch[16];
    (void)read(0, scratch, sizeof(scratch));
    return 1u;
}
