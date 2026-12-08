// Positive plugin test (Task 7f.4 Step 0):
// Closed-world @sealed hierarchy where every subclass override explicitly restates
// `veriObjC(nolatency)` (or covariantly tightens with `veriObjC(pure, nolatency)`),
// `@cold` setup methods carry `veriObjC(cold, effect_io)`, and steady `@nolatency`
// dispatch through base pointers reports 0 surviving effects under `--effects-report`.

#include "veriobjc_runtime.h"
#include "rt/dispatch.h"
#include "vstd/span.h"

veriObjC(effect_io)
static inline void step0_cold_log_seed(uint32_t seed) {
    (void)seed;
}

veriObjC(sealed)
@protocol Step0PollableProtocol
- (uint32_t)pollAtTick:(uint64_t)now budget:(uint32_t)max_work veriObjC(nolatency);
@end

__attribute__((objc_root_class))
veriObjC(sealed)
@interface Step0ValidPollable <Step0PollableProtocol> {
@public
    uint32_t source_id;
}
- (uint32_t)pollAtTick:(uint64_t)now budget:(uint32_t)max_work veriObjC(nolatency);
- (bool)configureCold:(uint32_t)seed veriObjC(cold, effect_io);
@end

@implementation Step0ValidPollable
- (uint32_t)pollAtTick:(uint64_t)now budget:(uint32_t)max_work veriObjC(nolatency) {
    (void)now;
    (void)max_work;
    return 0u;
}
- (bool)configureCold:(uint32_t)seed veriObjC(cold, effect_io) {
    self->source_id = seed;
    step0_cold_log_seed(seed);
    return true;
}
@end

veriObjC(sealed, final)
@interface Step0QuoteTimerPollable : Step0ValidPollable {
@public
    uint64_t next_deadline;
}
- (uint32_t)pollAtTick:(uint64_t)now budget:(uint32_t)max_work veriObjC(nolatency);
- (bool)configureCold:(uint32_t)seed veriObjC(cold, effect_io);
@end

@implementation Step0QuoteTimerPollable
- (uint32_t)pollAtTick:(uint64_t)now budget:(uint32_t)max_work veriObjC(nolatency) {
    if (max_work == 0u || now < self->next_deadline) {
        return 0u;
    }
    self->next_deadline = now + 10ULL;
    return 1u;
}
- (bool)configureCold:(uint32_t)seed veriObjC(cold, effect_io) {
    self->source_id = seed;
    self->next_deadline = (uint64_t)seed * 10ULL;
    step0_cold_log_seed(seed);
    return true;
}
@end

// Covariant tightening: subclass adds `pure` while preserving base `nolatency`
veriObjC(sealed, final)
@interface Step0PureAckPollable : Step0ValidPollable {
@public
    uint32_t pending_acks;
}
- (uint32_t)pollAtTick:(uint64_t)now budget:(uint32_t)max_work veriObjC(pure, nolatency);
@end

@implementation Step0PureAckPollable
- (uint32_t)pollAtTick:(uint64_t)now budget:(uint32_t)max_work veriObjC(pure, nolatency) {
    (void)now;
    return (self->pending_acks < max_work) ? self->pending_acks : max_work;
}
@end

vspan_def(Step0PollableSpan, Step0ValidPollable *);

veriObjC(nolatency)
uint32_t step0_run_steady_poll_slice(Step0PollableSpan slice, uint64_t now) {
    uint32_t total = 0u;
    for (size_t i = 0u; i < slice.len; ++i) {
        Step0ValidPollable **slot = vspan_at(&slice, i);
        if (slot && *slot) {
            total += [*slot pollAtTick:now budget:8u];
        }
    }
    return total;
}
