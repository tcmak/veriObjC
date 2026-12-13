// Task 7u.8.1 (LG-015 / VOBJC-DYN-020): Anonymous Class Extensions (@interface Cls ())
// Demonstrates .m-private Objective-C methods replacing self-taking static C helpers:
//   1. Private @cold boot helpers, @nolatency mutators, and @pure @nolatency slot-lookup
//      helpers inside @interface BracketBook () ... @end, invisible outside @implementation
//   2. Full participation in veriObjC(steady_begin)..veriObjC(steady_end), --opaque-report,
//      --effects-report, and receiver-provenance escape tracking
//   3. InternalLinkage (_i_<Cls>__<priv_sel> never exported globally and inlined at -O2)

#include "rt/dispatch.h"
#include "veriobjc_runtime.h"
#include <stdalign.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct veriObjC(flat) bracket_slot {
    uint64_t order_id;
    uint32_t lots;
    uint8_t active;
    uint8_t pad[3];
};

veriObjC(sealed, final) __attribute__((objc_root_class))
@interface BracketOrderBook {
@private
    struct bracket_slot slots[8];
    uint32_t active_orders;
}
- (void)initBook veriObjC(cold);
- (bool)placeOrReplaceOrder:(uint64_t)order_id lots:(uint32_t)lots veriObjC(nolatency);
- (bool)cancelOrder:(uint64_t)order_id veriObjC(nolatency);
- (uint32_t)totalActiveLots veriObjC(pure, nolatency);
@end

@interface BracketOrderBook ()
- (void)wipeSlotsCold veriObjC(cold);
- (struct bracket_slot *)findActiveSlot:(uint64_t)order_id veriObjC(pure, nolatency);
- (struct bracket_slot *)findEmptySlot veriObjC(pure, nolatency);
- (void)deactivateSlot:(struct bracket_slot *)slot veriObjC(nolatency);
@end

@implementation BracketOrderBook

- (void)wipeSlotsCold {
    for (uint32_t i = 0u; i < 8u; ++i) {
        self->slots[i] = (struct bracket_slot){ .order_id = 0ULL, .lots = 0u, .active = 0u };
    }
    self->active_orders = 0u;
}

- (void)initBook veriObjC(cold) {
    [self wipeSlotsCold];
}

veriObjC(steady_begin);

- (struct bracket_slot *)findActiveSlot:(uint64_t)order_id {
    for (uint32_t i = 0u; i < 8u; ++i) {
        if (self->slots[i].active != 0u && self->slots[i].order_id == order_id) {
            return &self->slots[i];
        }
    }
    return (struct bracket_slot *)0;
}

- (struct bracket_slot *)findEmptySlot {
    for (uint32_t i = 0u; i < 8u; ++i) {
        if (self->slots[i].active == 0u) {
            return &self->slots[i];
        }
    }
    return (struct bracket_slot *)0;
}

- (void)deactivateSlot:(struct bracket_slot *)slot {
    if (!slot || slot->active == 0u) {
        return;
    }
    slot->active = 0u;
    slot->lots = 0u;
    if (self->active_orders > 0u) {
        self->active_orders -= 1u;
    }
}

- (bool)placeOrReplaceOrder:(uint64_t)order_id lots:(uint32_t)lots veriObjC(nolatency) {
    if (order_id == 0ULL || lots == 0u) {
        return false;
    }
    struct bracket_slot *existing = [self findActiveSlot:order_id];
    if (existing) {
        existing->lots = lots;
        return true;
    }
    struct bracket_slot *dst = [self findEmptySlot];
    if (!dst) {
        return false;
    }
    *dst = (struct bracket_slot){ .order_id = order_id, .lots = lots, .active = 1u };
    self->active_orders += 1u;
    return true;
}

- (bool)cancelOrder:(uint64_t)order_id veriObjC(nolatency) {
    struct bracket_slot *existing = [self findActiveSlot:order_id];
    if (!existing) {
        return false;
    }
    [self deactivateSlot:existing];
    return true;
}

- (uint32_t)totalActiveLots veriObjC(pure, nolatency) {
    uint32_t sum = 0u;
    for (uint32_t i = 0u; i < 8u; ++i) {
        if (self->slots[i].active != 0u) {
            sum += self->slots[i].lots;
        }
    }
    return sum;
}

veriObjC(steady_end);

@end

veriObjC(cold)
int main(void) {
    alignas(64) uint8_t backing[512];
    struct veriobjc_stack arena;
    veriobjc_stack_init(&arena, backing, sizeof(backing));
    VERIOBJC_SCOPED_STACK(&arena);

    BracketOrderBook *book = veriobjc_alloc_sealed(BracketOrderBook, &arena);
    if (!book) {
        return 1;
    }
    [book initBook];

    if (![book placeOrReplaceOrder:1001ULL lots:20u]) return 2;
    if (![book placeOrReplaceOrder:1002ULL lots:35u]) return 3;
    if (![book placeOrReplaceOrder:1001ULL lots:50u]) return 4;
    if ([book totalActiveLots] != 85u) return 5;

    if (![book cancelOrder:1002ULL]) return 6;
    if ([book cancelOrder:9999ULL]) return 7;
    if ([book totalActiveLots] != 50u) return 8;

    return 0;
}
