#include "../HftLedger.h"

@interface HftLedger ()
- (HftLedgerResult)appendSourceKind:(uint8_t)src_kind
                           sourceId:(uint16_t)src_id
                            payload:(const void *)payload
                              bytes:(uint32_t)bytes
                                 at:(vticks)now veriObjC(nolatency);
@end

@implementation HftLedger

- (bool)initAtTick:(vticks)start_tick veriObjC(cold) {
    vjournal_init(&self->journal, start_tick);
    self->last_event_tick = start_tick.raw;
    self->acked_batches   = 0u;
    return true;
}

veriObjC(steady_begin);

- (uint64_t)lastEventTick veriObjC(pure, nolatency) {
    return self->last_event_tick;
}

- (uint16_t)ackedBatches veriObjC(pure, nolatency) {
    return self->acked_batches;
}

- (bool)hasRoomForRecords:(uint32_t)needed veriObjC(pure, nolatency) {
    return (self->journal.core.count + needed) <= self->journal.core.capacity;
}

- (HftLedgerResult)appendSourceKind:(uint8_t)src_kind
                           sourceId:(uint16_t)src_id
                            payload:(const void *)payload
                              bytes:(uint32_t)bytes
                                 at:(vticks)now veriObjC(nolatency) {
    if (!payload) {
        return vresult_err(HftLedgerResult, HFT_LEDGER_ERR_INVALID_ARG);
    }
    if (vjournal_append_raw(&self->journal, now, src_kind, src_id, payload, bytes) != VJOURNAL_OK) {
        return vresult_err(HftLedgerResult, HFT_LEDGER_ERR_JOURNAL_FULL);
    }
    self->last_event_tick = now.raw;
    return vresult_ok(HftLedgerResult, 1u);
}

- (HftLedgerResult)recordWireBytes:(const uint8_t *)raw_bytes
                               len:(uint32_t)raw_len
                                at:(vticks)now veriObjC(nolatency) {
    if (!raw_bytes || raw_len < HFT_WIRE_MIN_BYTES || raw_len > HFT_WIRE_MAX_BYTES) {
        return vresult_err(HftLedgerResult, HFT_LEDGER_ERR_INVALID_ARG);
    }
    return [self appendSourceKind:VJOURNAL_SRC_DMA_RING
                         sourceId:HFT_JSRC_WIRE_RX
                          payload:raw_bytes
                            bytes:raw_len
                               at:now];
}

- (HftLedgerResult)recordWireFrame:(const struct hft_wire_frame *)frame at:(vticks)now veriObjC(nolatency) {
    struct hft_wire_packet pkt;
    if (!hft_oo_encode_wire_frame(frame, &pkt)) {
        return vresult_err(HftLedgerResult, HFT_LEDGER_ERR_INVALID_ARG);
    }
    return [self recordWireBytes:pkt.bytes len:pkt.byte_len at:now];
}

- (HftLedgerResult)recordTimerExpiry:(uint64_t)order_id at:(vticks)now veriObjC(nolatency) {
    struct hft_timer_expire_jrec jrec = { .order_id = order_id };
    return [self appendSourceKind:VJOURNAL_SRC_SPSC
                         sourceId:HFT_JSRC_TIMER_EXPIRE
                          payload:&jrec
                            bytes:(uint32_t)sizeof(jrec)
                               at:now];
}

- (HftLedgerResult)recordBatchAcks:(uint32_t)ack_count at:(vticks)now veriObjC(nolatency) {
    struct hft_batch_ack_jrec jrec = { .ack_count = ack_count, ._pad = 0u };
    HftLedgerResult res = [self appendSourceKind:VJOURNAL_SRC_SPSC
                                        sourceId:HFT_JSRC_BATCH_ACK
                                         payload:&jrec
                                           bytes:(uint32_t)sizeof(jrec)
                                              at:now];
    if (vresult_is_ok(res)) {
        // Satisfy linear vresult consumption (VOBJC-MEM-025); caller receives ack_count below.
        (void)vresult_unwrap_checked(res);
        self->acked_batches = (uint16_t)(self->acked_batches + (uint16_t)ack_count);
        return vresult_ok(HftLedgerResult, ack_count);
    }
    return res;
}

- (HftLedgerResult)submitTobTick:(const struct hft_tob_tick *)tob
                          toRing:(HftOoOutboundDmaRing *)tx_ring
                              at:(vticks)now veriObjC(nolatency) {
    if (!tob || !tx_ring) {
        return vresult_err(HftLedgerResult, HFT_LEDGER_ERR_INVALID_ARG);
    }
    if (vjournal_submit_dma(
            &self->journal, now, HFT_JSRC_TOB_DMA_TX,
            tx_ring, tob, sizeof(*tob)) != VJOURNAL_OK) {
        return vresult_err(HftLedgerResult, HFT_LEDGER_ERR_JOURNAL_FULL);
    }
    return vresult_ok(HftLedgerResult, 1u);
}

- (bool)markCheckpoint:(struct hft_ledger_checkpoint_req)req
                output:(struct hft_ledger_checkpoint_out)out veriObjC(nolatency) {
    if (!req.payload || !out.buf) {
        return false;
    }
    struct veriobjc_journal_checkpoint_v1 desc;
    if (vjournal_mark_checkpoint(
            &self->journal, req.at_tick, HFT_JSRC_CHECKPOINT,
            req.payload, req.payload_bytes, HFT_OO_SCHEMA_VERSION, req.type_tag,
            out.buf, out.cap, out.written, &desc) != VJOURNAL_OK) {
        return false;
    }
    if (out.seq) {
        *out.seq = desc.journal_seq;
    }
    return true;
}

- (bool)exportJournalVobj:(void *)out_buf
                      cap:(size_t)out_cap
                  written:(size_t *)out_written veriObjC(nolatency) {
    if (!out_buf || !out_written) {
        return false;
    }
    *out_written = 0u;
    return vjournal_to_bytes(&self->journal, out_buf, out_cap, out_written) == VJOURNAL_OK &&
           *out_written > 0u;
}

veriObjC(steady_end);

@end
