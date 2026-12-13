// Task 7u.8.3 (LG-013 / VOBJC-MEM-036): Syntactic/CFG Collaborator Wiring Invariant
// Demonstrates zero-ceremony non-null collaborator guarantees across two-phase arena allocation:
//   - @cold initializer proves every non-nullable @private collaborator ivar (`clock_dep`,
//     `book_dep`) is assigned a non-null instance on every `return true` path
//   - Optional collaborator (`AuditTap * _Nullable optional_tap`) explicitly opted out via `_Nullable`
//   - Steady `@nolatency` methods message `self->clock_dep` and `self->book_dep` directly with
//     ZERO defensive `if (!self->...)` runtime NULL guards (`Opaque: 0 (fully-analyzed)`)

#include "rt/dispatch.h"
#include "veriobjc_runtime.h"
#include <stdalign.h>
#include <stdbool.h>
#include <stdint.h>

veriObjC(sealed, final) __attribute__((objc_root_class))
@interface WiringStepClock {
@private
    uint64_t tick;
}
- (void)initAtTick:(uint64_t)t veriObjC(cold);
- (void)advanceBy:(uint64_t)delta veriObjC(nolatency);
- (uint64_t)nowTick veriObjC(pure, nolatency);
@end

@implementation WiringStepClock
- (void)initAtTick:(uint64_t)t veriObjC(cold) {
    self->tick = t;
}
veriObjC(steady_begin);
- (void)advanceBy:(uint64_t)delta veriObjC(nolatency) {
    self->tick += delta;
}
- (uint64_t)nowTick veriObjC(pure, nolatency) {
    return self->tick;
}
veriObjC(steady_end);
@end

veriObjC(sealed, final) __attribute__((objc_root_class))
@interface WiringQuoteBook {
@private
    uint32_t best_bid;
    uint64_t last_update_tick;
}
- (void)initWithBid:(uint32_t)bid tick:(uint64_t)t veriObjC(cold);
- (uint32_t)updateBid:(uint32_t)bid atTick:(uint64_t)t veriObjC(nolatency);
- (uint64_t)lastTick veriObjC(pure, nolatency);
@end

@implementation WiringQuoteBook
- (void)initWithBid:(uint32_t)bid tick:(uint64_t)t veriObjC(cold) {
    self->best_bid = bid;
    self->last_update_tick = t;
}
veriObjC(steady_begin);
- (uint32_t)updateBid:(uint32_t)bid atTick:(uint64_t)t veriObjC(nolatency) {
    self->best_bid = bid;
    self->last_update_tick = t;
    return self->best_bid;
}
- (uint64_t)lastTick veriObjC(pure, nolatency) {
    return self->last_update_tick;
}
veriObjC(steady_end);
@end

veriObjC(sealed, final) __attribute__((objc_root_class))
@interface WiringOptionalTap {
@private
    uint32_t observed_events;
}
- (void)initTap veriObjC(cold);
- (void)recordEvent veriObjC(nolatency);
@end

@implementation WiringOptionalTap
- (void)initTap veriObjC(cold) {
    self->observed_events = 0u;
}
veriObjC(steady_begin);
- (void)recordEvent veriObjC(nolatency) {
    self->observed_events += 1u;
}
veriObjC(steady_end);
@end

veriObjC(sealed, final) __attribute__((objc_root_class))
@interface WiredQuoteCoordinator {
@private
    WiringStepClock              *clock_dep;
    WiringQuoteBook              *book_dep;
    WiringOptionalTap * _Nullable optional_tap;
}
- (bool)initWithClock:(WiringStepClock *)clk
                 book:(WiringQuoteBook *)bk
                  tap:(WiringOptionalTap * _Nullable)tap veriObjC(cold);
- (uint32_t)onQuoteBid:(uint32_t)bid advanceTicks:(uint64_t)dt veriObjC(nolatency);
- (uint64_t)lastRecordedTick veriObjC(pure, nolatency);
@end

@implementation WiredQuoteCoordinator

- (bool)initWithClock:(WiringStepClock *)clk
                 book:(WiringQuoteBook *)bk
                  tap:(WiringOptionalTap * _Nullable)tap veriObjC(cold) {
    if (!clk || !bk) {
        return false;
    }
    self->clock_dep    = clk;
    self->book_dep     = bk;
    self->optional_tap = tap;
    return true;
}

veriObjC(steady_begin);

- (uint32_t)onQuoteBid:(uint32_t)bid advanceTicks:(uint64_t)dt veriObjC(nolatency) {
    // Zero defensive `if (!self->clock_dep || !self->book_dep)` branches!
    [self->clock_dep advanceBy:dt];
    uint32_t updated = [self->book_dep updateBid:bid atTick:[self->clock_dep nowTick]];
    if (self->optional_tap) {
        WiringOptionalTap *tap = self->optional_tap;
        [tap recordEvent];
    }
    return updated;
}

- (uint64_t)lastRecordedTick veriObjC(pure, nolatency) {
    return [self->book_dep lastTick];
}

veriObjC(steady_end);

@end

veriObjC(cold)
static WiredQuoteCoordinator *create_wired_coordinator(struct veriobjc_stack *arena) {
    if (!arena) return (WiredQuoteCoordinator *)0;
    WiringStepClock *clk = veriobjc_alloc_sealed(WiringStepClock, arena);
    WiringQuoteBook *bk = veriobjc_alloc_sealed(WiringQuoteBook, arena);
    WiredQuoteCoordinator *coord = veriobjc_alloc_sealed(WiredQuoteCoordinator, arena);
    if (!clk || !bk || !coord) {
        return (WiredQuoteCoordinator *)0;
    }
    [clk initAtTick:100ULL];
    [bk initWithBid:5000u tick:100ULL];
    if (![coord initWithClock:clk book:bk tap:(WiringOptionalTap *)0]) {
        return (WiredQuoteCoordinator *)0;
    }
    return coord;
}

veriObjC(cold)
int main(void) {
    alignas(64) uint8_t backing[512];
    struct veriobjc_stack arena;
    veriobjc_stack_init(&arena, backing, sizeof(backing));
    VERIOBJC_SCOPED_STACK(&arena);

    WiredQuoteCoordinator *coord = create_wired_coordinator(&arena);
    if (!coord) return 1;

    uint32_t bid = [coord onQuoteBid:5025u advanceTicks:15ULL];
    if (bid != 5025u) return 2;
    if ([coord lastRecordedTick] != 115ULL) return 3;
    return 0;
}
