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
#include <vstd/result.h>

#define LOG_BATCH_CAP 4u

struct veriObjC(flat) log_req_t {
    uint32_t seq;
    uint32_t notional;
};

struct veriObjC(flat) log_ack_t {
    uint32_t seq;
    uint32_t persisted_notional;
};

vbatch_exchange_def(LogBatchEx4, struct log_req_t, struct log_ack_t, LOG_BATCH_CAP);
vresult_def(LogPostResult, uint32_t, vbatch_status_t);

veriObjC(nolatency)
static bool persist_log_entry(const void *req_raw, void *ack_raw, void *ctx) {
    uint64_t *total_notional = (uint64_t *)ctx;
    const struct log_req_t *req = (const struct log_req_t *)req_raw;
    struct log_ack_t *ack = (struct log_ack_t *)ack_raw;
    *ack = (struct log_ack_t){
        .seq                = req->seq,
        .persisted_notional = req->notional
    };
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
- (bool)initExchange veriObjC(cold);
- (LogPostResult)postSteadySeq:(uint32_t)seq notional:(uint32_t)notional veriObjC(nolatency);
- (bool)collectSteadyAcks:(struct log_ack_t *)out_acks
                  maxAcks:(uint32_t)max_acks
                 outCount:(uint32_t *)out_n veriObjC(nolatency);
- (bool)drainColdMaxItems:(uint32_t)max_items
             outProcessed:(uint32_t *)out_processed veriObjC(cold, effect_io, effect_blocking);
- (uint64_t)coldPersistedNotional veriObjC(cold);
@end

@implementation AuditLogBatchCoordinator

- (bool)initExchange veriObjC(cold) {
    self->cold_total_notional = 0ULL;
    return vbatch_exchange_init(&self->exchange) == VBATCH_OK;
}

- (LogPostResult)postSteadySeq:(uint32_t)seq notional:(uint32_t)notional veriObjC(nolatency) {
    struct log_req_t req = { .seq = seq, .notional = notional };
    vbatch_status_t rc = vbatch_submit_steady(&self->exchange, req);
    if (rc != VBATCH_OK) {
        return vresult_err(LogPostResult, rc);
    }
    return vresult_ok(LogPostResult, seq);
}

- (bool)collectSteadyAcks:(struct log_ack_t *)out_acks
                  maxAcks:(uint32_t)max_acks
                 outCount:(uint32_t *)out_n veriObjC(nolatency) {
    return vbatch_poll_completions_steady(&self->exchange, out_acks, max_acks, out_n) == VBATCH_OK;
}

- (bool)drainColdMaxItems:(uint32_t)max_items
             outProcessed:(uint32_t *)out_processed veriObjC(cold, effect_io, effect_blocking) {
    return vbatch_cold_drain_batch(
               &self->exchange, max_items, persist_log_entry,
               &self->cold_total_notional, NULL, NULL, out_processed) == VBATCH_OK;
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
    if (!coord || ![coord initExchange]) {
        return VBATCH_ERR_INVALID_ARG;
    }
    if (!vresult_is_ok([coord postSteadySeq:1u notional:500u]) ||
        !vresult_is_ok([coord postSteadySeq:2u notional:700u])) {
        return VBATCH_ERR_QUEUE_FULL;
    }
    uint32_t processed = 0u;
    if (![coord drainColdMaxItems:LOG_BATCH_CAP outProcessed:&processed] ||
        processed != 2u || [coord coldPersistedNotional] != 1200ULL) {
        return VBATCH_ERR_HANDLER_FAILED;
    }
    struct log_ack_t acks[LOG_BATCH_CAP];
    uint32_t drained = 0u;
    if (![coord collectSteadyAcks:acks maxAcks:LOG_BATCH_CAP outCount:&drained] ||
        drained != 2u ||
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
