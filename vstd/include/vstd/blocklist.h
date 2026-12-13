#pragma once
#include "veriobjc_runtime.h"

#ifdef __cplusplus
extern "C" {
#endif

// ---------------------------------------------------------------------------
// @vstd-header: <vstd/blocklist.h>
// @vstd-purpose: Pointer-stable segmented arena blocklist (`vblocklist_def`) with `O(1)` shift/mask indexing and CFG-checked LIFO `mark`/`rewind` (`VOBJC-MEM-027`..`029`).
// @vstd-tier: Stable
// @vstd-errors: Tier 2 (multi-failure lifecycle + Tier 1 slot accessors): `vblocklist_init` and `vblocklist_rewind` return `vblocklist_status_t`; `vblocklist_push`/`push_slot`/`at` return `bool` or `_Nullable` slot pointers.
// @vstd-example-begin
// #include <veriobjc_runtime.h>
// #include <vstd/blocklist.h>
//
// vblocklist_def(OrderTape4x2, uint32_t, 4, 2);
//
// static uint32_t stage_and_rewind_tape(struct veriobjc_stack *arena) {
//     VERIOBJC_SCOPED_STACK(arena);
//     OrderTape4x2 tape;
//     if (vblocklist_init(&tape, arena) != VBLOCKLIST_OK) { return 0u; }
//     vblocklist_mark_t m = vblocklist_mark(&tape);
//     (void)vblocklist_push(&tape, 42u);
//     uint32_t *slot = vblocklist_at(&tape, 0u);
//     uint32_t val = slot ? *slot : 0u;
//     (void)vblocklist_rewind(&tape, m);
//     return val;
// }
// @vstd-example-end
// ---------------------------------------------------------------------------

#ifdef __cplusplus
#define VBLOCKLIST_STATIC_ASSERT(cond, msg) static_assert((cond), msg)
#else
#define VBLOCKLIST_STATIC_ASSERT(cond, msg) _Static_assert((cond), msg)
#endif

/// Named status codes for `vblocklist` initialization, capacity/arena exhaustion, and LIFO mark validation.
typedef enum : uint32_t {
    VBLOCKLIST_OK                = 0u,
    VBLOCKLIST_ERR_INVALID_ARG   = 1u,
    VBLOCKLIST_ERR_CAPACITY_FULL = 2u,
    VBLOCKLIST_ERR_ARENA_OOM     = 3u,
    VBLOCKLIST_ERR_BAD_MARK      = 4u
} vblocklist_status_t;

/// 24-byte checkpoint token capturing `count`, `allocated_blocks`, and `arena->top` for `O(1)` LIFO `vblocklist_rewind`.
typedef struct {
    uint32_t count;
    uint32_t allocated_blocks;
    uint8_t *arena_mark;
    uint32_t valid;
    uint32_t reserved_pad;
} vblocklist_mark_t;

VBLOCKLIST_STATIC_ASSERT(sizeof(vblocklist_mark_t) == 24u,
                         "vblocklist_mark_t must have zero implicit padding");

/// 32-byte header state shared across all `vblocklist_def` segmented containers.
struct vblocklist_core {
    struct veriobjc_stack *arena;
    uint32_t count;
    uint32_t allocated_blocks;
    uint32_t block_cap;
    uint32_t block_shift;
    uint32_t block_mask;
    uint32_t max_blocks;
};

VBLOCKLIST_STATIC_ASSERT(sizeof(struct vblocklist_core) == 32u,
                         "vblocklist_core must be 32 bytes so blocks[] starts at offset 32");

/// Defines a segmented pointer-stable blocklist with power-of-two `BlockCap` and at most `MaxBlocks` arena segments (`VOBJC-MEM-027`).
#define vblocklist_def(Name, ElemType, BlockCap, MaxBlocks) \
    typedef struct __attribute__((annotate("objc_vblocklist:" #BlockCap ":" #MaxBlocks))) Name { \
        VBLOCKLIST_STATIC_ASSERT((BlockCap) > 0u && (((BlockCap) & ((BlockCap) - 1u)) == 0u), \
                                 "vblocklist BlockCap must be a power of two"); \
        VBLOCKLIST_STATIC_ASSERT((MaxBlocks) > 0u, \
                                 "vblocklist MaxBlocks must be greater than zero"); \
        struct vblocklist_core core; \
        union { \
            ElemType *blocks[MaxBlocks]; \
            uint8_t (*__block_cap_tag)[BlockCap]; \
        }; \
    } Name; \
    VBLOCKLIST_STATIC_ASSERT(__builtin_offsetof(Name, blocks) == sizeof(struct vblocklist_core), \
                             "vblocklist blocks directory must immediately follow vblocklist_core")

static inline vblocklist_status_t __vblocklist_init_raw(
    void *bl_obj,
    struct veriobjc_stack *arena,
    uint32_t block_cap,
    uint32_t max_blocks
) {
    if (!bl_obj || !arena) {
        return VBLOCKLIST_ERR_INVALID_ARG;
    }
    struct vblocklist_core *core = (struct vblocklist_core *)bl_obj;
    void **blocks = (void **)((uint8_t *)bl_obj + sizeof(struct vblocklist_core));

    uint32_t shift = 0u;
    uint32_t tmp = block_cap;
    while (tmp > 1u) {
        tmp >>= 1u;
        shift++;
    }

    core->arena            = arena;
    core->count            = 0u;
    core->allocated_blocks = 0u;
    core->block_cap        = block_cap;
    core->block_shift      = shift;
    core->block_mask       = block_cap - 1u;
    core->max_blocks       = max_blocks;

    for (uint32_t i = 0u; i < max_blocks; ++i) {
        blocks[i] = NULL;
    }
    return VBLOCKLIST_OK;
}

static inline void *__vblocklist_push_slot_raw(void *bl_obj, size_t elem_size) {
    if (!bl_obj) {
        return NULL;
    }
    struct vblocklist_core *core = (struct vblocklist_core *)bl_obj;
    void **blocks = (void **)((uint8_t *)bl_obj + sizeof(struct vblocklist_core));

    uint32_t idx = core->count;
    uint32_t blk_idx = idx >> core->block_shift;
    if (blk_idx >= core->max_blocks) {
        return NULL;
    }

    if (blk_idx == core->allocated_blocks) {
        size_t block_bytes = (size_t)core->block_cap * elem_size;
        void *new_blk = veriobjc_stack_alloc(core->arena, block_bytes);
        if (!new_blk) {
            return NULL;
        }
        blocks[blk_idx] = new_blk;
        core->allocated_blocks = blk_idx + 1u;
    }

    uint32_t in_blk = idx & core->block_mask;
    core->count = idx + 1u;
    return (void *)((uint8_t *)blocks[blk_idx] + (size_t)in_blk * elem_size);
}

static inline bool __vblocklist_push_copy_raw(void *bl_obj, const void *val_ptr, size_t elem_size) {
    void *slot = __vblocklist_push_slot_raw(bl_obj, elem_size);
    if (!slot) {
        return false;
    }
    __builtin_memcpy(slot, val_ptr, elem_size);
    return true;
}

static inline void *__vblocklist_at_raw(const void *bl_obj, size_t elem_size, uint32_t idx) {
    if (!bl_obj) {
        return NULL;
    }
    const struct vblocklist_core *core = (const struct vblocklist_core *)bl_obj;
    void *const *blocks = (void *const *)((const uint8_t *)bl_obj + sizeof(struct vblocklist_core));
    if (idx >= core->count) {
        return NULL;
    }
    uint32_t blk_idx = idx >> core->block_shift;
    uint32_t in_blk  = idx & core->block_mask;
    return (void *)((uint8_t *)blocks[blk_idx] + (size_t)in_blk * elem_size);
}

static inline void *__vblocklist_block_data_raw(const void *bl_obj, uint32_t block_idx) {
    if (!bl_obj) {
        return NULL;
    }
    const struct vblocklist_core *core = (const struct vblocklist_core *)bl_obj;
    void *const *blocks = (void *const *)((const uint8_t *)bl_obj + sizeof(struct vblocklist_core));
    if (block_idx >= core->allocated_blocks) {
        return NULL;
    }
    return blocks[block_idx];
}

static inline size_t __vblocklist_block_len_raw(const void *bl_obj, uint32_t block_idx) {
    if (!bl_obj) {
        return 0u;
    }
    const struct vblocklist_core *core = (const struct vblocklist_core *)bl_obj;
    if (block_idx >= core->allocated_blocks) {
        return 0u;
    }
    uint32_t full_blocks = core->count >> core->block_shift;
    if (block_idx < full_blocks) {
        return (size_t)core->block_cap;
    }
    return (size_t)(core->count & core->block_mask);
}

static inline vblocklist_mark_t __vblocklist_mark_raw(const void *bl_obj) {
    if (!bl_obj) {
        vblocklist_mark_t invalid = { 0u, 0u, NULL, 0u, 0u };
        return invalid;
    }
    const struct vblocklist_core *core = (const struct vblocklist_core *)bl_obj;
    vblocklist_mark_t m = {
        .count            = core->count,
        .allocated_blocks = core->allocated_blocks,
        .arena_mark       = core->arena->top,
        .valid            = 1u,
        .reserved_pad     = 0u
    };
    return m;
}

static inline vblocklist_status_t __vblocklist_rewind_raw(void *bl_obj, vblocklist_mark_t mark) {
    if (!bl_obj) {
        return VBLOCKLIST_ERR_INVALID_ARG;
    }
    struct vblocklist_core *core = (struct vblocklist_core *)bl_obj;
    if (!core->arena) {
        return VBLOCKLIST_ERR_INVALID_ARG;
    }
    if (mark.valid == 0u ||
        mark.count > core->count ||
        mark.allocated_blocks > core->allocated_blocks ||
        mark.arena_mark < core->arena->base ||
        mark.arena_mark > core->arena->top) {
        return VBLOCKLIST_ERR_BAD_MARK;
    }
    core->count            = mark.count;
    core->allocated_blocks = mark.allocated_blocks;
    veriobjc_stack_reset(core->arena, mark.arena_mark);
    return VBLOCKLIST_OK;
}

static inline uint32_t __vblocklist_len_raw(const void *bl_obj) {
    if (!bl_obj) {
        return 0u;
    }
    return ((const struct vblocklist_core *)bl_obj)->count;
}

static inline uint32_t __vblocklist_cap_raw(const void *bl_obj) {
    if (!bl_obj) {
        return 0u;
    }
    const struct vblocklist_core *core = (const struct vblocklist_core *)bl_obj;
    return core->block_cap * core->max_blocks;
}

static inline uint32_t __vblocklist_allocated_blocks_raw(const void *bl_obj) {
    if (!bl_obj) {
        return 0u;
    }
    return ((const struct vblocklist_core *)bl_obj)->allocated_blocks;
}

#ifdef __cplusplus
#define __vblocklist_val_ptr(ElemType, val) (&static_cast<const ElemType &>(val))
#else
#define __vblocklist_val_ptr(ElemType, val) ((const void *)(const ElemType[1]){ (val) })
#endif

/// Binds `bl_ptr` to backing `arena_ptr` with zero allocated blocks, returning `vblocklist_status_t`.
#define vblocklist_init(bl_ptr, arena_ptr) \
    __vblocklist_init_raw( \
        (void *)(bl_ptr), \
        (arena_ptr), \
        (uint32_t)sizeof(*(bl_ptr)->__block_cap_tag), \
        (uint32_t)(sizeof((bl_ptr)->blocks) / sizeof((bl_ptr)->blocks[0])))

/// Reserves the next element slot (bumping a new block on `arena` if needed) and returns a `_Nullable` stable pointer.
#define vblocklist_push_slot(bl_ptr) \
    ((__typeof__((bl_ptr)->blocks[0]))__vblocklist_push_slot_raw( \
        (void *)(bl_ptr), sizeof(*(bl_ptr)->blocks[0])))

/// Copies `val` into the next segmented slot, returning `false` if `BlockCap * MaxBlocks` or `arena` is full (`VOBJC-MEM-027`).
#define vblocklist_push(bl_ptr, val) \
    __vblocklist_push_copy_raw( \
        (void *)(bl_ptr), \
        __vblocklist_val_ptr(__typeof__(*(bl_ptr)->blocks[0]), (val)), \
        sizeof(*(bl_ptr)->blocks[0]))

/// Returns a `_Nullable` stable pointer to element `idx` via `O(1)` shift/mask lookup (`NULL` if `idx >= count`).
#define vblocklist_at(bl_ptr, idx) \
    ((__typeof__((bl_ptr)->blocks[0]))__vblocklist_at_raw( \
        (const void *)(bl_ptr), sizeof(*(bl_ptr)->blocks[0]), (uint32_t)(idx)))

/// Returns the `_Nullable` base pointer of contiguous segment `block_idx` (`NULL` if unallocated).
#define vblocklist_block_data(bl_ptr, block_idx) \
    ((__typeof__((bl_ptr)->blocks[0]))__vblocklist_block_data_raw( \
        (const void *)(bl_ptr), (uint32_t)(block_idx)))

/// Returns the populated element count within segment `block_idx` (`0` if unallocated).
#define vblocklist_block_len(bl_ptr, block_idx) \
    __vblocklist_block_len_raw((const void *)(bl_ptr), (uint32_t)(block_idx))

/// Captures an `O(1)` LIFO checkpoint `vblocklist_mark_t` of `bl_ptr` and its backing `arena->top`.
#define vblocklist_mark(bl_ptr) \
    __vblocklist_mark_raw((const void *)(bl_ptr))

/// Rewinds `bl_ptr` and its backing `arena` to `mark_val` (`VOBJC-MEM-028` invalidates derived pointers, `VOBJC-MEM-029` enforces LIFO order).
#define vblocklist_rewind(bl_ptr, mark_val) \
    __vblocklist_rewind_raw((void *)(bl_ptr), (mark_val))

/// Returns the current total number of elements stored across all segments of `bl_ptr`.
#define vblocklist_len(bl_ptr) \
    __vblocklist_len_raw((const void *)(bl_ptr))

/// Returns the maximum capacity (`BlockCap * MaxBlocks`) of `bl_ptr`.
#define vblocklist_cap(bl_ptr) \
    __vblocklist_cap_raw((const void *)(bl_ptr))

/// Returns the number of segments currently allocated from `bl_ptr`'s backing arena.
#define vblocklist_allocated_blocks(bl_ptr) \
    __vblocklist_allocated_blocks_raw((const void *)(bl_ptr))

#ifdef __cplusplus
}
#endif
