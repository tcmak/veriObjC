// capability_boot_to_steady.m — Task 7a.2 Positive Example
// Demonstrates opaque boot capabilities (vcore_set, varena_cap, vmap_cap):
//   1. Boot phase (@cold @io) pins a core set, reserves a static arena, and maps
//      a locked capability region with freestanding veriobjc_stack fallback.
//   2. Steady phase (@nolatency) consumes capabilities through typed accessors
//      and binds the arena onto a veriobjc_stack with single-store scope reset.
//   3. Zero-forged / unsealed capabilities fail closed via SYS0_CAP_BOOT_SEAL.
//
// Build:
//   clang-23 -std=gnu23 -O2 -Werror -fblocks \
//            -Xclang -load -Xclang build/libVeriObjCPlugin.so \
//            -Xclang -add-plugin -Xclang veriobjc-check \
//            -I./rt/include -I./sys0/include \
//            -c examples/capability_boot_to_steady.m \
//            -o build/capability_boot_to_steady.o

#include "veriobjc_runtime.h"
#include <rt/dispatch.h>
#include <sys0/mem.h>
#include <sys0/mmu.h>

static uint8_t g_boot_arena_storage[1024];

veriobjc_cold veriobjc_effect_io
static void boot_reserve_system_caps(
    vcore_set  *out_cores,
    varena_cap *out_arena,
    vmap_cap   *out_map
) {
    *out_cores = sys0_boot_reserve_cores(0x05ULL, 0u);  // Pin logical cores 0 and 2
    *out_arena = sys0_boot_reserve_arena(
        g_boot_arena_storage,
        sizeof(g_boot_arena_storage),
        SYS0_ARENA_FLAG_PINNED
    );
    *out_map = sys0_boot_map_from_arena(
        *out_arena,
        SYS0_MAP_FLAG_READ | SYS0_MAP_FLAG_WRITE | SYS0_MAP_FLAG_PINNED
    );
}

veriobjc_nolatency
static uint32_t steady_consume_batch(vcore_set cores, varena_cap arena, vmap_cap mapCap) {
    if (!sys0_core_set_is_valid(cores) ||
        !sys0_arena_cap_is_valid(arena) ||
        !sys0_map_cap_is_valid(mapCap)) {
        return 0u;
    }
    struct veriobjc_stack scratch;
    if (!sys0_arena_cap_bind_stack(arena, &scratch)) {
        return 0u;
    }
    VERIOBJC_SCOPED_STACK(&scratch);
    uint32_t *slot = (uint32_t *)veriobjc_stack_alloc(&scratch, sizeof(uint32_t));
    if (!slot) {
        return 0u;
    }
    *slot = sys0_core_set_count(cores);
    return *slot;
}

__attribute__((objc_root_class, objc_sealed, objc_final))
@interface SteadyCapConsumer
- (uint32_t)runBatchWithCores:(vcore_set)cores arena:(varena_cap)arena map:(vmap_cap)mapCap;
@end

@implementation SteadyCapConsumer
- (uint32_t)runBatchWithCores:(vcore_set)cores arena:(varena_cap)arena map:(vmap_cap)mapCap {
    return steady_consume_batch(cores, arena, mapCap);
}
@end

#ifdef VERIOBJC_EXAMPLE_MAIN
#include <stdio.h>

veriobjc_cold int main(void) {
    vcore_set  cores;
    varena_cap arena;
    vmap_cap   map_cap;
    boot_reserve_system_caps(&cores, &arena, &map_cap);

    struct veriobjc_stack boot_stack;
    if (!sys0_map_cap_bind_stack(map_cap, &boot_stack)) {
        return 1;
    }
    VERIOBJC_SCOPED_STACK(&boot_stack);

    SteadyCapConsumer *consumer = veriobjc_alloc_sealed(SteadyCapConsumer, &boot_stack);
    if (!consumer) {
        return 1;
    }
    uint32_t count = [consumer runBatchWithCores:cores arena:arena map:map_cap];
    if (count != 2u) {
        return 1;
    }

    // Verify zero-forged capability fails closed (LG-001 runtime seal barrier)
    varena_cap forged = { { 0 } };
    struct veriobjc_stack bad_stack;
    if (sys0_arena_cap_bind_stack(forged, &bad_stack)) {
        return 2;
    }

    printf("Boot capabilities verified: cores=%u mask=0x%llx arena=%zu map=%zu\n",
           count,
           (unsigned long long)sys0_core_set_mask(cores),
           sys0_arena_cap_size(arena),
           sys0_map_cap_size(map_cap));
    return 0;
}
#endif
