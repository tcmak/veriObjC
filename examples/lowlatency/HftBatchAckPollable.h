#pragma once
#include "HftPollable.h"
#include "HftAuditChannel.h"
#include "HftLedger.h"

veriObjC(sealed, final)
@interface HftBatchAckPollable : HftPollable {
@private
    HftAuditChannel *audit;
    HftLedger       *ledger;
}
- (bool)initWithAudit:(HftAuditChannel *)audit_obj ledger:(HftLedger *)ledger_obj veriObjC(cold);
- (HftPollResult)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency);
@end
