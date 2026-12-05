// test_banned_batch_wait_in_steady.m — Task 7e.4 Negative Plugin Test
// Calling `@cold @io @blocking` `vbatch_cold_drain_batch` on a `@nolatency`
// steady path violates the boot/cold quarantine barrier.
#include "veriobjc_runtime.h"
#include <vstd/batch.h>

struct __attribute__((annotate("objc_flat"))) b_req { uint32_t x; };
struct __attribute__((annotate("objc_flat"))) b_ack { uint32_t y; };

vbatch_exchange_def(SteadyBadEx, struct b_req, struct b_ack, 4);

static bool noop_handler(const void *r, void *a, void *c) {
    (void)r; (void)a; (void)c;
    return true;
}

veriobjc_nolatency
vbatch_status_t illegal_drain_in_steady(SteadyBadEx *ex) {
    return vbatch_cold_drain_batch(ex, 4u, noop_handler, NULL, NULL, NULL, NULL);
}
