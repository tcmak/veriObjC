#ifndef VERIOBJC_HOST_BATCH_WORKER_H
#define VERIOBJC_HOST_BATCH_WORKER_H

#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "veriobjc_runtime.h"

#if __STDC_HOSTED__
#include <sched.h>
#include <time.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

// ---------------------------------------------------------------------------
// <host/batch_worker.h> — Hosted Cold-Side OS Blocking Wait Helper (Task 7e.4)
// Layer: host (depends on: rt + hosted POSIX <sched.h>/<time.h>; zero vstd/sys0/hw)
//
// Quarantined `@cold @io @blocking` so VeriObjCPlugin statically rejects any
// invocation from steady `@nolatency` or unannotated non-`@cold` code.
// ---------------------------------------------------------------------------

struct rt_batch_os_wait_config {
    uint32_t sleep_ns;
    uint32_t reserved_pad;
    uint64_t wait_calls;
};

__attribute__((annotate("objc_cold"), annotate("objc_effect_io"), annotate("objc_effect_blocking")))
static inline void rt_batch_os_yield_or_sleep_cold(void *wait_ctx) {
    if (!wait_ctx) {
        return;
    }
    struct rt_batch_os_wait_config *cfg = (struct rt_batch_os_wait_config *)wait_ctx;
    cfg->wait_calls++;
#if __STDC_HOSTED__
    if (cfg->sleep_ns == 0u) {
        (void)sched_yield();
    } else {
        struct timespec ts = {
            .tv_sec  = 0,
            .tv_nsec = (long)cfg->sleep_ns
        };
        (void)nanosleep(&ts, NULL);
    }
#endif
}

#ifdef __cplusplus
}
#endif

#endif // VERIOBJC_HOST_BATCH_WORKER_H
