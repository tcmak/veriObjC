// Valid stock C/Objective-C: calling POSIX read() inside a hot loop.
// Rejected by VeriObjC: blocking POSIX I/O is banned in @nolatency contexts.
#include "veriobjc_runtime.h"
#include <stddef.h>

extern long read(int fd, void *buf, size_t count);

veriObjC(nolatency)
long valid_objc_blocking_read(int fd, void *buf) {
    return read(fd, buf, 64);
}
