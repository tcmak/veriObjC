// Positive Plugin Test (Task 7u.8.1 / LG-015):
// Closed-world anonymous class extensions (@interface Cls () ... @end) declaring
// .m-private Objective-C methods paired with @implementation Cls in the same FileID:
//   - Private @cold, @nolatency, and @pure @nolatency methods
//   - Private pointer-returning slot helper preserving receiver provenance in CfgDataflowChecks
//   - Steady-region compatibility (veriObjC(steady_begin)..veriObjC(steady_end))
//   - Independent private helper names on sibling @final subclasses of a @sealed base

#include "rt/dispatch.h"
#include "veriobjc_runtime.h"
#include <stddef.h>
#include <stdint.h>

struct veriObjC(flat) priv_ext_slot {
    uint64_t key;
    uint32_t qty;
    uint8_t active;
    uint8_t pad[3];
};

veriObjC(sealed, final) __attribute__((objc_root_class))
@interface PrivSlotTable {
@private
    struct priv_ext_slot slots[4];
    uint32_t active_count;
}
- (void)initCold veriObjC(cold);
- (bool)upsertKey:(uint64_t)key qty:(uint32_t)qty veriObjC(nolatency);
- (uint32_t)totalQty veriObjC(pure, nolatency);
@end

@interface PrivSlotTable ()
- (void)clearAllSlotsCold veriObjC(cold);
- (struct priv_ext_slot *)findActiveSlotForKey:(uint64_t)key veriObjC(pure, nolatency);
- (struct priv_ext_slot *)findFreeSlot veriObjC(pure, nolatency);
@end

@implementation PrivSlotTable

- (void)clearAllSlotsCold {
    for (uint32_t i = 0u; i < 4u; ++i) {
        self->slots[i] = (struct priv_ext_slot){ .key = 0ULL, .qty = 0u, .active = 0u };
    }
    self->active_count = 0u;
}

- (void)initCold veriObjC(cold) {
    [self clearAllSlotsCold];
}

veriObjC(steady_begin);

- (struct priv_ext_slot *)findActiveSlotForKey:(uint64_t)key {
    for (uint32_t i = 0u; i < 4u; ++i) {
        if (self->slots[i].active != 0u && self->slots[i].key == key) {
            return &self->slots[i];
        }
    }
    return (struct priv_ext_slot *)0;
}

- (struct priv_ext_slot *)findFreeSlot {
    for (uint32_t i = 0u; i < 4u; ++i) {
        if (self->slots[i].active == 0u) {
            return &self->slots[i];
        }
    }
    return (struct priv_ext_slot *)0;
}

- (bool)upsertKey:(uint64_t)key qty:(uint32_t)qty veriObjC(nolatency) {
    struct priv_ext_slot *existing = [self findActiveSlotForKey:key];
    if (existing) {
        existing->qty = qty;
        return true;
    }
    struct priv_ext_slot *free_slot = [self findFreeSlot];
    if (!free_slot) {
        return false;
    }
    *free_slot = (struct priv_ext_slot){ .key = key, .qty = qty, .active = 1u };
    self->active_count += 1u;
    return true;
}

- (uint32_t)totalQty veriObjC(pure, nolatency) {
    uint32_t sum = 0u;
    for (uint32_t i = 0u; i < 4u; ++i) {
        if (self->slots[i].active != 0u) {
            sum += self->slots[i].qty;
        }
    }
    return sum;
}

veriObjC(steady_end);

@end

// Two sibling @final subclasses of a @sealed base independently defining their own
// private helper method with the exact same selector name (-normalizeTick:).
veriObjC(sealed) __attribute__((objc_root_class))
@interface PrivExtFilterBase {
@protected
    uint32_t weight;
}
- (uint32_t)filterTick:(uint32_t)raw veriObjC(pure, nolatency);
@end

veriObjC(sealed, final)
@interface PrivExtClampFilter : PrivExtFilterBase {
@private
    uint32_t ceiling;
}
- (void)initClamp:(uint32_t)w ceiling:(uint32_t)c veriObjC(cold);
- (uint32_t)filterTick:(uint32_t)raw veriObjC(pure, nolatency);
@end

veriObjC(sealed, final)
@interface PrivExtFloorFilter : PrivExtFilterBase {
@private
    uint32_t floor_val;
}
- (void)initFloor:(uint32_t)w floorVal:(uint32_t)f veriObjC(cold);
- (uint32_t)filterTick:(uint32_t)raw veriObjC(pure, nolatency);
@end

@implementation PrivExtFilterBase
- (uint32_t)filterTick:(uint32_t)raw veriObjC(pure, nolatency) {
    return raw + self->weight;
}
@end

@interface PrivExtClampFilter ()
- (uint32_t)normalizeTick:(uint32_t)raw veriObjC(pure, nolatency);
@end

@implementation PrivExtClampFilter
- (void)initClamp:(uint32_t)w ceiling:(uint32_t)c veriObjC(cold) {
    self->weight = w;
    self->ceiling = c;
}
- (uint32_t)normalizeTick:(uint32_t)raw {
    return (raw > self->ceiling) ? self->ceiling : raw;
}
- (uint32_t)filterTick:(uint32_t)raw veriObjC(pure, nolatency) {
    return [self normalizeTick:raw] + self->weight;
}
@end

@interface PrivExtFloorFilter ()
- (uint32_t)normalizeTick:(uint32_t)raw veriObjC(pure, nolatency);
@end

@implementation PrivExtFloorFilter
- (void)initFloor:(uint32_t)w floorVal:(uint32_t)f veriObjC(cold) {
    self->weight = w;
    self->floor_val = f;
}
- (uint32_t)normalizeTick:(uint32_t)raw {
    return (raw < self->floor_val) ? self->floor_val : raw;
}
- (uint32_t)filterTick:(uint32_t)raw veriObjC(pure, nolatency) {
    return [self normalizeTick:raw] + self->weight;
}
@end

veriObjC(cold)
uint32_t run_valid_priv_ext_probe(void) {
    alignas(64) uint8_t buf[512];
    struct veriobjc_stack arena;
    veriobjc_stack_init(&arena, buf, sizeof(buf));
    VERIOBJC_SCOPED_STACK(&arena);

    PrivSlotTable *tbl = veriobjc_alloc_sealed(PrivSlotTable, &arena);
    PrivExtClampFilter *cf = veriobjc_alloc_sealed(PrivExtClampFilter, &arena);
    PrivExtFloorFilter *ff = veriobjc_alloc_sealed(PrivExtFloorFilter, &arena);
    if (!tbl || !cf || !ff) return 0u;

    [tbl initCold];
    [cf initClamp:2u ceiling:50u];
    [ff initFloor:3u floorVal:20u];

    if (![tbl upsertKey:101ULL qty:15u]) return 0u;
    if (![tbl upsertKey:102ULL qty:25u]) return 0u;
    if (![tbl upsertKey:101ULL qty:30u]) return 0u;

    PrivExtFilterBase *f0 = cf;
    PrivExtFilterBase *f1 = ff;
    return [tbl totalQty] + [f0 filterTick:80u] + [f1 filterTick:10u];
}
