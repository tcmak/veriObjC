// valid_objc_unpadded_partitioned_struct.m — Dual-Direction Ban Corpus (Task 7e.2)
// Valid Objective-C under stock Clang 23 (-Werror clean); rejected by VeriObjCPlugin
// because per-worker array elements (`uint64_t[4]`) share a single 64-byte cache line.

#include "veriobjc_runtime.h"
#include <vstd/pad.h>

struct veriobjc_partitioned CorpusFalseSharingTable {
    uint64_t worker_counters[4];
};

uint64_t corpus_read_unpadded_worker(const struct CorpusFalseSharingTable *t, uint32_t idx) {
    return t->worker_counters[idx & 3u];
}
