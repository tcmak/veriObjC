// valid_objc_partition_dynamic_spawn.m — Dual-Direction Ban Corpus (Task 7e.5)
// Valid Objective-C under stock Clang 23 (-Werror clean); rejected by VeriObjCPlugin
// because dynamic runtime thread spawning (`pthread_create`) is banned on VeriObjC paths.

#include "veriobjc_runtime.h"
#include <vstd/partition.h>

typedef unsigned long corpus_pthread_t;
extern int pthread_create(corpus_pthread_t *t, const void *a, void *(*fn)(void *), void *arg);

static void *corpus_worker_fn(void *arg) { return arg; }

int corpus_illegal_partition_spawn(void *arg) {
    corpus_pthread_t tid;
    return pthread_create(&tid, NULL, corpus_worker_fn, arg);
}
