// batch_cold_drain.m — Task 7e.4 & Task 7f.4 Step 4 Positive Example (<vstd/batch.h>, <rt/dispatch.h>)
// Demonstrates the VeriObjC house idiom ("structs for fixed-layout data, @final/@sealed
// classes for stateful invariants & phase-separated behaviour"):
//   - `log_req_t` and `log_ack_t` stay padding-free `veriObjC(flat)` value structs.
//   - `AuditLogBatchCoordinator` (`veriObjC(sealed, final)`) encapsulates the SPSC
//     batch exchange in `@private` ivars, exposing `veriObjC(nolatency)` steady post/poll
//     methods alongside a quarantined `veriObjC(cold, effect_io, effect_blocking)` drain.

#include "veriobjc_runtime.h"
#include <rt/dispatch.h>
#include <vstd/batch.h>

struct veriObjC(flat) log_req_t {
    uint32_t seq;
    uint32_t notional;
};

struct veriObjC(flat) log_ack_t {
    uint32_t seq;
    uint32_t persisted_notional;
};

vbatch_exchange_def(LogBatchEx4, struct log_req_t, struct log_ack_t, 4);

static bool persist_log_entry(const void *req_raw, void *ack_raw, void *ctx) {
    uint64_t *total_notional = (uint64_t *)ctx;
    const struct log_req_t *req = (const struct log_req_t *)req_raw;
    struct log_ack_t *ack = (struct log_ack_t *)ack_raw;
    ack->seq = req->seq;
    ack->persisted_notional = req->notional;
    if (total_notional) {
        *total_notional += (uint64_t)req->notional;
    }
    return true;
}

__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface AuditLogBatchCoordinator {
@private
    LogBatchEx4 exchange;
    uint64_t    cold_total_notional;
}
- (vbatch_status_t)initExchange veriObjC(cold);
- (vbatch_status_t)postSteadySeq:(uint32_t)seq notional:(uint32_t)notional veriObjC(nolatency);
- (vbatch_status_t)collectSteadyAcks:(struct log_ack_t *)out_acks
                            outCount:(uint32_t *)out_n veriObjC(nolatency);
- (vbatch_status_t)drainColdMaxItems:(uint32_t)max_items
                        outProcessed:(uint32_t *)out_processed veriObjC(cold, effect_io, effect_blocking);
- (uint64_t)coldPersistedNotional veriObjC(cold);
@end

@implementation AuditLogBatchCoordinator

- (vbatch_status_t)initExchange veriObjC(cold) {
    self->cold_total_notional = 0ULL;
    return vbatch_exchange_init(&self->exchange);
}

- (vbatch_status_t)postSteadySeq:(uint32_t)seq notional:(uint32_t)notional veriObjC(nolatency) {
    struct log_req_t req = { seq, notional };
    return vbatch_submit_steady(&self->exchange, req);
}

- (vbatch_status_t)collectSteadyAcks:(struct log_ack_t *)out_acks
                            outCount:(uint32_t *)out_n veriObjC(nolatency) {
    return vbatch_poll_completions_steady(&self->exchange, out_acks, 4u, out_n);
}

- (vbatch_status_t)drainColdMaxItems:(uint32_t)max_items
                        outProcessed:(uint32_t *)out_processed veriObjC(cold, effect_io, effect_blocking) {
    return vbatch_cold_drain_batch(
        &self->exchange, max_items, persist_log_entry,
        &self->cold_total_notional, NULL, NULL, out_processed);
}

- (uint64_t)coldPersistedNotional veriObjC(cold) {
    return self->cold_total_notional;
}

@end

veriObjC(cold, effect_io, effect_blocking)
vbatch_status_t run_batch_cold_drain_demo(void) {
    static uint8_t arena_mem[512] veriObjC(aligned(64));
    struct veriobjc_stack arena;
    veriobjc_stack_init(&arena, arena_mem, sizeof(arena_mem));

    AuditLogBatchCoordinator *coord = veriobjc_alloc_sealed(AuditLogBatchCoordinator, &arena);
    if (!coord || [coord initExchange] != VBATCH_OK) {
        return VBATCH_ERR_INVALID_ARG;
    }
    if ([coord postSteadySeq:1u notional:500u] != VBATCH_OK ||
        [coord postSteadySeq:2u notional:700u] != VBATCH_OK) {
        return VBATCH_ERR_QUEUE_FULL;
    }
    uint32_t processed = 0u;
    vbatch_status_t rc = [coord drainColdMaxItems:4u outProcessed:&processed];
    if (rc != VBATCH_OK || processed != 2u || [coord coldPersistedNotional] != 1200ULL) {
        return VBATCH_ERR_HANDLER_FAILED;
    }
    struct log_ack_t acks[4];
    uint32_t drained = 0u;
    rc = [coord collectSteadyAcks:acks outCount:&drained];
    if (rc != VBATCH_OK || drained != 2u ||
        (acks[0].persisted_notional + acks[1].persisted_notional) != 1200u) {
        return VBATCH_ERR_INVALID_ARG;
    }
    return VBATCH_OK;
}

#ifdef VERIOBJC_EXAMPLE_MAIN
veriObjC(cold, effect_io, effect_blocking)
int main(void) {
    return (run_batch_cold_drain_demo() == VBATCH_OK) ? 0 : 1;
}
#endif
