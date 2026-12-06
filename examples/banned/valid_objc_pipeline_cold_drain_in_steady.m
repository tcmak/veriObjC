// valid_objc_pipeline_cold_drain_in_steady.m — Task 7b.1 Dual-Direction Ban Corpus
// Valid stock Objective-C; rejected by VeriObjCPlugin because a @nolatency
// feed-handler step invokes the @cold batch-drain worker across the phase barrier.

#include "veriobjc_runtime.h"
#include <vstd/batch.h>

struct __attribute__((annotate("objc_flat"))) corpus_pipe_req {
    uint64_t order_id;
    uint32_t lots;
    uint32_t pad;
};

struct __attribute__((annotate("objc_flat"))) corpus_pipe_ack {
    uint64_t order_id;
    uint32_t status;
    uint32_t pad;
};

vbatch_exchange_def(CorpusPipeBatch4, struct corpus_pipe_req, struct corpus_pipe_ack, 4);

static bool corpus_audit_handler(const void *req, void *resp, void *ctx) {
    (void)req;
    (void)resp;
    (void)ctx;
    return true;
}

__attribute__((annotate("objc_cold"), annotate("objc_effect_io"), annotate("objc_effect_blocking")))
static vbatch_status_t corpus_pipeline_cold_drain(CorpusPipeBatch4 *ex, uint32_t *out_n) {
    return vbatch_cold_drain_batch(ex, 4u, corpus_audit_handler, NULL, NULL, NULL, out_n);
}

__attribute__((annotate("objc_nolatency")))
vbatch_status_t corpus_steady_step_calls_cold_drain(CorpusPipeBatch4 *ex, uint32_t *out_n) {
    return corpus_pipeline_cold_drain(ex, out_n);
}
