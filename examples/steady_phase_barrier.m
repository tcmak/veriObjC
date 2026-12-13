// steady_phase_barrier.m — Task 7c.2 (`veriObjC(steady_begin)` / `veriObjC(steady_end)`
//                          & `objc_opaque_cap` Static Capability Seal)
//
// Demonstrates the compile-time boot -> steady phase barrier (`VOBJC-MEM-032`,
// `VOBJC-MEM-033`, closing `LG-001` static half and `LG-004`):
//   1. `@cold @io` boot reserves `vcore_set`, `varena_cap`, and `vmap_cap` via
//      `<sys0/mem.h>` / `<sys0/mmu.h>` (forged `{0}` / `{}` literals fail at
//      compile time with `VOBJC-MEM-032`).
//   2. Inside `veriObjC(steady_begin); ... veriObjC(steady_end);`, every
//      function and `@implementation` method is steady-safe by construction:
//      no `@cold`/`@io`/`@blocking`/`@alloc` declarations or transitive calls,
//      and no mutable non-capability globals — while deeply-`const` `.rodata`
//      tables and capability values compose at zero runtime cost.

#include "veriobjc_runtime.h"
#include <rt/dispatch.h>
#include <sys0/mem.h>
#include <sys0/mmu.h>

static vcore_set g_steady_cores;

__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface SteadyTickScorer {
@private
    varena_cap scratch_cap;
    uint32_t   lot_unit;
}
- (bool)bootWithArena:(varena_cap)cap lotUnit:(uint32_t)unit veriObjC(cold);
- (uint32_t)scorePrice:(uint32_t)px qty:(uint32_t)lots veriObjC(nolatency);
@end

@implementation SteadyTickScorer

- (bool)bootWithArena:(varena_cap)cap lotUnit:(uint32_t)unit veriObjC(cold) {
    if (!sys0_arena_cap_is_valid(cap) || unit == 0u) {
        return false;
    }
    self->scratch_cap = cap;
    self->lot_unit    = unit;
    return true;
}

veriObjC(steady_begin);

- (uint32_t)scorePrice:(uint32_t)px qty:(uint32_t)lots veriObjC(nolatency) {
    static const uint32_t kTierRebate[4] = { 0u, 2u, 5u, 9u };
    struct veriobjc_stack scratch;
    if (!sys0_core_set_contains(g_steady_cores, 0u) ||
        !sys0_arena_cap_bind_stack(self->scratch_cap, &scratch)) {
        return 0u;
    }
    VERIOBJC_SCOPED_STACK(&scratch);
    uint32_t *acc = (uint32_t *)veriobjc_stack_alloc(&scratch, sizeof(uint32_t));
    if (!acc) {
        return 0u;
    }
    uint32_t units = lots / self->lot_unit;
    *acc = (px * units) + kTierRebate[units & 3u];
    return *acc;
}

veriObjC(steady_end);

@end

veriObjC(steady_begin);

// Unannotated helper inside steady region: implicitly steady-checked by VOBJC-MEM-033
static uint32_t evaluate_steady_batch(SteadyTickScorer *scorer) {
    static const uint32_t kQuotes[3] = { 100u, 105u, 110u };
    static const uint32_t kLots[3]   = { 10u,  20u,  30u };
    if (!scorer) {
        return 0u;
    }
    uint32_t total = 0u;
    for (uint32_t i = 0u; i < 3u; ++i) {
        total += [scorer scorePrice:kQuotes[i] qty:kLots[i]];
    }
    return total;
}

veriObjC(steady_end);

veriObjC(cold, effect_io)
int run_steady_phase_barrier_demo(void) {
    static uint8_t obj_mem[512] veriObjC(aligned(64));
    static uint8_t scratch_mem[256] veriObjC(aligned(64));

    g_steady_cores = sys0_boot_reserve_cores(0x01ULL, 0u);
    varena_cap obj_cap =
        sys0_boot_reserve_arena(obj_mem, sizeof(obj_mem), SYS0_ARENA_FLAG_PINNED);
    varena_cap scratch_cap =
        sys0_boot_reserve_arena(scratch_mem, sizeof(scratch_mem), SYS0_ARENA_FLAG_PINNED);
    vmap_cap map_cap =
        sys0_boot_map_from_arena(obj_cap, SYS0_MAP_FLAG_READ | SYS0_MAP_FLAG_WRITE);

    struct veriobjc_stack boot_stack;
    if (!sys0_map_cap_bind_stack(map_cap, &boot_stack)) {
        return 1;
    }
    VERIOBJC_SCOPED_STACK(&boot_stack);

    SteadyTickScorer *scorer = veriobjc_alloc_sealed(SteadyTickScorer, &boot_stack);
    if (!scorer || ![scorer bootWithArena:scratch_cap lotUnit:10u]) {
        return 2;
    }

    // units = {1, 2, 3}; scores = (100*1 + 2) + (105*2 + 5) + (110*3 + 9) = 102 + 215 + 339 = 656
    return (evaluate_steady_batch(scorer) == 656u) ? 0 : 3;
}

#ifdef VERIOBJC_EXAMPLE_MAIN
veriObjC(cold, effect_io)
int main(void) {
    return run_steady_phase_barrier_demo();
}
#endif
