#pragma once
#include "hft_oo_types.h"

__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface HftAuditChannel {
@private
    HftOoAuditBatchEx exchange;
    uint64_t          cold_persisted_lots;
}
- (bool)initChannel veriObjC(cold);
- (bool)hasRoomForRequests:(uint32_t)needed veriObjC(pure, nolatency);
- (uint32_t)pendingCompletionCount veriObjC(pure, nolatency);
- (uint64_t)coldPersistedLots veriObjC(pure, nolatency);
- (HftAuditResult)submitSteadyFill:(struct hft_audit_req)req veriObjC(nolatency);
- (bool)pollSteadyCompletions:(struct hft_audit_ack *)out_acks
                     maxItems:(uint32_t)cap
                   outDrained:(uint32_t *)out_drained veriObjC(nolatency);
- (bool)drainColdWithWait:(struct hft_oo_cold_wait_config *)wait_cfg
               outDrained:(uint32_t *)out_drained veriObjC(cold, effect_io, effect_blocking);
- (bool)drainColdOnce:(uint32_t *)out_drained veriObjC(cold, effect_io, effect_blocking);
@end
