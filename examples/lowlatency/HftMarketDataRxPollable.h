#pragma once
#include "HftPollable.h"
#include "HftOrderBook.h"
#include "HftLedger.h"
#include "HftAuditChannel.h"

// Pre-batch back-pressure vs. mid-batch invariant-error policy:
//   - Before draining any frames from `rx_ring`, `-poll:budget:` checks both
//     `-[HftLedger hasRoomForRecords:to_drain + 1u]` and
//     `-[HftAuditChannel hasRoomForRequests:to_drain]` (worst-case 1 fill/frame).
//     If either channel lacks room, `-poll:budget:` returns `HFT_POLL_ERR_JOURNAL_FULL`
//     or `HFT_POLL_ERR_AUDIT_FULL` with zero frames consumed from `rx_ring` (retry next step).
//   - With both pre-checks satisfied, any mid-batch `recordWireFrame:at:`,
//     `submitSteadyFill:`, or `applyDecodedEvent:at:` failure is an invariant error.
veriObjC(sealed, final)
@interface HftMarketDataRxPollable : HftPollable {
@private
    HftOoInboundDmaRing  rx_ring;
    HftOoOutboundDmaRing tx_ring;
    HftOrderBook        *book;
    HftLedger           *ledger;
    HftAuditChannel     *audit;
    uint32_t             dropped_tob_ticks;
}
- (bool)initWithBook:(HftOrderBook *)book_obj
              ledger:(HftLedger *)ledger_obj
               audit:(HftAuditChannel *)audit_obj veriObjC(cold);
- (uint32_t)droppedTobTickCount veriObjC(pure, nolatency);
- (HftStepResult)enqueueWireFrame:(struct hft_wire_frame)frame veriObjC(nolatency);
- (uint32_t)processWireFrame:(const struct hft_wire_frame *)frame
                          at:(vticks)now
               ioBookChanged:(bool *)io_changed veriObjC(nolatency);
- (bool)emitTopOfBookAt:(vticks)now veriObjC(nolatency);
- (HftPollResult)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency);
@end
