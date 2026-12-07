// canonical_veriobjc_annotations.m — Task 7f.3 Canonical `veriObjC(...)` Surface Demonstration
// Demonstrates:
//   1. Single canonical `veriObjC(...)` spelling across functions, structs, parameters,
//      @sealed/@final classes, trailing ObjC methods, nested Z3 @pre/@post contracts,
//      and 7c.1 `fn_effect(...)` function-pointer types.
//   2. Declaration keywords (`vconstexpr`, `vtrait`) routing through `veriObjC(...)`
//      while enforcing header-safe `static inline` linkage.

#include "veriobjc_runtime.h"
#include "rt/dispatch.h"
#include "vstd/contracts.h"

// 1. Flat & cache-line-aligned value types
struct veriObjC(flat) CanonicalTickFrame {
    uint64_t seq;
    uint32_t price_ticks;
    uint32_t lots;
};

struct veriObjC(flat, aligned(64)) CanonicalCacheSlot {
    uint64_t value;
    uint8_t  pad[56];
};

// 2. Declaration keywords (`vconstexpr`, `vtrait`) routing through `veriObjC(...)`
vconstexpr uint32_t canonical_lot_shift(uint32_t tier) {
    return (tier == 1u) ? 2u : 0u;
}

vtrait uint32_t canonical_fee_bps(uint32_t venue_kind) {
    return (venue_kind == 1u) ? 5u : 10u;
}

// 3. 7c.1 Function-pointer type carrying effect annotation via unified `veriObjC(fn_effect(...))`
typedef uint32_t (*canonical_transform_fn)(uint32_t x) veriObjC(fn_effect(pure, nolatency));

// 4. Nested string contracts (`pre("...")`, `post("...")`) inside `veriObjC(...)`
veriObjC(export, pure, pre("px >= 100 && px <= 50000"), post("result >= 105 && result <= 50010"))
uint32_t canonical_apply_venue_spread(uint32_t px) {
    if (!vcontract_in_range_i64((int64_t)px, 100, 50000)) {
        return 105u;
    }
    return px + canonical_fee_bps(1u);
}

// 5. @sealed / @final ObjC hierarchy using trailing method placement in @interface & @implementation
__attribute__((objc_root_class))
veriObjC(sealed)
@interface CanonicalStageNode {
@public
    uint32_t base_offset;
}
- (uint32_t)transformTick:(uint32_t)px veriObjC(nolatency);
- (bool)configureCold:(uint32_t)offset veriObjC(cold, effect_io);
@end

@implementation CanonicalStageNode
- (uint32_t)transformTick:(uint32_t)px veriObjC(nolatency) {
    return px + self->base_offset;
}
- (bool)configureCold:(uint32_t)offset veriObjC(cold, effect_io) {
    self->base_offset = offset;
    return true;
}
@end

veriObjC(sealed, final)
@interface CanonicalShiftedStage : CanonicalStageNode {
@public
    uint32_t tier;
}
- (uint32_t)transformTick:(uint32_t)px veriObjC(nolatency);
@end

@implementation CanonicalShiftedStage
- (uint32_t)transformTick:(uint32_t)px veriObjC(nolatency) {
    return (px << canonical_lot_shift(self->tier)) + self->base_offset;
}
@end

// 6. Quarantined @cold entrypoint driving arena allocation + steady dispatch
veriObjC(cold, effect_io, effect_blocking)
int run_canonical_annotations_demo(void) {
    static uint8_t arena_buf[512] veriObjC(aligned(64));
    struct veriobjc_stack arena;
    veriobjc_stack_init(&arena, arena_buf, sizeof(arena_buf));

    VERIOBJC_SCOPED_STACK(&arena);
    CanonicalShiftedStage *stage = veriobjc_alloc_sealed(CanonicalShiftedStage, &arena);
    if (!stage) {
        return 1;
    }
    stage->tier = 1u;
    if (![(CanonicalStageNode *)stage configureCold:3u]) {
        return 2;
    }

    CanonicalStageNode *poly = (CanonicalStageNode *)stage;
    uint32_t spread_px = canonical_apply_venue_spread(200u); // 205
    uint32_t out_px = [poly transformTick:spread_px];        // (205 << 2) + 3 = 823
    return (out_px == 823u) ? 0 : 3;
}
