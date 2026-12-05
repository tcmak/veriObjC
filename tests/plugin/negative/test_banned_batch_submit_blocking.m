// test_banned_batch_submit_blocking.m — Task 7e.4 Negative Plugin Test
// Steady `@nolatency` batch submitters must remain non-blocking (backpressure
// via VBATCH_ERR_QUEUE_FULL, never OS sleep/blocking wait).
#include "veriobjc_runtime.h"
#include <vstd/batch.h>

extern int usleep(unsigned int usec);

struct __attribute__((annotate("objc_flat"))) s_req { uint32_t v; };
struct __attribute__((annotate("objc_flat"))) s_ack { uint32_t v; };

vbatch_exchange_def(SubmitBadEx, struct s_req, struct s_ack, 4);

veriobjc_nolatency
vbatch_status_t illegal_blocking_retry_on_submit(SubmitBadEx *ex, struct s_req req) {
    vbatch_status_t rc = vbatch_submit_steady(ex, req);
    if (rc == VBATCH_ERR_QUEUE_FULL) {
        (void)usleep(10u);
    }
    return rc;
}
