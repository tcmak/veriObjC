#include "../HftMarketDataRxPollable.h"

@implementation HftMarketDataRxPollable

- (bool)initWithBook:(HftOrderBook *)book_obj
              ledger:(HftLedger *)ledger_obj
               audit:(HftAuditChannel *)audit_obj veriObjC(cold) {
    vdma_ring_init(&self->rx_ring);
    vdma_ring_init(&self->tx_ring);
    self->dropped_tob_ticks = 0u;
    if (!book_obj || !ledger_obj || !audit_obj) {
        self->book   = (HftOrderBook *)NULL;
        self->ledger = (HftLedger *)NULL;
        self->audit  = (HftAuditChannel *)NULL;
        return false;
    }
    self->ledger = ledger_obj;
    self->audit  = audit_obj;
    self->book   = book_obj;
    return true;
}

- (uint32_t)droppedTobTickCount veriObjC(pure, nolatency) {
    return self->dropped_tob_ticks;
}

- (HftStepResult)enqueueWireFrame:(struct hft_wire_frame)frame veriObjC(nolatency) {
    if (!vdma_ring_submit(&self->rx_ring, &frame, sizeof(frame))) {
        return vresult_err(HftStepResult, HFT_STEP_ERR_RX_RING_FULL);
    }
    return vresult_ok(HftStepResult, 1u);
}

// Explicit outbound market-data drop-oldest policy owned by `HftMarketDataRxPollable`.
veriObjC(nolatency)
static inline void hft_rx_drop_oldest_tx_if_full_(HftMarketDataRxPollable *self) {
    if ((self->tx_ring.head - self->tx_ring.tail) >= self->tx_ring.ring_cap) {
        uint8_t discard[HFT_OO_DMA_FRAME_BYTES];
        uint32_t dlen = 0u;
        if (vdma_ring_poll(&self->tx_ring, discard, sizeof(discard), &dlen)) {
            self->dropped_tob_ticks++;
        }
    }
}

- (bool)processWireFrame:(const struct hft_wire_frame *)frame
                      at:(vticks)now
           ioBookChanged:(bool *)io_changed veriObjC(nolatency) {
    if (!frame || !io_changed || !self->book || !self->ledger || !self->audit) {
        return false;
    }
    HftDecodeResult dec = hft_oo_decode_wire_frame(frame);
    if (vresult_is_ok(dec)) {
        HftDecodedEvent ev = vresult_unwrap_checked(dec);
        // Journal WIRE_RX before mutating HftOrderBook so live state is always a
        // deterministic function of the journal, even on capacity/timer rejections.
        if (!vresult_is_ok([self->ledger recordWireFrame:frame at:now])) {
            return false;
        }
        HftBookApplyResult app = [self->book applyDecodedEvent:ev at:now];
        if (vresult_is_ok(app)) {
            struct hft_book_apply_outcome out = vresult_unwrap_checked(app);
            if (out.book_changed != 0u) {
                *io_changed = true;
            }
            if (out.fill_lots > 0u) {
                (void)[self->audit submitSteadyFill:(struct hft_audit_req){
                    .order_id    = out.traded_order_id,
                    .price_ticks = out.traded_price_ticks,
                    .fill_lots   = out.fill_lots
                }];
            }
        }
    }
    return true;
}

- (bool)emitTopOfBookAt:(vticks)now veriObjC(nolatency) {
    if (!self->book || !self->ledger) {
        return false;
    }
    struct hft_book_snapshot_v1 snap;
    if (![self->book computeSnapshot:&snap]) {
        return false;
    }
    hft_rx_drop_oldest_tx_if_full_(self);
    struct hft_tob_tick tob = {
        .emit_ticks     = now.raw,
        .best_bid_ticks = snap.best_bid_ticks,
        .best_ask_ticks = snap.best_ask_ticks,
        .best_bid_lots  = snap.best_bid_lots,
        .best_ask_lots  = snap.best_ask_lots
    };
    return vresult_is_ok([self->ledger submitTobTick:&tob toRing:&self->tx_ring at:now]);
}

- (HftPollResult)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency) {
    if (!self->book || !self->ledger || !self->audit) {
        return vresult_err(HftPollResult, HFT_POLL_ERR_INVALID_STATE);
    }
    struct hft_wire_frame rx_frames[HFT_OO_RX_POLL_BUDGET];
    uint32_t rx_lens[HFT_OO_RX_POLL_BUDGET];
    uint32_t max_rx = (budget <= HFT_OO_RX_POLL_BUDGET) ? budget : HFT_OO_RX_POLL_BUDGET;
    uint32_t drained = 0u;

    if (vrunloop_drain_dma_ring(
            &self->rx_ring, rx_frames, sizeof(struct hft_wire_frame),
            max_rx, rx_lens, &drained) != VRUNLOOP_OK || drained == 0u) {
        return vresult_ok(HftPollResult, 0u);
    }
    if (![self->ledger hasRoomForRecords:drained + 1u]) {
        return hft_poll_err_journal_full(0u);
    }

    bool book_changed = false;
    for (uint32_t i = 0u; i < drained; ++i) {
        if (rx_lens[i] == sizeof(struct hft_wire_frame) &&
            ![self processWireFrame:&rx_frames[i] at:now ioBookChanged:&book_changed]) {
            return hft_poll_err_journal_full(i);
        }
    }
    if (book_changed && ![self emitTopOfBookAt:now]) {
        return hft_poll_err_journal_full(drained);
    }
    return vresult_ok(HftPollResult, drained);
}

@end
