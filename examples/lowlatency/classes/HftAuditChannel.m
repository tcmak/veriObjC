#include "../HftAuditChannel.h"
#include "../pipeline_platform_shims.h"

veriObjC(nolatency)
static inline bool hft_oo_cold_audit_handler_(const void *req_raw, void *resp_raw, void *ctx) {
    const struct hft_audit_req *req = (const struct hft_audit_req *)req_raw;
    struct hft_audit_ack *ack = (struct hft_audit_ack *)resp_raw;
    uint64_t *persisted_lots = (uint64_t *)ctx;
    if (persisted_lots) {
        *persisted_lots += (uint64_t)req->fill_lots;
    }
    *ack = (struct hft_audit_ack){
        .order_id  = req->order_id,
        .status_ok = 1u,
        .fill_lots = req->fill_lots
    };
    return true;
}

@implementation HftAuditChannel

- (bool)initChannel veriObjC(cold) {
    self->cold_persisted_lots = 0ULL;
    return vbatch_exchange_init(&self->exchange) == VBATCH_OK;
}

veriObjC(steady_begin);

- (bool)hasRoomForRequests:(uint32_t)needed veriObjC(pure, nolatency) {
    uint32_t in_flight = self->exchange.req_chan.head - self->exchange.req_chan.tail;
    return (in_flight + needed) <= HFT_OO_AUDIT_CHANNEL_CAP;
}

- (uint32_t)pendingCompletionCount veriObjC(pure, nolatency) {
    return self->exchange.resp_chan.head - self->exchange.resp_chan.tail;
}

- (uint64_t)coldPersistedLots veriObjC(pure, nolatency) {
    return self->cold_persisted_lots;
}

- (HftAuditResult)submitSteadyFill:(struct hft_audit_req)req veriObjC(nolatency) {
    if (vbatch_submit_steady(&self->exchange, req) != VBATCH_OK) {
        return vresult_err(HftAuditResult, HFT_AUDIT_ERR_CHANNEL_FULL);
    }
    return vresult_ok(HftAuditResult, req.fill_lots);
}

- (bool)pollSteadyCompletions:(struct hft_audit_ack *)out_acks
                     maxItems:(uint32_t)cap
                   outDrained:(uint32_t *)out_drained veriObjC(nolatency) {
    if (!out_acks || !out_drained) {
        return false;
    }
    return vbatch_poll_completions_steady(&self->exchange, out_acks, cap, out_drained) == VBATCH_OK;
}

veriObjC(steady_end);

- (bool)drainColdWithWait:(struct hft_oo_cold_wait_config *)wait_cfg
               outDrained:(uint32_t *)out_drained veriObjC(cold, effect_io, effect_blocking) {
    if (!out_drained) {
        return false;
    }
    vbatch_cold_wait_fn wait_fn =
        wait_cfg ? hft_shim_cold_yield_or_wait_oo : (vbatch_cold_wait_fn)NULL;
    return vbatch_cold_drain_batch(
               &self->exchange, HFT_OO_AUDIT_CHANNEL_CAP, hft_oo_cold_audit_handler_,
               &self->cold_persisted_lots, wait_fn, wait_cfg, out_drained) == VBATCH_OK;
}

- (bool)drainColdOnce:(uint32_t *)out_drained veriObjC(cold, effect_io, effect_blocking) {
    return [self drainColdWithWait:(struct hft_oo_cold_wait_config *)NULL
                        outDrained:out_drained];
}

@end
