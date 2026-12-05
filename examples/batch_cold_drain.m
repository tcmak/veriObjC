// batch_cold_drain.m — Task 7e.4 Positive Example (<vstd/batch.h>)
// Demonstrates steady `@nolatency` non-blocking SPSC work submission + completion
// polling paired with a `@cold @io @blocking` quarantined batch drain worker.

#include "veriobjc_runtime.h"
#include <vstd/batch.h>

struct __attribute__((annotate("objc_flat"))) log_req_t {
    uint32_t seq;
    uint32_t notional;
};

struct __attribute__((annotate("objc_flat"))) log_ack_t {
    uint32_t seq;
    uint32_t persisted_notional;
};

vbatch_exchange_def(LogBatchEx4, struct log_req_t, struct log_ack_t, 4);

static bool persist_log_entry(const void *req_raw, void *ack_raw, void *ctx) {
    (void)ctx;
    const struct log_req_t *req = (const struct log_req_t *)req_raw;
    struct log_ack_t *ack = (struct log_ack_t *)ack_raw;
    ack->seq = req->seq;
    ack->persisted_notional = req->notional;
    return true;
}

veriobjc_nolatency
static vbatch_status_t steady_post_log(LogBatchEx4 *ex, uint32_t seq, uint32_t notional) {
    struct log_req_t r = { seq, notional };
    return vbatch_submit_steady(ex, r);
}

veriobjc_nolatency
static vbatch_status_t steady_collect_acks(LogBatchEx4 *ex, struct log_ack_t *out, uint32_t *out_n) {
    return vbatch_poll_completions_steady(ex, out, 4u, out_n);
}

veriobjc_cold veriobjc_effect_io veriobjc_effect_blocking
vbatch_status_t run_batch_cold_drain_demo(void) {
    LogBatchEx4 ex;
    if (vbatch_exchange_init(&ex) != VBATCH_OK) {
        return VBATCH_ERR_INVALID_ARG;
    }
    if (steady_post_log(&ex, 1u, 500u) != VBATCH_OK ||
        steady_post_log(&ex, 2u, 700u) != VBATCH_OK) {
        return VBATCH_ERR_QUEUE_FULL;
    }
    uint32_t processed = 0u;
    vbatch_status_t rc = vbatch_cold_drain_batch(&ex, 4u, persist_log_entry, NULL, NULL, NULL, &processed);
    if (rc != VBATCH_OK || processed != 2u) {
        return VBATCH_ERR_HANDLER_FAILED;
    }
    struct log_ack_t acks[4];
    uint32_t drained = 0u;
    rc = steady_collect_acks(&ex, acks, &drained);
    if (rc != VBATCH_OK || drained != 2u || (acks[0].persisted_notional + acks[1].persisted_notional) != 1200u) {
        return VBATCH_ERR_INVALID_ARG;
    }
    return VBATCH_OK;
}

#ifdef VERIOBJC_EXAMPLE_MAIN
int main(void) {
    return (run_batch_cold_drain_demo() == VBATCH_OK) ? 0 : 1;
}
#endif
