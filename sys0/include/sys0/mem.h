#pragma once
#include "veriobjc_runtime.h"

#ifdef __cplusplus
extern "C" {
#endif

// ---------------------------------------------------------------------------
// <sys0/mem.h> — Freestanding Memory Substrate, Non-Temporal Stores &
//                Opaque Boot Capabilities (Task 3.10 + Task 7a.2)
// Layer: sys0 (depends on: rt ONLY — no vstd, hw, or host)
//
// Capability Hygiene (Task 7a.2):
//   - vcore_set and varena_cap are nominal opaque structs carrying an
//     internal `payload_DoNotAccessDirectly` field.
//   - Direct access to `.payload_DoNotAccessDirectly` in user code is rejected
//     by VeriObjCPlugin (reusing ContainerChecks direct-access enforcement;
//     see docs/veriobjc-lowlatency-frictions.md LG-001).
//   - Capabilities are produced exclusively by `@cold @io` boot reservation
//     functions (`sys0_boot_reserve_cores`, `sys0_boot_reserve_arena`), which
//     embed a non-zero `SYS0_CAP_BOOT_SEAL` and capability kind tag so
//     zero-initialized `{}` / `{0}` aggregate literals fail closed on every
//     steady-path consumer.
//   - Freestanding fallback: `sys0_arena_cap_bind_stack` binds a reserved
//     arena capability directly into a plain `veriobjc_stack` so CI remains
//     deterministic and hosted-toolchain-free.
// ---------------------------------------------------------------------------

static inline void *sys0_memset(void *dst, int c, size_t n) {
    if (!dst) {
        return NULL;
    }
    uint8_t *d = (uint8_t *)dst;
    uint8_t byte_val = (uint8_t)c;
    for (size_t i = 0u; i < n; ++i) {
        d[i] = byte_val;
    }
    return dst;
}

static inline void *sys0_memcpy(void *dst, const void *src, size_t n) {
    if (!dst || !src) {
        return dst;
    }
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    for (size_t i = 0u; i < n; ++i) {
        d[i] = s[i];
    }
    return dst;
}

static inline void *sys0_memcpy_nt(void *dst, const void *src, size_t n) {
    if (!dst || !src) {
        return dst;
    }
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    size_t i = 0u;
    for (; i + sizeof(uint64_t) <= n; i += sizeof(uint64_t)) {
        uint64_t word = 0ULL;
        __builtin_memcpy(&word, s + i, sizeof(uint64_t));
        uint64_t *aligned_dst = (uint64_t *)(void *)(d + i);
        __builtin_nontemporal_store(word, aligned_dst);
    }
    for (; i < n; ++i) {
        d[i] = s[i];
    }
    return dst;
}

static inline int sys0_memcmp(const void *s1, const void *s2, size_t n) {
    if (!s1 || !s2) {
        return 0;
    }
    const uint8_t *a = (const uint8_t *)s1;
    const uint8_t *b = (const uint8_t *)s2;
    for (size_t i = 0u; i < n; ++i) {
        if (a[i] != b[i]) {
            return (int)a[i] - (int)b[i];
        }
    }
    return 0;
}

// --- Boot Capability Seal & Kind Tags -------------------------------------

#define SYS0_CAP_BOOT_SEAL   0x56434150554E4931ULL  /* "VCAPUNI1" */
#define SYS0_CAP_KIND_CORE   1u
#define SYS0_CAP_KIND_ARENA  2u
#define SYS0_CAP_KIND_MAP    3u

// --- Pinned Core Set Capability (vcore_set) -------------------------------

struct __sys0_core_set_payload {
    uint64_t seal;
    uint64_t mask;       // Bitmask of pinned logical cores (bits 0..63)
    uint32_t kind;       // SYS0_CAP_KIND_CORE
    uint32_t numa_node;  // Preferred NUMA node
};

typedef struct __attribute__((annotate("objc_opaque_cap"))) {
    struct __sys0_core_set_payload payload_DoNotAccessDirectly;
} vcore_set;

// Reserve/pin a logical core set at boot (@cold @io only).
// Freestanding fallback records the logical affinity mask deterministically
// without host sched_setaffinity / POSIX calls.
veriObjC(cold, effect_io)
static inline vcore_set sys0_boot_reserve_cores(uint64_t core_mask, uint32_t numa_node) {
    vcore_set empty = { { 0ULL, 0ULL, 0u, 0u } };
    if (core_mask == 0ULL) {
        return empty;
    }
    vcore_set cap = { {
        .seal      = SYS0_CAP_BOOT_SEAL,
        .mask      = core_mask,
        .kind      = SYS0_CAP_KIND_CORE,
        .numa_node = numa_node
    } };
    return cap;
}

static inline bool sys0_core_set_is_valid(vcore_set cs) {
    return cs.payload_DoNotAccessDirectly.seal == SYS0_CAP_BOOT_SEAL &&
           cs.payload_DoNotAccessDirectly.kind == SYS0_CAP_KIND_CORE &&
           cs.payload_DoNotAccessDirectly.mask != 0ULL;
}

static inline bool sys0_core_set_contains(vcore_set cs, uint32_t core_id) {
    if (!sys0_core_set_is_valid(cs) || core_id >= 64u) {
        return false;
    }
    return (cs.payload_DoNotAccessDirectly.mask & (1ULL << core_id)) != 0ULL;
}

static inline uint32_t sys0_core_set_count(vcore_set cs) {
    if (!sys0_core_set_is_valid(cs)) {
        return 0u;
    }
    return (uint32_t)__builtin_popcountll(cs.payload_DoNotAccessDirectly.mask);
}

static inline uint64_t sys0_core_set_mask(vcore_set cs) {
    if (!sys0_core_set_is_valid(cs)) {
        return 0ULL;
    }
    return cs.payload_DoNotAccessDirectly.mask;
}

static inline uint32_t sys0_core_set_numa_node(vcore_set cs) {
    if (!sys0_core_set_is_valid(cs)) {
        return 0u;
    }
    return cs.payload_DoNotAccessDirectly.numa_node;
}

// --- Statically Reserved Arena Capability (varena_cap) --------------------

#define SYS0_ARENA_FLAG_NONE          0u
#define SYS0_ARENA_FLAG_FREESTANDING  (1u << 0)
#define SYS0_ARENA_FLAG_PINNED        (1u << 1)

struct __sys0_arena_cap_payload {
    uint64_t seal;
    uint32_t kind;   // SYS0_CAP_KIND_ARENA
    uint32_t flags;  // SYS0_ARENA_FLAG_*
    void    *base;   // Static / reserved backing buffer
    size_t   size;   // Capacity in bytes
};

typedef struct __attribute__((annotate("objc_opaque_cap"))) {
    struct __sys0_arena_cap_payload payload_DoNotAccessDirectly;
} varena_cap;

// Reserve a statically allocated memory region as an opaque arena capability
// (@cold @io boot-only). Sets SYS0_ARENA_FLAG_FREESTANDING so CI binds cleanly
// onto a deterministic veriobjc_stack backing.
veriObjC(cold, effect_io)
static inline varena_cap sys0_boot_reserve_arena(
    void    *static_buf,
    size_t   size_bytes,
    uint32_t flags
) {
    varena_cap empty = { { 0ULL, 0u, 0u, NULL, 0u } };
    if (!static_buf || size_bytes == 0u) {
        return empty;
    }
    varena_cap cap = { {
        .seal  = SYS0_CAP_BOOT_SEAL,
        .kind  = SYS0_CAP_KIND_ARENA,
        .flags = flags | SYS0_ARENA_FLAG_FREESTANDING,
        .base  = static_buf,
        .size  = size_bytes
    } };
    return cap;
}

static inline bool sys0_arena_cap_is_valid(varena_cap cap) {
    return cap.payload_DoNotAccessDirectly.seal == SYS0_CAP_BOOT_SEAL &&
           cap.payload_DoNotAccessDirectly.kind == SYS0_CAP_KIND_ARENA &&
           cap.payload_DoNotAccessDirectly.base != NULL &&
           cap.payload_DoNotAccessDirectly.size > 0u;
}

static inline size_t sys0_arena_cap_size(varena_cap cap) {
    if (!sys0_arena_cap_is_valid(cap)) {
        return 0u;
    }
    return cap.payload_DoNotAccessDirectly.size;
}

static inline uint32_t sys0_arena_cap_flags(varena_cap cap) {
    if (!sys0_arena_cap_is_valid(cap)) {
        return 0u;
    }
    return cap.payload_DoNotAccessDirectly.flags;
}

// Steady-path & freestanding fallback binder: initializes `out_stack` over
// the boot-reserved arena capability. Zeroes `out_stack` and returns false if
// the capability is unsealed/forged or invalid.
static inline bool sys0_arena_cap_bind_stack(
    varena_cap             cap,
    struct veriobjc_stack *out_stack
) {
    if (!out_stack) {
        return false;
    }
    if (!sys0_arena_cap_is_valid(cap)) {
        veriobjc_stack_init(out_stack, NULL, 0u);
        return false;
    }
    veriobjc_stack_init(
        out_stack,
        cap.payload_DoNotAccessDirectly.base,
        cap.payload_DoNotAccessDirectly.size
    );
    return true;
}

#ifdef __cplusplus
}
#endif
