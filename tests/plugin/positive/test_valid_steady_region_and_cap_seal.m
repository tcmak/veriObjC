// Task 7c.2 (§2.1 & §2.2): Positive composed test for:
//   - `veriObjC(steady_begin);` / `veriObjC(steady_end);` multi-region files,
//     `@implementation` steady sub-regions, and `#include` isolation.
//   - Deeply `const` `.rodata` statics (scalar arrays, `const char * const`
//     string tables, `const struct` value tables, `const` `fn_effect` tables).
//   - Capability-typed file-scope static (`static vcore_set g_boot_cores;`),
//     governed by `VOBJC-MEM-020` (no direct `.payload_DoNotAccessDirectly`),
//     `VOBJC-MEM-032` (no `{0}`/`{}` forgery), `VOBJC-MEM-006`/`033` (`@cold`
//     boot reservation only), and `SYS0_CAP_BOOT_SEAL` runtime seal.
//   - Legitimate struct initializer embedding a boot-reserved capability value.
//   - Interaction with `VOBJC-MEM-031` (`@sealed` dispatch), `VOBJC-DYN-019`
//     (override restatement), `VOBJC-META-013` (canonical macro surface), and
//     `7c.1` (`veriObjC(fn_effect(nolatency))` indirect calls).
#include "veriobjc_runtime.h"
#include <rt/dispatch.h>
#include <sys0/mem.h>
#include <sys0/mmu.h>
#include "steady_region_closed_helper.h"

typedef uint32_t (*steady_xform_fn_t)(uint32_t v) veriObjC(fn_effect(nolatency));

struct price_band_entry {
    uint32_t floor_px;
    uint32_t lot_step;
};

struct boot_cap_carrier {
    uint32_t  epoch;
    vcore_set cores;
};

// Capability-typed static global: permitted by VOBJC-MEM-033 and governed by:
//   1) VOBJC-MEM-020 (direct `.payload_DoNotAccessDirectly` access banned),
//   2) VOBJC-MEM-032 (`= {0}` / `= {}` aggregate forgery banned),
//   3) VOBJC-MEM-006 / VOBJC-MEM-033 (`sys0_boot_reserve_cores` banned outside `@cold`),
//   4) `SYS0_CAP_BOOT_SEAL` runtime defense-in-depth if read before `@cold` init.
static vcore_set g_boot_pinned_cores;

// Deeply-const `.rodata` global outside the steady region: safe to read inside steady
static const uint32_t kExternalFeeBpsTable[4] = { 1u, 2u, 3u, 5u };

__attribute__((objc_root_class))
veriObjC(sealed)
@interface SteadyBandPolicy {
@protected
    uint32_t scale;
}
- (void)initScaleCold:(uint32_t)s veriObjC(cold);
- (uint32_t)applyBand:(uint32_t)px veriObjC(nolatency);
@end

veriObjC(sealed, final)
@interface TightSteadyBandPolicy : SteadyBandPolicy
- (uint32_t)applyBand:(uint32_t)px veriObjC(nolatency);
@end

@implementation SteadyBandPolicy
- (void)initScaleCold:(uint32_t)s veriObjC(cold) {
    self->scale = s;
}

veriObjC(steady_begin);
- (uint32_t)applyBand:(uint32_t)px veriObjC(nolatency) {
    return px + self->scale;
}
veriObjC(steady_end);
@end

@implementation TightSteadyBandPolicy
veriObjC(steady_begin);
- (uint32_t)applyBand:(uint32_t)px veriObjC(nolatency) {
    return (px + self->scale) + kExternalFeeBpsTable[px & 3u];
}
veriObjC(steady_end);
@end

// Region 1: unannotated steady helpers + deeply-const `.rodata` tables
veriObjC(steady_begin);

static const struct price_band_entry kPriceBands[2] = {
    { .floor_px = 1000u, .lot_step = 5u },
    { .floor_px = 2000u, .lot_step = 10u }
};

static const char * const kBandNames[2] = { "LO", "HI" };

veriObjC(nolatency)
static uint32_t xform_add_step(uint32_t v) {
    return v + kPriceBands[0].lot_step;
}

veriObjC(pure, nolatency)
static uint32_t xform_mul_two(uint32_t v) {
    return v * 2u;
}

static const steady_xform_fn_t kSteadyXforms[2] = {
    xform_add_step,
    xform_mul_two
};

static uint32_t unannotated_steady_compute(SteadyBandPolicy *pol, uint32_t px) {
    static const uint32_t kLocalOffsets[2] = { 3u, 7u };
    if (!sys0_core_set_contains(g_boot_pinned_cores, 0u)) {
        return 0u;
    }
    uint32_t idx = (px >= kPriceBands[1].floor_px) ? 1u : 0u;
    steady_xform_fn_t fn = kSteadyXforms[idx];
    uint32_t base = fn(header_gated_scale_price(px)) + kLocalOffsets[idx];
    uint32_t tag_ch = (uint32_t)(unsigned char)kBandNames[idx][0];
    return (pol ? [pol applyBand:base] : base) + tag_ch;
}

veriObjC(steady_end);

// `@cold @io` boot setup between Region 1 and Region 2 (multi-region proof)
veriObjC(cold, effect_io)
static bool boot_init_capabilities_and_carrier(
    uint8_t *buf,
    size_t len,
    varena_cap *out_arena,
    vmap_cap *out_map
) {
    // Legitimate struct aggregate initializer passing a `sys0_boot_*` call (not `{0}` forgery)
    struct boot_cap_carrier carrier = {
        .epoch = 1u,
        .cores = sys0_boot_reserve_cores(0x03ULL, 0u)
    };
    g_boot_pinned_cores = carrier.cores;
    *out_arena = sys0_boot_reserve_arena(buf, len, SYS0_ARENA_FLAG_PINNED);
    *out_map   = sys0_boot_map_from_arena(*out_arena, SYS0_MAP_FLAG_READ | SYS0_MAP_FLAG_WRITE);
    return carrier.epoch == 1u &&
           sys0_core_set_is_valid(g_boot_pinned_cores) &&
           sys0_arena_cap_is_valid(*out_arena) &&
           sys0_map_cap_is_valid(*out_map);
}

// Region 2: second steady region in the same file consuming `varena_cap`
veriObjC(steady_begin);

static uint32_t steady_region_two_execute(
    varena_cap arena_cap,
    SteadyBandPolicy *pol,
    uint32_t px
) {
    struct veriobjc_stack scratch;
    if (!sys0_arena_cap_bind_stack(arena_cap, &scratch)) {
        return 0u;
    }
    VERIOBJC_SCOPED_STACK(&scratch);
    uint32_t *slot = (uint32_t *)veriobjc_stack_alloc(&scratch, sizeof(uint32_t));
    if (!slot) {
        return 0u;
    }
    *slot = unannotated_steady_compute(pol, px);
    return *slot;
}

veriObjC(steady_end);

veriObjC(cold, effect_io)
int run_valid_steady_region_demo(void) {
    static uint8_t backing[1024] veriObjC(aligned(64));
    varena_cap arena_cap;
    vmap_cap map_cap;
    if (!boot_init_capabilities_and_carrier(backing, sizeof(backing), &arena_cap, &map_cap)) {
        return 1;
    }
    struct veriobjc_stack boot_stack;
    if (!sys0_map_cap_bind_stack(map_cap, &boot_stack)) {
        return 2;
    }
    VERIOBJC_SCOPED_STACK(&boot_stack);
    TightSteadyBandPolicy *pol = veriobjc_alloc_sealed(TightSteadyBandPolicy, &boot_stack);
    if (!pol) {
        return 3;
    }
    [pol initScaleCold:10u];
    return (steady_region_two_execute(arena_cap, pol, 1200u) > 0u) ? 0 : 4;
}
