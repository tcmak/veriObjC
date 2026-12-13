#pragma once
#include "veriobjc_runtime.h"
#include <vstd/pad.h>

#ifdef __cplusplus
extern "C" {
#endif

// ---------------------------------------------------------------------------
// @vstd-header: <vstd/partition.h>
// @vstd-purpose: Skip-ahead counter PRNG (`vdet_rng_at`), disjoint worker index slicing, and cache-line-isolated `veriobjc_partitioned` output tables (`VOBJC-MEM-030`).
// @vstd-tier: Stable
// @vstd-errors: Tier 2 (multi-failure slicing/serialization): `vpartition_compute_slice` and `vpartition_serialize_vobj` return `vpartition_status_t`; pure `vdet_rng_*` streams are total.
// @vstd-example-begin
// #include <veriobjc_runtime.h>
// #include <vstd/partition.h>
//
// vpartition_table_def(LaneSums2, uint64_t, 2);
//
// static bool run_two_lane_partition(LaneSums2 *tbl) {
//     for (uint32_t w = 0u; w < 2u; ++w) {
//         struct vpartition_slice sl;
//         if (vpartition_compute_slice(8u, 2u, w, &sl) != VPARTITION_OK) { return false; }
//         uint64_t acc = 0ULL;
//         for (uint32_t i = 0u; i < sl.item_count; ++i) {
//             acc += (vdet_rng_at(42ULL, sl.start_index + i) & 0xFFULL);
//         }
//         tbl->lanes[w].value = acc;
//     }
//     return true;
// }
// @vstd-example-end
// ---------------------------------------------------------------------------

#ifdef __cplusplus
#define VPARTITION_STATIC_ASSERT(cond, msg) static_assert((cond), msg)
#else
#define VPARTITION_STATIC_ASSERT(cond, msg) _Static_assert((cond), msg)
#endif

/// Named status codes for worker slice calculation and canonical `VOBJ v1` partition table serialization.
typedef enum : uint32_t {
    VPARTITION_OK                   = 0u,
    VPARTITION_ERR_INVALID_ARG      = 1u,
    VPARTITION_ERR_BUFFER_TOO_SMALL = 2u
} vpartition_status_t;

/// Half-open `[start_index, start_index + item_count)` work assignment for a single partitioned worker.
struct vpartition_slice {
    uint32_t start_index;
    uint32_t item_count;
};

VPARTITION_STATIC_ASSERT(sizeof(struct vpartition_slice) == 8u,
                         "vpartition_slice must have zero implicit padding");

/// Pure `O(1)` SplitMix64 counter-based skip-ahead random sample for `(seed, global_idx)` with zero shared state.
static inline uint64_t vdet_rng_at(uint64_t seed, uint64_t global_idx) {
    uint64_t z = seed + (global_idx + 1ULL) * 0x9E3779B97F4A7C15ULL;
    z = (z ^ (z >> 30u)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27u)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31u);
}

/// Computes `vdet_rng_at` at `global_idx = worker_id * items_per_worker + local_idx` for fixed-stride worker loops.
static inline uint64_t vdet_rng_worker_item(
    uint64_t seed,
    uint32_t worker_id,
    uint32_t items_per_worker,
    uint32_t local_idx
) {
    uint64_t global_idx = (uint64_t)worker_id * (uint64_t)items_per_worker + (uint64_t)local_idx;
    return vdet_rng_at(seed, global_idx);
}

/// Deterministically partitions `[0, total_items)` across `num_workers` and writes `worker_id`'s slice into `*out_slice`.
static inline vpartition_status_t vpartition_compute_slice(
    uint32_t total_items,
    uint32_t num_workers,
    uint32_t worker_id,
    struct vpartition_slice *out_slice
) {
    if (!out_slice || num_workers == 0u || worker_id >= num_workers) {
        return VPARTITION_ERR_INVALID_ARG;
    }
    uint32_t base = total_items / num_workers;
    uint32_t rem  = total_items % num_workers;
    uint32_t extra_before = (worker_id < rem) ? worker_id : rem;
    uint32_t count = base + ((worker_id < rem) ? 1u : 0u);
    out_slice->start_index = worker_id * base + extra_before;
    out_slice->item_count  = count;
    return VPARTITION_OK;
}

/// Defines a `veriobjc_partitioned` output table with `NumWorkers` 64-byte cache-line-isolated `ResultType` lanes (`VOBJC-MEM-030`).
#define vpartition_table_def(Name, ResultType, NumWorkers) \
    VPARTITION_STATIC_ASSERT((NumWorkers) >= 1u, #Name ": NumWorkers must be >= 1"); \
    vcacheline_slot_def(VERIOBJC_CONCAT(Name, _Slot), ResultType); \
    typedef struct veriobjc_partitioned Name { \
        VERIOBJC_CONCAT(Name, _Slot) lanes[NumWorkers]; \
    } Name

static inline vpartition_status_t vpartition_serialize_vobj_raw_(
    const void *table_raw,
    size_t lane_stride,
    size_t value_off,
    size_t elem_size,
    uint32_t num_workers,
    void *packed_scratch,
    uint16_t type_tag,
    void *out_vobj_buf,
    size_t out_cap,
    size_t *out_written
) {
    if (!table_raw || !packed_scratch || !out_vobj_buf) {
        return VPARTITION_ERR_INVALID_ARG;
    }
    const uint8_t *tbase = (const uint8_t *)table_raw;
    uint8_t *pbase = (uint8_t *)packed_scratch;
    for (uint32_t w = 0u; w < num_workers; ++w) {
        const uint8_t *src = tbase + (size_t)w * lane_stride + value_off;
        __builtin_memcpy(pbase + (size_t)w * elem_size, src, elem_size);
    }

    size_t written = veriobjc_to_bytes(
        packed_scratch, (uint32_t)elem_size, num_workers, type_tag, out_vobj_buf, out_cap);
    if (written == 0u) {
        return VPARTITION_ERR_BUFFER_TOO_SMALL;
    }
    if (out_written) {
        *out_written = written;
    }
    return VPARTITION_OK;
}

/// Gathers all worker lanes in canonical order `0 .. NumWorkers - 1` into a bit-exact `VOBJ v1` frame.
#define vpartition_serialize_vobj(table_ptr, packed_scratch_ptr, type_tag, out_vobj_buf, out_cap, out_written_ptr) \
    vpartition_serialize_vobj_raw_( \
        (const void *)(table_ptr), \
        sizeof((table_ptr)->lanes[0]), \
        __builtin_offsetof(__typeof__((table_ptr)->lanes[0]), value), \
        sizeof((table_ptr)->lanes[0].value), \
        (uint32_t)(sizeof((table_ptr)->lanes) / sizeof((table_ptr)->lanes[0])), \
        (void *)(packed_scratch_ptr), \
        (uint16_t)(type_tag), \
        (out_vobj_buf), (out_cap), (out_written_ptr))

#ifdef __cplusplus
}
#endif
