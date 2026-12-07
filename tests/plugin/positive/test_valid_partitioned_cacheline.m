// test_valid_partitioned_cacheline.m — Task 7e.2 Positive Plugin Test (<vstd/pad.h>)
#include "veriobjc_runtime.h"
#include <vstd/pad.h>

vcacheline_slot_def(WorkerAccumSlot, uint64_t);

struct veriobjc_partitioned ValidArrayPartitionedState {
    WorkerAccumSlot workers[4];
};

struct veriobjc_partitioned ValidExplicitFieldsPartitioned {
    valign_cacheline uint64_t worker0_fills;
    valign_cacheline uint64_t worker1_fills;
};

veriObjC(nolatency)
uint64_t valid_partitioned_accumulate(struct ValidArrayPartitionedState *st, uint32_t worker_id) {
    uint32_t lane = worker_id & 3u;
    st->workers[lane].value += 1ULL;
    return st->workers[lane].value;
}
