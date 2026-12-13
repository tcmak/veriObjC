// Valid Objective-C Corpus (Task 7u.8.3 / VOBJC-MEM-036 / LG-013):
// Stock Objective-C allows two-phase allocation to leave a @private collaborator ivar
// unassigned on a success return path and permits calling steady methods on an
// uninitialized allocation (risking NULL dereference unless every steady method repeats
// defensive `if (!self->collab)` runtime guards). VeriObjC rejects both under VOBJC-MEM-036.

#include "rt/dispatch.h"
#include "veriobjc_runtime.h"
#include <stdalign.h>
#include <stdbool.h>
#include <stdint.h>

veriObjC(sealed, final) __attribute__((objc_root_class))
@interface CorpusClockDep {
@private
    uint64_t now_tick;
}
- (void)initTick:(uint64_t)t veriObjC(cold);
- (uint64_t)readTick veriObjC(pure, nolatency);
@end

@implementation CorpusClockDep
- (void)initTick:(uint64_t)t veriObjC(cold) {
    self->now_tick = t;
}
- (uint64_t)readTick veriObjC(pure, nolatency) {
    return self->now_tick;
}
@end

veriObjC(sealed, final) __attribute__((objc_root_class))
@interface CorpusUnwiredRunner {
@private
    CorpusClockDep *clock_dep;
}
- (bool)initWithClock:(CorpusClockDep *)clk skipWire:(bool)skip veriObjC(cold);
- (uint64_t)stepNow veriObjC(pure, nolatency);
@end

@implementation CorpusUnwiredRunner
- (bool)initWithClock:(CorpusClockDep *)clk skipWire:(bool)skip veriObjC(cold) {
    if (!clk) return false;
    if (!skip) {
        self->clock_dep = clk;
    }
    return true;
}
- (uint64_t)stepNow veriObjC(pure, nolatency) {
    return self->clock_dep ? [self->clock_dep readTick] : 0ULL;
}
@end

veriObjC(cold)
uint64_t corpus_send_before_wiring(void) {
    alignas(64) uint8_t buf[256];
    struct veriobjc_stack arena;
    veriobjc_stack_init(&arena, buf, sizeof(buf));
    VERIOBJC_SCOPED_STACK(&arena);

    CorpusUnwiredRunner *runner = veriobjc_alloc_sealed(CorpusUnwiredRunner, &arena);
    if (!runner) return 0ULL;
    return [runner stepNow];
}
