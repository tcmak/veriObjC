// test_banned_unpadded_partitioned_struct.m — Task 7e.2 Negative Plugin Test
// Verifies BOTH unpadded scalar sibling fields AND unpadded per-worker array elements
// inside a `veriobjc_partitioned` struct are rejected with Goose-style diagnostics.
#include "veriobjc_runtime.h"
#include <vstd/pad.h>

struct veriobjc_partitioned BadAdjacentScalarPartitions {
    uint64_t worker0_count;
    uint64_t worker1_count;
};

struct veriobjc_partitioned BadUnpaddedWorkerArray {
    valign_cacheline uint64_t workers[4]; // array base is 64B-aligned, but workers[0] & workers[1] are 8B apart!
};
