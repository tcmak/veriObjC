#pragma once
#include "hft_oo_types.h"

__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface HftLedger {
@private
    HftOoTrafficJournal journal;
    uint64_t            last_event_tick;
    uint16_t            acked_batches;
}
- (void)initAtTick:(vticks)start_tick veriObjC(cold);

- (uint64_t)lastEventTick veriObjC(pure, nolatency);
- (uint16_t)ackedBatches veriObjC(pure, nolatency);
- (bool)hasRoomForRecords:(uint32_t)needed veriObjC(pure, nolatency);

- (HftLedgerResult)appendJournalSource:(uint8_t)src_kind
                              sourceId:(uint16_t)src_id
                               payload:(const void *)payload
                                 bytes:(uint32_t)bytes
                                    at:(vticks)now veriObjC(nolatency);
- (HftLedgerResult)recordWireFrame:(const struct hft_wire_frame *)frame at:(vticks)now veriObjC(nolatency);
- (HftLedgerResult)recordTimerExpiry:(uint64_t)order_id at:(vticks)now veriObjC(nolatency);
- (HftLedgerResult)recordBatchAcks:(uint32_t)ack_count at:(vticks)now veriObjC(nolatency);
- (HftLedgerResult)submitTobTick:(const struct hft_tob_tick *)tob
                          toRing:(HftOoOutboundDmaRing *)tx_ring
                              at:(vticks)now veriObjC(nolatency);

- (bool)markCheckpoint:(struct hft_ledger_checkpoint_req)req
                output:(struct hft_ledger_checkpoint_out)out veriObjC(nolatency);
- (bool)exportJournalVobj:(void *)out_buf
                      cap:(size_t)out_cap
                  written:(size_t *)out_written veriObjC(nolatency);
@end
