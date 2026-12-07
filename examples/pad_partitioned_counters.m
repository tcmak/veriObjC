// pad_partitioned_counters.m — Task 7e.2 Positive Example (<vstd/pad.h>)
// Demonstrates mechanical cache-line isolation (`valign_cacheline`,
// `vcacheline_slot_def`, `veriobjc_partitioned`) eliminating cross-worker
// false sharing on per-worker state tables.

#include "veriobjc_runtime.h"
#include <vstd/pad.h>

struct worker_book_stats {
    uint64_t fills;
    uint64_t cancels;
};

vcacheline_slot_def(WorkerStatsSlot, struct worker_book_stats);

struct veriobjc_partitioned PartitionedBookTable4 {
    WorkerStatsSlot lanes[4];
};

veriObjC(nolatency)
bool run_pad_partitioned_demo(void) {
    struct PartitionedBookTable4 table = {};
    if (!vpad_is_cacheline_aligned(&table.lanes[0]) ||
        !vpad_is_cacheline_aligned(&table.lanes[1])) {
        return false;
    }
    for (uint32_t w = 0u; w < 4u; ++w) {
        table.lanes[w].value.fills = (uint64_t)(w + 1u) * 10ULL;
        table.lanes[w].value.cancels = (uint64_t)w;
    }
    uint64_t total_fills = 0ULL;
    for (uint32_t w = 0u; w < 4u; ++w) {
        total_fills += table.lanes[w].value.fills;
    }
    return total_fills == 100ULL;
}

#ifdef VERIOBJC_EXAMPLE_MAIN
int main(void) {
    return run_pad_partitioned_demo() ? 0 : 1;
}
#endif
