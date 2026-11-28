// Banned (Task 7a.4): calling blocking POSIX read() inside a @nolatency
// runloop step pollable (<vstd/runloop.h>).
//
// 100% valid stock Objective-C that compiles cleanly under plain clang-23 -Werror,
// but VeriObjC rejects it via the shipped Task 2.8.1 effect gate with:
//   "Banned blocking I/O in @nolatency context"

#include "veriobjc_runtime.h"
#include <vstd/runloop.h>

extern long read(int fd, void *buf, size_t count);

__attribute__((annotate("objc_nolatency")))
uint32_t valid_objc_runloop_bad_blocking_pollable(void *ctx, vticks now, uint32_t budget) {
    (void)ctx;
    (void)now;
    (void)budget;
    uint8_t wire_buf[16];
    (void)read(0, wire_buf, sizeof(wire_buf));
    return 1u;
}
