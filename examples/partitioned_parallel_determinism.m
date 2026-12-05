// partitioned_parallel_determinism.m — Task 7e.5 Positive Example (<vstd/partition.h>)
// Demonstrates lock-free deterministic input partitioning (`vdet_rng_at`,
// `vpartition_compute_slice`, `vpartition_table_def`) with per-worker disjoint
// `VERIOBJC_SCOPED_STACK` arenas and `VOBJ v1` canonical serialization.

#include "veriobjc_runtime.h"
#include <vstd/partition.h>

struct __attribute__((annotate("objc_flat"))) worker_mc_out {
    uint64_t sum_low16;
    uint64_t evaluated;
};

vpartition_table_def(McPartitionTable4, struct worker_mc_out, 4);

veriobjc_nolatency
static void run_mc_worker_lane(
    uint64_t seed,
    uint32_t total_items,
    uint32_t worker_id,
    uint8_t *arena_mem,
    size_t arena_bytes,
    McPartitionTable4 *table
) {
    struct veriobjc_stack arena;
    veriobjc_stack_init(&arena, arena_mem, arena_bytes);

    struct vpartition_slice sl;
    if (vpartition_compute_slice(total_items, 4u, worker_id, &sl) != VPARTITION_OK) {
        return;
    }
    uint64_t acc = 0ULL;
    for (uint32_t i = 0u; i < sl.item_count; ++i) {
        VERIOBJC_SCOPED_STACK(&arena);
        uint64_t *slot = (uint64_t *)veriobjc_stack_alloc(&arena, sizeof(uint64_t));
        if (slot) {
            *slot = vdet_rng_at(seed, (uint64_t)(sl.start_index + i)) & 0xFFFFULL;
            acc += *slot;
        }
    }
    uint32_t w = worker_id & 3u;
    table->lanes[w].value.sum_low16 = acc;
    table->lanes[w].value.evaluated = (uint64_t)sl.item_count;
}

veriobjc_nolatency
vpartition_status_t run_partitioned_determinism_demo(void) {
    uint8_t arenas[4][128] __attribute__((aligned(64)));
    McPartitionTable4 tbl = {};
    for (uint32_t w = 0u; w < 4u; ++w) {
        run_mc_worker_lane(0x12345678ULL, 64u, w, arenas[w], sizeof(arenas[w]), &tbl);
    }
    struct worker_mc_out packed[4];
    uint8_t vobj_buf[256] __attribute__((aligned(8)));
    size_t written = 0u;
    return vpartition_serialize_vobj(&tbl, packed, 0x4D43u, vobj_buf, sizeof(vobj_buf), &written);
}

#ifdef VERIOBJC_EXAMPLE_MAIN
int main(void) {
    return (run_partitioned_determinism_demo() == VPARTITION_OK) ? 0 : 1;
}
#endif
