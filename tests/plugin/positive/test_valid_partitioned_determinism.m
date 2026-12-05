// test_valid_partitioned_determinism.m — Task 7e.5 Positive Plugin Test
#include "veriobjc_runtime.h"
#include <vstd/partition.h>

struct __attribute__((annotate("objc_flat"))) lane_digest_t {
    uint64_t acc;
    uint64_t count;
};

vpartition_table_def(DetLaneTable4, struct lane_digest_t, 4);

veriobjc_nolatency
void steady_eval_partition_worker(
    uint64_t seed,
    uint32_t total_items,
    uint32_t worker_id,
    struct veriobjc_stack *disjoint_arena,
    DetLaneTable4 *table
) {
    struct vpartition_slice sl;
    if (vpartition_compute_slice(total_items, 4u, worker_id, &sl) != VPARTITION_OK) {
        return;
    }
    uint64_t sum = 0ULL;
    for (uint32_t i = 0u; i < sl.item_count; ++i) {
        VERIOBJC_SCOPED_STACK(disjoint_arena);
        uint64_t *tmp = (uint64_t *)veriobjc_stack_alloc(disjoint_arena, sizeof(uint64_t));
        if (tmp) {
            *tmp = vdet_rng_at(seed, (uint64_t)(sl.start_index + i)) & 0xFFFFULL;
            sum += *tmp;
        }
    }
    uint32_t lane = worker_id & 3u;
    table->lanes[lane].value.acc = sum;
    table->lanes[lane].value.count = (uint64_t)sl.item_count;
}
