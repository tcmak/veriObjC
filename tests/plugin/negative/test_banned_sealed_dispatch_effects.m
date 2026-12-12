// Negative plugin test (Task 7f.4 Step 0 — VOBJC-MEM-031 & ObjC method effect gate):
// Verify effect checks follow closed-world @sealed message dispatch and audit
// Objective-C @implementation method bodies independently of declaration order.

#include "veriobjc_runtime.h"

extern long read(int fd, void *buf, size_t count);
extern int usleep(unsigned int usec);

veriObjC(cold)
static void cold_boot_audit_trace(uint32_t code) {
    (void)code;
}

veriObjC(effect_fence)
static void fence_mmio_doorbell(uint32_t *slot, uint32_t val) {
    if (slot) {
        *slot = val;
    }
}

__attribute__((objc_root_class))
veriObjC(sealed)
@interface Step0Pollable {
@public
    uint32_t poll_id;
}
- (uint32_t)poll;
- (void)onEvent;
- (uint32_t)sampleMetric;
- (uint32_t)directHotPoll veriObjC(nolatency);
@end

@implementation Step0Pollable
- (uint32_t)poll {
    return self->poll_id;
}
- (void)onEvent {}
- (uint32_t)sampleMetric {
    return self->poll_id;
}
- (uint32_t)directHotPoll veriObjC(nolatency) {
    // Shape D: direct @blocking call inside a veriObjC(nolatency) method body
    (void)usleep(5u);
    return 0u;
}
@end

// Shape A caller placed BEFORE subclasses to prove closed-world order-independence:
// @nolatency function sends [p poll] through base pointer Step0Pollable *
veriObjC(nolatency)
uint32_t run_steady_base_poll(Step0Pollable *p) {
    if (!p) {
        return 0u;
    }
    return [p poll];
}

// Shape B caller: non-@cold function sends [p onEvent] where a subclass calls @cold
void run_default_event_dispatch(Step0Pollable *p) {
    if (p) {
        [p onEvent];
    }
}

// Shape C caller: @pure function sends [p sampleMetric] where a subclass emits @fence
veriObjC(pure)
uint32_t run_pure_metric_fold(Step0Pollable *p) {
    if (!p) {
        return 0u;
    }
    return [p sampleMetric];
}

veriObjC(sealed, final)
@interface CleanTimerPollable : Step0Pollable
- (uint32_t)poll;
@end

@implementation CleanTimerPollable
- (uint32_t)poll {
    return self->poll_id + 1u;
}
@end

veriObjC(sealed, final)
@interface BlockingSocketPollable : Step0Pollable {
@public
    int fd;
    void *rx_buf;
}
- (uint32_t)poll;
@end

@implementation BlockingSocketPollable
- (uint32_t)poll {
    long n = read(self->fd, self->rx_buf, 4u);
    return (n > 0) ? (uint32_t)n : 0u;
}
@end

veriObjC(sealed, final)
@interface ColdDiagPollable : Step0Pollable
- (void)onEvent;
@end

@implementation ColdDiagPollable
- (void)onEvent {
    cold_boot_audit_trace(self->poll_id);
}
@end

veriObjC(sealed, final)
@interface FenceMetricPollable : Step0Pollable {
@public
    uint32_t doorbell;
}
- (uint32_t)sampleMetric;
@end

@implementation FenceMetricPollable
- (uint32_t)sampleMetric {
    fence_mmio_doorbell(&self->doorbell, 1u);
    return self->doorbell;
}
@end

typedef uint32_t (*step0_unqual_poll_cb_t)(uint32_t x);
typedef uint32_t (*step0_nonsteady_io_cb_t)(uint32_t x) veriObjC(fn_effect(effect_io));

veriObjC(sealed, final)
@interface UnqualCallbackPollable : Step0Pollable {
@public
    step0_unqual_poll_cb_t raw_cb;
    step0_nonsteady_io_cb_t io_only_cb;
}
- (uint32_t)poll;
@end

@implementation UnqualCallbackPollable
- (uint32_t)poll {
    uint32_t a = self->raw_cb ? self->raw_cb(self->poll_id) : 0u;
    uint32_t b = self->io_only_cb ? self->io_only_cb(self->poll_id) : 0u;
    return a + b;
}
@end
