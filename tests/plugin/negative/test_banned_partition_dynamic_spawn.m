// test_banned_partition_dynamic_spawn.m — Task 7e.5 Negative Plugin Test
// Dynamic runtime thread spawning (`pthread_create`) is banned inside VeriObjC
// paths; parallel worker pools are pinned at boot outside steady kernels.
#include "veriobjc_runtime.h"
#include <vstd/partition.h>

typedef unsigned long sim_pthread_t;
extern int pthread_create(sim_pthread_t *thread, const void *attr, void *(*start_routine)(void *), void *arg);

static void *dummy_worker(void *arg) { return arg; }

int illegal_spawn_worker_on_steady_path(void *ctx) {
    sim_pthread_t t;
    return pthread_create(&t, NULL, dummy_worker, ctx);
}
