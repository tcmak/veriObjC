// Negative plugin test (OO Refactoring Plan 2 Step 9 — <vstd/runloop_sealed.h>):
// A sealed pollable subclass whose `-poll:budget:` calls a blocking function (`usleep`)
// is rejected inside its `veriObjC(nolatency)` body (`VOBJC-MEM-015`) and across
// closed-world `vrunloop_sealed_def` base-pointer dispatch (`VOBJC-MEM-031`).

#include <vstd/runloop_sealed.h>

extern int usleep(unsigned int usec);

__attribute__((objc_root_class))
veriObjC(sealed)
@interface BadRlPollable
- (vrunloop_poll_result_t)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency);
@end

@implementation BadRlPollable
- (vrunloop_poll_result_t)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency) {
    (void)now;
    (void)budget;
    return vresult_err(vrunloop_poll_result_t, VRUNLOOP_SEALED_ERR_INVALID_STATE);
}
@end

veriObjC(sealed, final)
@interface BlockingRlPollable : BadRlPollable {
@private
    uint32_t seen;
}
- (vrunloop_poll_result_t)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency);
@end

@implementation BlockingRlPollable
- (vrunloop_poll_result_t)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency) {
    (void)now;
    (void)budget;
    (void)usleep(1u);
    self->seen += 1u;
    return vresult_ok(vrunloop_poll_result_t, 1u);
}
@end

vrunloop_sealed_def(BadSealedRunloop2, BadRlPollable, 2)
