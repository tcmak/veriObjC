// capability_boot_to_steady.m — Task 7a.2 & OO Refactoring Step 10 (<sys0/mem.h>, <sys0/mmu.h>)
// Demonstrates opaque boot capabilities (vcore_set, varena_cap, vmap_cap):
//   1. Boot phase (@cold @io) pins a core set, reserves a static arena, maps a
//      locked capability region, and captures all three capabilities inside
//      `@final` `SteadyCapConsumer` (`@private` ivars).
//   2. Steady phase (`-[SteadyCapConsumer runBatch]` `veriObjC(nolatency)`) takes
//      zero capability parameters and binds its captured arena onto a
//      `veriobjc_stack` with single-store scope reset.
//   3. Zero-forged / unsealed capabilities fail closed via SYS0_CAP_BOOT_SEAL.
//
// Build:
//   clang-23 -std=gnu23 -O2 -Werror -fblocks \
//            -Xclang -load -Xclang build/libVeriObjCPlugin.so \
//            -Xclang -add-plugin -Xclang veriobjc-check \
//            -fpass-plugin=build/libVeriObjCPlugin.so \
//            -I./rt/include -I./sys0/include \
//            -c examples/capability_boot_to_steady.m \
//            -o build/capability_boot_to_steady.o

#include "veriobjc_runtime.h"
#include <rt/dispatch.h>
#include <sys0/mem.h>
#include <sys0/mmu.h>

static uint8_t g_boot_arena_storage[1024] veriObjC(aligned(64));
static uint8_t g_steady_scratch_storage[512] veriObjC(aligned(64));

__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface SteadyCapConsumer {
@private
    vcore_set  cores;
    varena_cap arena;
    vmap_cap   map_cap;
}
- (bool)initWithCores:(vcore_set)c
                arena:(varena_cap)a
                  map:(vmap_cap)m veriObjC(cold);
- (uint32_t)runBatch veriObjC(nolatency);
@end

@implementation SteadyCapConsumer
- (bool)initWithCores:(vcore_set)c
                arena:(varena_cap)a
                  map:(vmap_cap)m veriObjC(cold) {
    if (!sys0_core_set_is_valid(c) ||
        !sys0_arena_cap_is_valid(a) ||
        !sys0_map_cap_is_valid(m)) {
        return false;
    }
    self->cores   = c;
    self->arena   = a;
    self->map_cap = m;
    return true;
}

- (uint32_t)runBatch veriObjC(nolatency) {
    if (!sys0_core_set_is_valid(self->cores) ||
        !sys0_arena_cap_is_valid(self->arena) ||
        !sys0_map_cap_is_valid(self->map_cap)) {
        return 0u;
    }
    struct veriobjc_stack scratch;
    if (!sys0_arena_cap_bind_stack(self->arena, &scratch)) {
        return 0u;
    }
    VERIOBJC_SCOPED_STACK(&scratch);
    uint32_t *slot = (uint32_t *)veriobjc_stack_alloc(&scratch, sizeof(uint32_t));
    if (!slot) {
        return 0u;
    }
    *slot = sys0_core_set_count(self->cores);
    return *slot;
}
@end

veriObjC(cold, effect_io)
int run_capability_boot_to_steady_demo(void) {
    vcore_set cores = sys0_boot_reserve_cores(0x05ULL, 0u); // Pin logical cores 0 and 2
    varena_cap boot_obj_arena = sys0_boot_reserve_arena(
        g_boot_arena_storage, sizeof(g_boot_arena_storage), SYS0_ARENA_FLAG_PINNED);
    varena_cap steady_scratch_arena = sys0_boot_reserve_arena(
        g_steady_scratch_storage, sizeof(g_steady_scratch_storage), SYS0_ARENA_FLAG_PINNED);
    vmap_cap map_cap = sys0_boot_map_from_arena(
        boot_obj_arena, SYS0_MAP_FLAG_READ | SYS0_MAP_FLAG_WRITE | SYS0_MAP_FLAG_PINNED);

    struct veriobjc_stack boot_stack;
    if (!sys0_map_cap_bind_stack(map_cap, &boot_stack)) {
        return 1;
    }
    VERIOBJC_SCOPED_STACK(&boot_stack);

    SteadyCapConsumer *consumer = veriobjc_alloc_sealed(SteadyCapConsumer, &boot_stack);
    if (!consumer ||
        ![consumer initWithCores:cores arena:steady_scratch_arena map:map_cap]) {
        return 1;
    }
    if ([consumer runBatch] != 2u) {
        return 1;
    }

    // Verify invalid / unreserved capability fails closed at runtime (`SYS0_CAP_BOOT_SEAL`;
    // raw `{ { 0 } }` aggregate forgery is now rejected statically by VOBJC-MEM-032).
    varena_cap invalid_reserved = sys0_boot_reserve_arena(NULL, 0u, SYS0_ARENA_FLAG_NONE);
    struct veriobjc_stack bad_stack;
    if (sys0_arena_cap_bind_stack(invalid_reserved, &bad_stack)) {
        return 2;
    }
    return 0;
}

#ifdef VERIOBJC_EXAMPLE_MAIN
#include <stdio.h>

veriObjC(cold, effect_io)
int main(void) {
    int rc = run_capability_boot_to_steady_demo();
    if (rc != 0) {
        return rc;
    }
    printf("Boot capabilities verified via SteadyCapConsumer.\n");
    return 0;
}
#endif
