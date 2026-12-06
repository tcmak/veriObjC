// test_banned_pipeline_cold_drain_in_steady.m — Task 7b.1 Negative Plugin Test
// Verifies that calling the pipeline's @cold @io @blocking batch drain worker
// from a steady @nolatency feed-handler step is statically rejected (VOBJC-MEM-006).

#include "veriobjc_runtime.h"
#include <vstd/batch.h>

struct __attribute__((annotate("objc_flat"))) pipe_audit_req {
    uint64_t order_id;
    uint32_t lots;
    uint32_t pad;
};

struct __attribute__((annotate("objc_flat"))) pipe_audit_ack {
    uint64_t order_id;
    uint32_t status;
    uint32_t pad;
};

vbatch_exchange_def(PipeAuditBatch4, struct pipe_audit_req, struct pipe_audit_ack, 4);

static bool noop_audit_handler(const void *req, void *resp, void *ctx) {
    (void)req;
    (void)resp;
    (void)ctx;
    return true;
}

veriobjc_cold veriobjc_effect_io veriobjc_effect_blocking
static vbatch_status_t pipeline_cold_audit_drain(PipeAuditBatch4 *ex, uint32_t *out_n) {
    return vbatch_cold_drain_batch(ex, 4u, noop_audit_handler, NULL, NULL, NULL, out_n);
}

veriobjc_nolatency
vbatch_status_t illegal_pipeline_step_drains_cold_batch(PipeAuditBatch4 *ex, uint32_t *out_n) {
    return pipeline_cold_audit_drain(ex, out_n);
}
