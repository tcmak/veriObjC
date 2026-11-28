// test_valid_capability_boot_to_steady.m — Task 7a.2 Positive Plugin Test
// Demonstrates @cold @io boot capability production and @nolatency steady consumption.
#include "veriobjc_runtime.h"
#include <sys0/mem.h>
#include <sys0/mmu.h>

static uint8_t g_boot_arena_mem[1024];

veriobjc_nolatency
static uint32_t steady_consume_capabilities(vcore_set cores, varena_cap arena, vmap_cap mapCap) {
    if (!sys0_core_set_is_valid(cores) ||
        !sys0_arena_cap_is_valid(arena) ||
        !sys0_map_cap_is_valid(mapCap)) {
        return 0u;
    }
    struct veriobjc_stack arena_stack;
    if (!sys0_map_cap_bind_stack(mapCap, &arena_stack)) {
        return 0u;
    }
    VERIOBJC_SCOPED_STACK(&arena_stack);
    uint8_t *scratch = (uint8_t *)veriobjc_stack_alloc(&arena_stack, 64u);
    if (!scratch) {
        return 0u;
    }
    scratch[0] = (uint8_t)sys0_core_set_count(cores);
    return (uint32_t)scratch[0];
}

__attribute__((objc_root_class, objc_sealed))
@interface CapabilityRunner
- (uint32_t)stepWithCores:(vcore_set)cores arena:(varena_cap)arena map:(vmap_cap)mapCap;
@end

@implementation CapabilityRunner
- (uint32_t)stepWithCores:(vcore_set)cores arena:(varena_cap)arena map:(vmap_cap)mapCap {
    return steady_consume_capabilities(cores, arena, mapCap);
}
@end

veriobjc_cold veriobjc_effect_io
static void boot_prepare_capabilities(vcore_set *out_cores, varena_cap *out_arena, vmap_cap *out_map) {
    *out_cores = sys0_boot_reserve_cores(0x03ULL, 0u);
    *out_arena = sys0_boot_reserve_arena(
        g_boot_arena_mem, sizeof(g_boot_arena_mem), SYS0_ARENA_FLAG_PINNED);
    *out_map = sys0_boot_map_from_arena(
        *out_arena, SYS0_MAP_FLAG_READ | SYS0_MAP_FLAG_WRITE | SYS0_MAP_FLAG_PINNED);
}

int main(void) {
    (void)boot_prepare_capabilities;
    return 0;
}
