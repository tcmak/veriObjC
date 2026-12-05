// valid_objc_batch_wait_in_steady.m — Dual-Direction Ban Corpus (Task 7e.4)
// Valid Objective-C under stock Clang 23 (-Werror clean); rejected by VeriObjCPlugin
// because `@cold` `vbatch_cold_drain_batch` is invoked from a `@nolatency` function.

#include "veriobjc_runtime.h"
#include <vstd/batch.h>

struct __attribute__((annotate("objc_flat"))) corpus_breq { uint32_t id; };
struct __attribute__((annotate("objc_flat"))) corpus_back { uint32_t id; };

vbatch_exchange_def(CorpusBatchEx, struct corpus_breq, struct corpus_back, 4);

static bool corpus_bhandler(const void *r, void *a, void *c) {
    (void)r; (void)a; (void)c;
    return true;
}

__attribute__((annotate("objc_nolatency")))
vbatch_status_t corpus_illegal_cold_drain_in_steady(CorpusBatchEx *ex) {
    return vbatch_cold_drain_batch(ex, 4u, corpus_bhandler, NULL, NULL, NULL, NULL);
}
