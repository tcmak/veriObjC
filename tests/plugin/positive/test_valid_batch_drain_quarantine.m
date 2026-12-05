// test_valid_batch_drain_quarantine.m — Task 7e.4 Positive Plugin Test
#include "veriobjc_runtime.h"
#include <vstd/batch.h>

struct __attribute__((annotate("objc_flat"))) audit_req_t {
    uint32_t order_id;
};

struct __attribute__((annotate("objc_flat"))) audit_ack_t {
    uint32_t order_id;
    uint32_t ok;
};

vbatch_exchange_def(AuditBatchEx4, struct audit_req_t, struct audit_ack_t, 4);

static bool handle_audit_item(const void *req_raw, void *resp_raw, void *ctx) {
    (void)ctx;
    const struct audit_req_t *r = (const struct audit_req_t *)req_raw;
    struct audit_ack_t *a = (struct audit_ack_t *)resp_raw;
    a->order_id = r->order_id;
    a->ok = 1u;
    return true;
}

veriobjc_nolatency
vbatch_status_t steady_submit_and_poll(AuditBatchEx4 *ex, uint32_t id, uint32_t *out_acks) {
    struct audit_req_t req = { id };
    vbatch_status_t rc = vbatch_submit_steady(ex, req);
    if (rc != VBATCH_OK) {
        return rc;
    }
    struct audit_ack_t acks[4];
    return vbatch_poll_completions_steady(ex, acks, 4u, out_acks);
}

veriobjc_cold veriobjc_effect_io veriobjc_effect_blocking
vbatch_status_t cold_worker_drain_once(AuditBatchEx4 *ex, uint32_t *out_done) {
    return vbatch_cold_drain_batch(ex, 4u, handle_audit_item, NULL, NULL, NULL, out_done);
}
