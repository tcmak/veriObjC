// Valid stock Objective-C (Task 7f.4 Step 0 — VOBJC-MEM-031 Dual-Direction Ban Corpus):
// Sealed base `CorpusPollable` defines `-poll`; subclass `CorpusBlockingPollable`
// calls blocking POSIX `read()`, and a `veriObjC(nolatency)` function dispatches
// `[p poll]` through a base-typed `CorpusPollable *` pointer.

#include "veriobjc_runtime.h"

extern long read(int fd, void *buf, size_t count);

__attribute__((objc_root_class))
veriObjC(sealed)
@interface CorpusPollable {
@public
    uint32_t slot_id;
}
- (uint32_t)poll;
@end

@implementation CorpusPollable
- (uint32_t)poll {
    return self->slot_id;
}
@end

veriObjC(sealed, final)
@interface CorpusCleanPollable : CorpusPollable
- (uint32_t)poll;
@end

@implementation CorpusCleanPollable
- (uint32_t)poll {
    return self->slot_id + 1u;
}
@end

veriObjC(sealed, final)
@interface CorpusBlockingPollable : CorpusPollable {
@public
    int sock_fd;
    void *rx_buf;
}
- (uint32_t)poll;
@end

@implementation CorpusBlockingPollable
- (uint32_t)poll {
    long got = read(self->sock_fd, self->rx_buf, 4u);
    return (got > 0) ? (uint32_t)got : 0u;
}
@end

veriObjC(nolatency)
uint32_t corpus_steady_dispatch_poll(CorpusPollable *p) {
    if (!p) {
        return 0u;
    }
    return [p poll];
}
