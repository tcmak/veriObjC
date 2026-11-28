#include "CppUTest/TestHarness.h"
#include <cstring>

extern "C" {
#include "veriobjc_runtime.h"
#include <sys0/mem.h>
#include <sys0/mmu.h>
}

TEST_GROUP(Sys0CapsGroup) {};

// ---------------------------------------------------------------------------
// vcore_set — Pinned Core Set Capability
// ---------------------------------------------------------------------------

TEST(Sys0CapsGroup, CoreSetReserveAndInspect) {
    // Cores 1 and 3 on NUMA node 1 (bitmask = (1<<1) | (1<<3) = 0x0A)
    vcore_set cs = sys0_boot_reserve_cores(0x0AULL, 1u);

    CHECK_TRUE(sys0_core_set_is_valid(cs));
    UNSIGNED_LONGS_EQUAL(0x0AULL, sys0_core_set_mask(cs));
    UNSIGNED_LONGS_EQUAL(2u, sys0_core_set_count(cs));
    UNSIGNED_LONGS_EQUAL(1u, sys0_core_set_numa_node(cs));

    CHECK_FALSE(sys0_core_set_contains(cs, 0u));
    CHECK_TRUE(sys0_core_set_contains(cs, 1u));
    CHECK_FALSE(sys0_core_set_contains(cs, 2u));
    CHECK_TRUE(sys0_core_set_contains(cs, 3u));
    // Boundary: core_id >= 64 fails closed
    CHECK_FALSE(sys0_core_set_contains(cs, 64u));
}

TEST(Sys0CapsGroup, CoreSetZeroMaskFailsClosed) {
    vcore_set bad = sys0_boot_reserve_cores(0ULL, 0u);
    CHECK_FALSE(sys0_core_set_is_valid(bad));
    UNSIGNED_LONGS_EQUAL(0ULL, sys0_core_set_mask(bad));
    UNSIGNED_LONGS_EQUAL(0u, sys0_core_set_count(bad));
    UNSIGNED_LONGS_EQUAL(0u, sys0_core_set_numa_node(bad));
    CHECK_FALSE(sys0_core_set_contains(bad, 0u));
}

TEST(Sys0CapsGroup, CoreSetForgedAggregateFailsClosed) {
    // Unsealed zero-forged literal `{}` / `{0}` (LG-001 runtime seal barrier)
    vcore_set zero_forged = {};
    CHECK_FALSE(sys0_core_set_is_valid(zero_forged));
    CHECK_FALSE(sys0_core_set_contains(zero_forged, 0u));
    UNSIGNED_LONGS_EQUAL(0u, sys0_core_set_count(zero_forged));
    UNSIGNED_LONGS_EQUAL(0ULL, sys0_core_set_mask(zero_forged));
    UNSIGNED_LONGS_EQUAL(0u, sys0_core_set_numa_node(zero_forged));

    // Correct seal, wrong capability kind (e.g. forged cross-kind payload)
    vcore_set wrong_kind = {};
    wrong_kind.payload_DoNotAccessDirectly.seal = SYS0_CAP_BOOT_SEAL;
    wrong_kind.payload_DoNotAccessDirectly.kind = SYS0_CAP_KIND_ARENA;
    wrong_kind.payload_DoNotAccessDirectly.mask = 0xFFULL;
    CHECK_FALSE(sys0_core_set_is_valid(wrong_kind));

    // Correct seal & kind, zero mask manually crafted
    vcore_set zero_mask = {};
    zero_mask.payload_DoNotAccessDirectly.seal = SYS0_CAP_BOOT_SEAL;
    zero_mask.payload_DoNotAccessDirectly.kind = SYS0_CAP_KIND_CORE;
    zero_mask.payload_DoNotAccessDirectly.mask = 0ULL;
    CHECK_FALSE(sys0_core_set_is_valid(zero_mask));
}

// ---------------------------------------------------------------------------
// varena_cap — Statically Reserved Arena Capability & Freestanding Fallback
// ---------------------------------------------------------------------------

TEST(Sys0CapsGroup, ArenaCapReserveAndBindFreestandingStack) {
    alignas(16) static uint8_t static_arena_buf[512];
    varena_cap cap = sys0_boot_reserve_arena(
        static_arena_buf, sizeof(static_arena_buf), SYS0_ARENA_FLAG_PINNED);

    CHECK_TRUE(sys0_arena_cap_is_valid(cap));
    UNSIGNED_LONGS_EQUAL(sizeof(static_arena_buf), sys0_arena_cap_size(cap));
    uint32_t flags = sys0_arena_cap_flags(cap);
    CHECK_TRUE((flags & SYS0_ARENA_FLAG_PINNED) != 0u);
    CHECK_TRUE((flags & SYS0_ARENA_FLAG_FREESTANDING) != 0u);

    // Freestanding fallback: bind into plain veriobjc_stack
    struct veriobjc_stack stack;
    CHECK_TRUE(sys0_arena_cap_bind_stack(cap, &stack));
    POINTERS_EQUAL(static_arena_buf, stack.base);
    POINTERS_EQUAL(static_arena_buf, stack.top);
    UNSIGNED_LONGS_EQUAL(sizeof(static_arena_buf), stack.size);

    // Allocate and scope-reset deterministically on the bound stack
    void *p = veriobjc_stack_alloc(&stack, 64u);
    CHECK_TRUE(p != nullptr);
    UNSIGNED_LONGS_EQUAL(64u, veriobjc_stack_used(&stack));
    veriobjc_stack_reset(&stack, stack.base);
    UNSIGNED_LONGS_EQUAL(0u, veriobjc_stack_used(&stack));
}

TEST(Sys0CapsGroup, ArenaCapInvalidInputsFailClosed) {
    uint8_t dummy_buf[64];
    varena_cap null_buf = sys0_boot_reserve_arena(nullptr, sizeof(dummy_buf), SYS0_ARENA_FLAG_NONE);
    CHECK_FALSE(sys0_arena_cap_is_valid(null_buf));

    varena_cap zero_sz = sys0_boot_reserve_arena(dummy_buf, 0u, SYS0_ARENA_FLAG_NONE);
    CHECK_FALSE(sys0_arena_cap_is_valid(zero_sz));

    struct veriobjc_stack stack;
    stack.size = 123u;
    CHECK_FALSE(sys0_arena_cap_bind_stack(null_buf, &stack));
    UNSIGNED_LONGS_EQUAL(0u, stack.size);
    POINTERS_EQUAL(nullptr, stack.base);

    // Null output stack guard
    varena_cap valid = sys0_boot_reserve_arena(dummy_buf, sizeof(dummy_buf), SYS0_ARENA_FLAG_NONE);
    CHECK_FALSE(sys0_arena_cap_bind_stack(valid, nullptr));
}

TEST(Sys0CapsGroup, ArenaCapForgedAggregateFailsClosed) {
    varena_cap forged = {};
    CHECK_FALSE(sys0_arena_cap_is_valid(forged));
    UNSIGNED_LONGS_EQUAL(0u, sys0_arena_cap_size(forged));
    UNSIGNED_LONGS_EQUAL(0u, sys0_arena_cap_flags(forged));

    uint8_t dummy_buf[64];
    varena_cap wrong_kind = {};
    wrong_kind.payload_DoNotAccessDirectly.seal = SYS0_CAP_BOOT_SEAL;
    wrong_kind.payload_DoNotAccessDirectly.kind = SYS0_CAP_KIND_MAP;
    wrong_kind.payload_DoNotAccessDirectly.base = dummy_buf;
    wrong_kind.payload_DoNotAccessDirectly.size = sizeof(dummy_buf);
    CHECK_FALSE(sys0_arena_cap_is_valid(wrong_kind));

    varena_cap null_base = {};
    null_base.payload_DoNotAccessDirectly.seal = SYS0_CAP_BOOT_SEAL;
    null_base.payload_DoNotAccessDirectly.kind = SYS0_CAP_KIND_ARENA;
    null_base.payload_DoNotAccessDirectly.base = nullptr;
    null_base.payload_DoNotAccessDirectly.size = sizeof(dummy_buf);
    CHECK_FALSE(sys0_arena_cap_is_valid(null_base));

    varena_cap zero_len = {};
    zero_len.payload_DoNotAccessDirectly.seal = SYS0_CAP_BOOT_SEAL;
    zero_len.payload_DoNotAccessDirectly.kind = SYS0_CAP_KIND_ARENA;
    zero_len.payload_DoNotAccessDirectly.base = dummy_buf;
    zero_len.payload_DoNotAccessDirectly.size = 0u;
    CHECK_FALSE(sys0_arena_cap_is_valid(zero_len));
}

// ---------------------------------------------------------------------------
// vmap_cap — Pinned / Hugepage / Locked Region Mapping Capability
// ---------------------------------------------------------------------------

TEST(Sys0CapsGroup, MapCapFromDmaAndInspect) {
    alignas(4096) static uint8_t dma_page[4096];
    vmap_cap mc = sys0_boot_map_dma(
        dma_page,
        0x200000ULL,
        sizeof(dma_page),
        SYS0_MAP_FLAG_READ | SYS0_MAP_FLAG_WRITE | SYS0_MAP_FLAG_PINNED);

    CHECK_TRUE(sys0_map_cap_is_valid(mc));
    UNSIGNED_LONGS_EQUAL(sizeof(dma_page), sys0_map_cap_size(mc));
    uint32_t flags = sys0_map_cap_flags(mc);
    CHECK_TRUE((flags & SYS0_MAP_FLAG_PINNED) != 0u);

    sys0_dma_region_t dma;
    CHECK_TRUE(sys0_map_cap_as_dma(mc, &dma));
    POINTERS_EQUAL(dma_page, dma.virt_base);
    UNSIGNED_LONGS_EQUAL(0x200000ULL, dma.phys_addr);
    UNSIGNED_LONGS_EQUAL(sizeof(dma_page), dma.size);

    sys0_wb_region_t wb;
    CHECK_TRUE(sys0_map_cap_as_wb(mc, &wb));
    POINTERS_EQUAL(dma_page, wb.virt_base);
    UNSIGNED_LONGS_EQUAL(sizeof(dma_page), wb.size);

    struct veriobjc_stack stack;
    CHECK_TRUE(sys0_map_cap_bind_stack(mc, &stack));
    POINTERS_EQUAL(dma_page, stack.base);
    UNSIGNED_LONGS_EQUAL(sizeof(dma_page), stack.size);
}

TEST(Sys0CapsGroup, MapCapFromArenaFreestandingFallback) {
    alignas(64) static uint8_t arena_mem[1024];
    varena_cap arena = sys0_boot_reserve_arena(
        arena_mem, sizeof(arena_mem), SYS0_ARENA_FLAG_PINNED);

    vmap_cap mc = sys0_boot_map_from_arena(
        arena, SYS0_MAP_FLAG_READ | SYS0_MAP_FLAG_WRITE | SYS0_MAP_FLAG_HUGEPAGE_2MB);
    CHECK_TRUE(sys0_map_cap_is_valid(mc));
    CHECK_TRUE((sys0_map_cap_flags(mc) & SYS0_MAP_FLAG_FREESTANDING) != 0u);
    UNSIGNED_LONGS_EQUAL(sizeof(arena_mem), sys0_map_cap_size(mc));

    // Invalid arena fails closed
    varena_cap forged_arena = {};
    vmap_cap bad_mc = sys0_boot_map_from_arena(forged_arena, SYS0_MAP_FLAG_READ);
    CHECK_FALSE(sys0_map_cap_is_valid(bad_mc));
}

TEST(Sys0CapsGroup, MapCapInvalidArgsAndHugepageAlignmentFailClosed) {
    alignas(4096) static uint8_t page_buf[4096];

    CHECK_FALSE(sys0_map_cap_is_valid(
        sys0_boot_map_dma(nullptr, 0x1000ULL, 4096u, SYS0_MAP_FLAG_READ)));
    CHECK_FALSE(sys0_map_cap_is_valid(
        sys0_boot_map_dma(page_buf, 0x1000ULL, 0u, SYS0_MAP_FLAG_READ)));

    // Strict hardware 2MB hugepage without freestanding fallback requires >= 2MB aligned size
    CHECK_FALSE(sys0_map_cap_is_valid(
        sys0_boot_map_dma(page_buf, 0x200000ULL, 4096u, SYS0_MAP_FLAG_HUGEPAGE_2MB)));

    // Strict hardware 2MB hugepage >= 2MB but non-multiple of 2MB fails closed
    CHECK_FALSE(sys0_map_cap_is_valid(
        sys0_boot_map_dma(page_buf, 0x200000ULL, SYS0_PAGE_SIZE_2MB + 4096u, SYS0_MAP_FLAG_HUGEPAGE_2MB)));

    // Unaligned backing pointer for strict 2MB hugepage (even with 2MB size)
    CHECK_FALSE(sys0_map_cap_is_valid(
        sys0_boot_map_dma(page_buf + 1u, 0x200000ULL, SYS0_PAGE_SIZE_2MB, SYS0_MAP_FLAG_HUGEPAGE_2MB)));

    // Unaligned physical address for strict 2MB hugepage
    CHECK_FALSE(sys0_map_cap_is_valid(
        sys0_boot_map_dma(page_buf, 0x1001ULL, SYS0_PAGE_SIZE_2MB, SYS0_MAP_FLAG_HUGEPAGE_2MB)));

    // Strict hardware 2MB hugepage (non-freestanding) with aligned 2MB size & addresses succeeds
    vmap_cap valid_strict_hp = sys0_boot_map_dma(
        page_buf, 0x200000ULL, SYS0_PAGE_SIZE_2MB, SYS0_MAP_FLAG_HUGEPAGE_2MB);
    CHECK_TRUE(sys0_map_cap_is_valid(valid_strict_hp));

    // Valid hugepage-sized freestanding fallback succeeds
    vmap_cap valid_hp = sys0_boot_map_dma(
        page_buf, 0x200000ULL, SYS0_PAGE_SIZE_2MB,
        SYS0_MAP_FLAG_HUGEPAGE_2MB | SYS0_MAP_FLAG_FREESTANDING);
    CHECK_TRUE(sys0_map_cap_is_valid(valid_hp));

    // Null output pointers fail closed
    CHECK_FALSE(sys0_map_cap_as_dma(valid_hp, nullptr));
    CHECK_FALSE(sys0_map_cap_as_wb(valid_hp, nullptr));
    CHECK_FALSE(sys0_map_cap_bind_stack(valid_hp, nullptr));
}

TEST(Sys0CapsGroup, MapCapForgedAggregateFailsClosed) {
    vmap_cap forged = {};
    CHECK_FALSE(sys0_map_cap_is_valid(forged));
    UNSIGNED_LONGS_EQUAL(0u, sys0_map_cap_size(forged));
    UNSIGNED_LONGS_EQUAL(0u, sys0_map_cap_flags(forged));

    sys0_dma_region_t dma;
    dma.size = 999u;
    CHECK_FALSE(sys0_map_cap_as_dma(forged, &dma));
    UNSIGNED_LONGS_EQUAL(0u, dma.size);

    sys0_wb_region_t wb;
    wb.size = 999u;
    CHECK_FALSE(sys0_map_cap_as_wb(forged, &wb));
    UNSIGNED_LONGS_EQUAL(0u, wb.size);

    struct veriobjc_stack stack;
    stack.size = 999u;
    CHECK_FALSE(sys0_map_cap_bind_stack(forged, &stack));
    UNSIGNED_LONGS_EQUAL(0u, stack.size);

    uint8_t dummy[64];
    vmap_cap wrong_kind = {};
    wrong_kind.payload_DoNotAccessDirectly.seal = SYS0_CAP_BOOT_SEAL;
    wrong_kind.payload_DoNotAccessDirectly.kind = SYS0_CAP_KIND_CORE;
    wrong_kind.payload_DoNotAccessDirectly.virt_base = dummy;
    wrong_kind.payload_DoNotAccessDirectly.size = sizeof(dummy);
    CHECK_FALSE(sys0_map_cap_is_valid(wrong_kind));

    vmap_cap null_virt = {};
    null_virt.payload_DoNotAccessDirectly.seal = SYS0_CAP_BOOT_SEAL;
    null_virt.payload_DoNotAccessDirectly.kind = SYS0_CAP_KIND_MAP;
    null_virt.payload_DoNotAccessDirectly.virt_base = nullptr;
    null_virt.payload_DoNotAccessDirectly.size = sizeof(dummy);
    CHECK_FALSE(sys0_map_cap_is_valid(null_virt));

    vmap_cap zero_len = {};
    zero_len.payload_DoNotAccessDirectly.seal = SYS0_CAP_BOOT_SEAL;
    zero_len.payload_DoNotAccessDirectly.kind = SYS0_CAP_KIND_MAP;
    zero_len.payload_DoNotAccessDirectly.virt_base = dummy;
    zero_len.payload_DoNotAccessDirectly.size = 0u;
    CHECK_FALSE(sys0_map_cap_is_valid(zero_len));
}
