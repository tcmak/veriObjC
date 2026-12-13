#pragma once
#include "veriobjc_runtime.h"

#ifdef __cplusplus
extern "C" {
#endif

// ---------------------------------------------------------------------------
// @vstd-header: <vstd/hash.h>
// @vstd-purpose: Open-addressing inline power-of-two flat hash table (`vhash_flat_def`) with a compile-time 75% load-factor ceiling (`VOBJC-MEM-018`).
// @vstd-tier: Stable
// @vstd-errors: Tier 1 (total primitives): `vhash_flat_insert_u64` returns `bool` (`false` if 75% load ceiling reached); `vhash_flat_find_u64` returns `_Nullable` `int32_t *` (`NULL` if absent).
// @vstd-example-begin
// #include <veriobjc_runtime.h>
// #include <vstd/hash.h>
//
// vhash_flat_def(OrderLookup8, uint64_t, int32_t, 8);
//
// veriObjC(nolatency)
// static int32_t lookup_order_qty(uint64_t order_id) {
//     OrderLookup8 tbl;
//     vhash_flat_init(&tbl);
//     if (!vhash_flat_insert_u64(&tbl, 1001ULL, 50)) {
//         return 0;
//     }
//     int32_t *qty = vhash_flat_find_u64(&tbl, order_id);
//     return qty ? *qty : 0;
// }
// @vstd-example-end
// ---------------------------------------------------------------------------

/// Defines a flat open-addressing hash table with power-of-two capacity `CapPow2 <= 64` and 75% static load ceiling (`VOBJC-MEM-018`).
#define vhash_flat_def(HashName, KeyType, ValType, CapPow2) \
    typedef struct __attribute__((annotate("objc_vhash_flat:" #CapPow2), annotate("objc_flat"))) { \
        uint64_t occupied_mask; \
        uint32_t count; \
        uint32_t cap; \
        KeyType  keys[CapPow2]; \
        ValType  vals[CapPow2]; \
    } HashName

static inline void __vhash_flat_init_raw(
    void *map_obj,
    uint64_t *mask_ptr,
    uint32_t *count_ptr,
    uint32_t *cap_ptr,
    uint32_t cap_val
) {
    if (!map_obj) {
        return;
    }
    *mask_ptr = 0ULL;
    *count_ptr = 0u;
    *cap_ptr = cap_val;
}

static inline uint32_t __vhash_slot_u64(uint64_t key, uint32_t cap_mask) {
    return (uint32_t)(key & (uint64_t)cap_mask);
}

static inline bool __vhash_flat_insert_u64_i32(
    void *map_obj,
    uint64_t *occupied_mask,
    uint32_t *count_ptr,
    uint32_t cap_val,
    uint64_t *keys,
    int32_t *vals,
    uint64_t key,
    int32_t val
) {
    if (!map_obj) {
        return false;
    }
    uint32_t mask = cap_val - 1u;
    uint32_t max_load = (cap_val * 3u) >> 2u;

    for (uint32_t slot = __vhash_slot_u64(key, mask);; slot = (slot + 1u) & mask) {
        uint64_t bit = 1ULL << slot;
        if ((*occupied_mask & bit) == 0ULL) {
            if (*count_ptr >= max_load) {
                return false;
            }
            *occupied_mask |= bit;
            keys[slot] = key;
            vals[slot] = val;
            (*count_ptr)++;
            return true;
        }
        if (keys[slot] == key) {
            vals[slot] = val;
            return true;
        }
    }
}

static inline int32_t *__vhash_flat_find_u64_i32(
    void *map_obj,
    uint64_t occupied_mask,
    uint32_t cap_val,
    const uint64_t *keys,
    int32_t *vals,
    uint64_t key
) {
    if (!map_obj) {
        return NULL;
    }
    uint32_t mask = cap_val - 1u;

    for (uint32_t slot = __vhash_slot_u64(key, mask);; slot = (slot + 1u) & mask) {
        uint64_t bit = 1ULL << slot;
        if ((occupied_mask & bit) == 0ULL) {
            return NULL;
        }
        if (keys[slot] == key) {
            return &vals[slot];
        }
    }
}

/// Clears `map_ptr`'s 64-bit occupancy bitmap and initializes its static power-of-two capacity.
#define vhash_flat_init(map_ptr) \
    __vhash_flat_init_raw( \
        (map_ptr), \
        (map_ptr) ? &(map_ptr)->occupied_mask : (uint64_t *)NULL, \
        (map_ptr) ? &(map_ptr)->count : (uint32_t *)NULL, \
        (map_ptr) ? &(map_ptr)->cap : (uint32_t *)NULL, \
        (uint32_t)(sizeof((map_ptr)->keys) / sizeof((map_ptr)->keys[0])))

/// Inserts or updates `(key_val, val_item)` via linear probing, returning `false` if the 75% load ceiling would be exceeded.
#define vhash_flat_insert_u64(map_ptr, key_val, val_item) \
    __vhash_flat_insert_u64_i32( \
        (map_ptr), \
        (map_ptr) ? &(map_ptr)->occupied_mask : (uint64_t *)NULL, \
        (map_ptr) ? &(map_ptr)->count : (uint32_t *)NULL, \
        (map_ptr) ? (map_ptr)->cap : 0u, \
        (map_ptr) ? (map_ptr)->keys : (uint64_t *)NULL, \
        (map_ptr) ? (map_ptr)->vals : (int32_t *)NULL, \
        (uint64_t)(key_val), \
        (int32_t)(val_item))

/// Looks up `key_val` in `map_ptr`, returning a `_Nullable` `int32_t *` to its value slot or `NULL` if missing.
#define vhash_flat_find_u64(map_ptr, key_val) \
    __vhash_flat_find_u64_i32( \
        (map_ptr), \
        (map_ptr) ? (map_ptr)->occupied_mask : 0ULL, \
        (map_ptr) ? (map_ptr)->cap : 0u, \
        (map_ptr) ? (map_ptr)->keys : (const uint64_t *)NULL, \
        (map_ptr) ? (map_ptr)->vals : (int32_t *)NULL, \
        (uint64_t)(key_val))

#ifdef __cplusplus
}
#endif
