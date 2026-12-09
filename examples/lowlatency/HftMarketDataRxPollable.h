#pragma once
#include "HftPollable.h"
#include "HftOrderBook.h"
#include "HftLedger.h"
#include "HftAuditChannel.h"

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
- (bool)processWireFrame:(const struct hft_wire_frame *)frame
                      at:(vticks)now
           ioBookChanged:(bool *)io_changed veriObjC(nolatency);
- (bool)emitTopOfBookAt:(vticks)now veriObjC(nolatency);
- (HftPollResult)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency);
@end
