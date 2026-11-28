#pragma once
#include "veriobjc_runtime.h"
#include "sys0/mem.h"

#ifdef __cplusplus
extern "C" {
#endif

// ---------------------------------------------------------------------------
// <sys0/mmu.h> — MMU-As-A-Library: Distinct Caching, DMA Region Types &
//                Opaque Boot Map Capability (`vmap_cap`, Task 7a.2)
// Layer: sys0 (depends on: rt, sys0)
// ---------------------------------------------------------------------------

#define SYS0_PAGE_SIZE_4KB   4096ULL
#define SYS0_PAGE_SIZE_2MB   (2ULL * 1024ULL * 1024ULL)

#define SYS0_PTE_PRESENT       (1ULL << 0)
#define SYS0_PTE_WRITABLE      (1ULL << 1)
#define SYS0_PTE_WRITE_THROUGH (1ULL << 3)
#define SYS0_PTE_CACHE_DISABLE (1ULL << 4)
#define SYS0_PTE_HUGE_2MB      (1ULL << 7)
#define SYS0_PTE_WRITE_COMBINE (SYS0_PTE_WRITE_THROUGH | SYS0_PTE_CACHE_DISABLE)

// Strictly distinct nominal types for Write-Back, Write-Combining, and DMA
typedef struct {
    void  *virt_base;
    size_t size;
} sys0_wb_region_t;

typedef struct {
    void  *virt_base;
    size_t size;
} sys0_wc_region_t;

typedef struct {
    void    *virt_base;
    uint64_t phys_addr;
    size_t   size;
} sys0_dma_region_t;

static inline sys0_wb_region_t sys0_mmu_make_wb(void *virt_base, size_t size) {
    sys0_wb_region_t r = { .virt_base = virt_base, .size = size };
    return r;
}

static inline sys0_wc_region_t sys0_mmu_make_wc(void *virt_base, size_t size) {
    sys0_wc_region_t r = { .virt_base = virt_base, .size = size };
    return r;
}

static inline sys0_dma_region_t sys0_mmu_make_dma(void *virt_base, uint64_t phys_addr, size_t size) {
    sys0_dma_region_t r = { .virt_base = virt_base, .phys_addr = phys_addr, .size = size };
    return r;
}

static inline bool sys0_mmu_is_page_aligned(uintptr_t addr) {
    return (addr & (SYS0_PAGE_SIZE_4KB - 1ULL)) == 0ULL;
}

static inline uint64_t sys0_mmu_encode_pte(uint64_t phys_addr, uint64_t flags) {
    return (phys_addr & ~(SYS0_PAGE_SIZE_4KB - 1ULL)) | flags;
}

// --- Opaque Boot Memory Map Capability (vmap_cap, Task 7a.2) ---------------

#define SYS0_MAP_FLAG_READ          (1u << 0)
#define SYS0_MAP_FLAG_WRITE         (1u << 1)
#define SYS0_MAP_FLAG_PINNED        (1u << 2)
#define SYS0_MAP_FLAG_HUGEPAGE_2MB  (1u << 3)
#define SYS0_MAP_FLAG_FREESTANDING  (1u << 4)

struct __sys0_map_cap_payload {
    uint64_t seal;
    uint32_t kind;       // SYS0_CAP_KIND_MAP
    uint32_t flags;      // SYS0_MAP_FLAG_*
    void    *virt_base;  // Virtual base address
    uint64_t phys_addr;  // Physical / DMA base (or 0 in freestanding mode)
    size_t   size;       // Byte length
};

typedef struct {
    struct __sys0_map_cap_payload payload_DoNotAccessDirectly;
} vmap_cap;

// Map a pinned / hugepage / locked DMA region at boot (@cold @io only).
// When SYS0_MAP_FLAG_HUGEPAGE_2MB is requested without SYS0_MAP_FLAG_FREESTANDING,
// verifies 2MB granularity and 4KB backing/physical page alignment fail-closed.
__attribute__((annotate("objc_cold"), annotate("objc_effect_io")))
static inline vmap_cap sys0_boot_map_dma(
    void    *backing,
    uint64_t phys_addr,
    size_t   size,
    uint32_t flags
) {
    vmap_cap empty = { { 0ULL, 0u, 0u, NULL, 0ULL, 0u } };
    if (!backing || size == 0u) {
        return empty;
    }
    bool strict_huge = ((flags & SYS0_MAP_FLAG_HUGEPAGE_2MB) != 0u) &&
                       ((flags & SYS0_MAP_FLAG_FREESTANDING) == 0u);
    if (strict_huge) {
        if (size < SYS0_PAGE_SIZE_2MB ||
            ((size & (SYS0_PAGE_SIZE_2MB - 1ULL)) != 0ULL) ||
            !sys0_mmu_is_page_aligned((uintptr_t)backing) ||
            !sys0_mmu_is_page_aligned((uintptr_t)phys_addr)) {
            return empty;
        }
    }
    vmap_cap cap = { {
        .seal      = SYS0_CAP_BOOT_SEAL,
        .kind      = SYS0_CAP_KIND_MAP,
        .flags     = flags,
        .virt_base = backing,
        .phys_addr = phys_addr,
        .size      = size
    } };
    return cap;
}

// Freestanding fallback (@cold @io): wrap a boot-reserved varena_cap as a
// locked/mapped vmap_cap backed deterministically by static arena memory.
__attribute__((annotate("objc_cold"), annotate("objc_effect_io")))
static inline vmap_cap sys0_boot_map_from_arena(
    varena_cap arena,
    uint32_t   flags
) {
    vmap_cap empty = { { 0ULL, 0u, 0u, NULL, 0ULL, 0u } };
    if (!sys0_arena_cap_is_valid(arena)) {
        return empty;
    }
    vmap_cap cap = { {
        .seal      = SYS0_CAP_BOOT_SEAL,
        .kind      = SYS0_CAP_KIND_MAP,
        .flags     = flags | SYS0_MAP_FLAG_FREESTANDING,
        .virt_base = arena.payload_DoNotAccessDirectly.base,
        .phys_addr = 0ULL,
        .size      = arena.payload_DoNotAccessDirectly.size
    } };
    return cap;
}

static inline bool sys0_map_cap_is_valid(vmap_cap mc) {
    return mc.payload_DoNotAccessDirectly.seal == SYS0_CAP_BOOT_SEAL &&
           mc.payload_DoNotAccessDirectly.kind == SYS0_CAP_KIND_MAP &&
           mc.payload_DoNotAccessDirectly.virt_base != NULL &&
           mc.payload_DoNotAccessDirectly.size > 0u;
}

static inline size_t sys0_map_cap_size(vmap_cap mc) {
    if (!sys0_map_cap_is_valid(mc)) {
        return 0u;
    }
    return mc.payload_DoNotAccessDirectly.size;
}

static inline uint32_t sys0_map_cap_flags(vmap_cap mc) {
    if (!sys0_map_cap_is_valid(mc)) {
        return 0u;
    }
    return mc.payload_DoNotAccessDirectly.flags;
}

static inline bool sys0_map_cap_as_dma(vmap_cap mc, sys0_dma_region_t *out_dma) {
    if (!out_dma) {
        return false;
    }
    if (!sys0_map_cap_is_valid(mc)) {
        *out_dma = sys0_mmu_make_dma(NULL, 0ULL, 0u);
        return false;
    }
    *out_dma = sys0_mmu_make_dma(
        mc.payload_DoNotAccessDirectly.virt_base,
        mc.payload_DoNotAccessDirectly.phys_addr,
        mc.payload_DoNotAccessDirectly.size
    );
    return true;
}

static inline bool sys0_map_cap_as_wb(vmap_cap mc, sys0_wb_region_t *out_wb) {
    if (!out_wb) {
        return false;
    }
    if (!sys0_map_cap_is_valid(mc)) {
        *out_wb = sys0_mmu_make_wb(NULL, 0u);
        return false;
    }
    *out_wb = sys0_mmu_make_wb(
        mc.payload_DoNotAccessDirectly.virt_base,
        mc.payload_DoNotAccessDirectly.size
    );
    return true;
}

static inline bool sys0_map_cap_bind_stack(
    vmap_cap               mc,
    struct veriobjc_stack *out_stack
) {
    if (!out_stack) {
        return false;
    }
    if (!sys0_map_cap_is_valid(mc)) {
        veriobjc_stack_init(out_stack, NULL, 0u);
        return false;
    }
    veriobjc_stack_init(
        out_stack,
        mc.payload_DoNotAccessDirectly.virt_base,
        mc.payload_DoNotAccessDirectly.size
    );
    return true;
}

#ifdef __cplusplus
}
#endif
