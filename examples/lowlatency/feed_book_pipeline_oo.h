#pragma once
// ---------------------------------------------------------------------------
// feed_book_pipeline_oo.h — Task 7f.4 Object-Style HFT Feed-Handler & OrderBook
//
// Rewrites the behavioural slice of `feed_book_pipeline.h` using VeriObjC's
// freestanding object model while keeping fixed-layout wire, book-order, TOB,
// audit, and persisted snapshot payloads in padding-free `veriObjC(flat)` structs:
//
//   1. Step 1 (`HftPollable` `@sealed` hierarchy):
//      - `HftPollable` (`veriObjC(sealed)`) base class with `-poll:budget:`
//        (`veriObjC(nolatency)`), overridden by three `veriObjC(sealed, final)`
//        subclasses (`HftQuoteTimerPollable`, `HftMarketDataRxPollable`,
//        `HftBatchAckPollable`) holding typed `@private` ivars instead of
//        `void *ctx` callbacks.
//      - Allocated once at `@cold` boot via `veriobjc_alloc_sealed` on
//        `pipe->steady_arena` (`8` bytes header per object = `32` bytes total
//        across 3 pollables + 1 `HftOrderBook`; zero per-order object headers).
//      - Stepped through `HftPollable *` base-typed pointers by
//        `hft_oo_runloop_step`, leaving Stable `<vstd/runloop.h>` untouched and
//        making every poll callee visible to `VOBJC-MEM-031` / `VOBJC-DYN-019`.
//
//   2. Step 2 (`HftOrderBook` `@final` class owning its capacity rule):
//      - Encapsulates `HftOoOrderBlocklist` inside `@private` ivars so no
//        external caller touches `vblocklist` directly.
//      - `-addOrderId:...` returns `HftBookAddResult` (`vresult`), turning a
//        full book into a checked error the caller must handle (`VOBJC-MEM-014`).
//      - Capacity-vs-journal ordering rule: `HftMarketDataRxPollable` checks
//        journal room first and runs `-[HftOrderBook addOrderId:...]` BEFORE
//        appending `HFT_JSRC_WIRE_RX` to `vjournal`. A rejected full-book add
//        is never journaled as an accepted wire mutation, so live state and
//        offline replay agree bit-exact even under full-book bursts.
//      - Shared capacity constant `HFT_OO_MAX_ORDERS` (`64 = 8 * 8`) unifies
//        `HftOoOrderBlocklist`, `HftOrderBook`, `struct hft_oo_persisted_state`,
//        and `hft_oo_replay_apply_journal_record`. Legacy 8-slot V1 golden
//        snapshot export (`buildCompatV1PersistedState:`) fails closed (`false`)
//        instead of truncating whenever order slots exceed `8`.
//      - Every `vjournal_append_raw` and `vjournal_submit_dma` return status is
//        checked and propagated via `HftPollResult` (zero `(void)` discards).
// ---------------------------------------------------------------------------

#include "veriobjc_runtime.h"
#include <rt/dispatch.h>
#include <sys0/time.h>
#include <sys0/mem.h>
#include <sys0/mmu.h>
#include <vstd/span.h>
#include <vstd/result.h>
#include <vstd/variant.h>
#include <vstd/io.h>
#include <vstd/timer.h>
#include <vstd/runloop.h>
#include <vstd/journal.h>
#include <vstd/blocklist.h>
#include <vstd/batch.h>

#ifdef __cplusplus
#define HFT_OO_STATIC_ASSERT(cond, msg) static_assert((cond), msg)
#else
#define HFT_OO_STATIC_ASSERT(cond, msg) _Static_assert((cond), msg)
#endif

// --- Constants & Shared Capacity Rule --------------------------------------

#define HFT_BOOK_SNAPSHOT_V1_TAG      0x4842u  /* "HB" — 8-slot V1 golden compat */
#define HFT_SNAPSHOT_MAX_ORDERS       8u

#define HFT_OO_BOOK_SNAPSHOT_TAG      0x484Fu  /* "HO" — Shared-capacity OO state */
#define HFT_OO_BLOCK_CAP              8u
#define HFT_OO_MAX_BLOCKS             8u
#define HFT_OO_MAX_ORDERS             (HFT_OO_BLOCK_CAP * HFT_OO_MAX_BLOCKS) /* 64u */

#define HFT_TIMER_NONE                0xFFFFFFFFu
#define HFT_OO_POLLABLE_COUNT         3u

#define HFT_MSG_ADD_BID               1u
#define HFT_MSG_ADD_ASK               2u
#define HFT_MSG_MODIFY_QTY            3u
#define HFT_MSG_CANCEL                4u
#define HFT_MSG_TRADE                 5u

#define HFT_SIDE_BID                  1u
#define HFT_SIDE_ASK                  2u

#define HFT_JSRC_WIRE_RX              1u
#define HFT_JSRC_TIMER_EXPIRE         2u
#define HFT_JSRC_BATCH_ACK            3u
#define HFT_JSRC_TOB_DMA_TX           4u
#define HFT_JSRC_CHECKPOINT           5u

#define HFT_BOOK_ERR_INVALID_ARG      1u
#define HFT_BOOK_ERR_CAPACITY_FULL    2u
#define HFT_BOOK_ERR_ARENA_EXHAUST    3u

#define HFT_POLL_ERR_INVALID_STATE    1u
#define HFT_POLL_ERR_JOURNAL_FULL     2u

// --- Padding-Free Wire, Book & Persisted State Structs ---------------------

struct veriObjC(flat) hft_wire_frame {
    uint64_t order_id;
    uint64_t ttl_ticks;
    uint32_t price_ticks;
    uint32_t qty_lots;
    uint16_t msg_kind;
    uint16_t instrument_id;
    uint32_t wire_seq;
};
HFT_OO_STATIC_ASSERT(sizeof(struct hft_wire_frame) == 32u,
                     "hft_wire_frame must be 32 bytes (fits VJOURNAL_RECORD_PAYLOAD_CAP)");

typedef enum
#ifdef __cplusplus
    : uint32_t
#endif
{
    HFT_EV_ADD_BID    = 0u,
    HFT_EV_ADD_ASK    = 1u,
    HFT_EV_MODIFY_QTY = 2u,
    HFT_EV_CANCEL     = 3u,
    HFT_EV_TRADE      = 4u
} hft_event_tag_t;

struct veriObjC(flat) hft_ev_add_payload {
    uint64_t order_id;
    uint64_t ttl_ticks;
    uint32_t price_ticks;
    uint32_t qty_lots;
};

struct veriObjC(flat) hft_ev_mod_payload {
    uint64_t order_id;
    uint32_t price_ticks;
    uint32_t qty_lots;
};

struct veriObjC(flat) hft_ev_cancel_payload {
    uint64_t order_id;
};

vvariant_def(HftDecodedEvent, hft_event_tag_t, {
    struct hft_ev_add_payload    add;
    struct hft_ev_mod_payload    mod;
    struct hft_ev_cancel_payload cancel;
});

vresult_def(HftDecodeResult, HftDecodedEvent, uint32_t);
vresult_def(HftBookAddResult, uint32_t, uint32_t);
vresult_def(HftPollResult, uint32_t, uint32_t);

struct veriObjC(flat) hft_book_order {
    uint64_t order_id;
    uint32_t price_ticks;
    uint32_t qty_lots;
    uint16_t side;
    uint16_t active;
    uint32_t timer_slot;
    uint64_t _pad;
};
HFT_OO_STATIC_ASSERT(sizeof(struct hft_book_order) == 32u,
                     "hft_book_order must be 32 bytes with zero implicit padding");

struct veriObjC(flat) hft_tob_tick {
    uint64_t emit_ticks;
    uint32_t best_bid_ticks;
    uint32_t best_ask_ticks;
    uint32_t best_bid_lots;
    uint32_t best_ask_lots;
};
HFT_OO_STATIC_ASSERT(sizeof(struct hft_tob_tick) == 24u,
                     "hft_tob_tick must be 24 bytes (<= 32B journal payload cap)");

struct veriObjC(flat) hft_audit_req {
    uint64_t order_id;
    uint32_t price_ticks;
    uint32_t fill_lots;
};
HFT_OO_STATIC_ASSERT(sizeof(struct hft_audit_req) == 16u,
                     "hft_audit_req must have zero implicit padding");

struct veriObjC(flat) hft_audit_ack {
    uint64_t order_id;
    uint32_t status_ok;
    uint32_t fill_lots;
};
HFT_OO_STATIC_ASSERT(sizeof(struct hft_audit_ack) == 16u,
                     "hft_audit_ack must have zero implicit padding");

struct veriObjC(flat) hft_timer_expire_jrec {
    uint64_t order_id;
};
HFT_OO_STATIC_ASSERT(sizeof(struct hft_timer_expire_jrec) == 8u,
                     "hft_timer_expire_jrec must be 8 bytes");

struct veriObjC(flat) hft_batch_ack_jrec {
    uint32_t ack_count;
    uint32_t _pad;
};
HFT_OO_STATIC_ASSERT(sizeof(struct hft_batch_ack_jrec) == 8u,
                     "hft_batch_ack_jrec must be 8 bytes");

struct veriObjC(flat) hft_book_snapshot_v1 {
    uint64_t last_tick;
    uint64_t traded_notional;
    uint32_t best_bid_ticks;
    uint32_t best_ask_ticks;
    uint32_t best_bid_lots;
    uint32_t best_ask_lots;
    uint32_t active_order_count;
    uint16_t expired_count;
    uint16_t acked_batches;
};
HFT_OO_STATIC_ASSERT(sizeof(struct hft_book_snapshot_v1) == 40u,
                     "hft_book_snapshot_v1 must be 40 bytes with zero implicit padding");

struct veriObjC(flat) hft_compact_order_v1 {
    uint32_t order_id_lo;
    uint32_t price_ticks;
    uint32_t qty_lots;
    uint16_t side;
    uint16_t active;
};
HFT_OO_STATIC_ASSERT(sizeof(struct hft_compact_order_v1) == 16u,
                     "hft_compact_order_v1 must be 16 bytes with zero implicit padding");

// Legacy 8-slot V1 persisted state (preserved strictly for bit-exact golden replay;
// `HftOrderBook` refuses to truncate when live slots > HFT_SNAPSHOT_MAX_ORDERS).
struct veriObjC(flat) hft_persisted_state_v1 {
    struct hft_book_snapshot_v1 summary;
    struct hft_compact_order_v1 slots[HFT_SNAPSHOT_MAX_ORDERS];
};
HFT_OO_STATIC_ASSERT(sizeof(struct hft_persisted_state_v1) == 168u,
                     "hft_persisted_state_v1 must be 168 bytes (192B with VOBJ v1 header)");

// Unified shared-capacity OO persisted state (HFT_OO_MAX_ORDERS == 64 across live book,
// persisted snapshot, and offline replay state).
struct veriObjC(flat) hft_oo_persisted_state {
    struct hft_book_snapshot_v1 summary;
    struct hft_compact_order_v1 slots[HFT_OO_MAX_ORDERS];
};
HFT_OO_STATIC_ASSERT(sizeof(struct hft_oo_persisted_state) == 1064u,
                     "hft_oo_persisted_state must be 1064 bytes with zero implicit padding");

// --- Kit Container Specializations (7a + 7e) -------------------------------

vblocklist_def(HftOoOrderBlocklist, struct hft_book_order, HFT_OO_BLOCK_CAP, HFT_OO_MAX_BLOCKS);
vdma_ring_def(HftOoInboundDmaRing, 32, 16);
vdma_ring_def(HftOoOutboundDmaRing, 32, 16);
vtimer_wheel_def(HftOoQuoteTimerWheel, 6, 2, HFT_OO_MAX_ORDERS);
vjournal_def(HftOoTrafficJournal, 128);
vbatch_exchange_def(HftOoAuditBatchEx, struct hft_audit_req, struct hft_audit_ack, 16);

// --- Deterministic Virtual Clock Helper ------------------------------------

static inline vticks hft_oo_vclock_read_cb_(void *ctx) {
    const uint64_t *raw_ptr = (const uint64_t *)ctx;
    return (vticks){ .raw = raw_ptr ? *raw_ptr : 0ULL };
}

static inline void sys0_virtual_clock_advance(struct sys0_virtual_clock *vc, uint64_t delta_ticks) {
    if (vc && vc->ctx) {
        uint64_t *raw_ptr = (uint64_t *)vc->ctx;
        *raw_ptr += delta_ticks;
    }
}

// --- Pure Wire Frame Decoder (`vresult` + `vvariant`) ----------------------

veriObjC(pure, nolatency)
static inline HftDecodeResult hft_oo_decode_wire_frame(const struct hft_wire_frame *f) {
    HftDecodedEvent zero_ev;
    __builtin_memset(&zero_ev, 0, sizeof(zero_ev));
    if (!f || f->order_id == 0ULL) {
        return (HftDecodeResult){ .is_ok = false, .value = zero_ev, .err = 1u };
    }
    if (f->msg_kind == HFT_MSG_ADD_BID) {
        if (f->price_ticks == 0u || f->qty_lots == 0u) {
            return (HftDecodeResult){ .is_ok = false, .value = zero_ev, .err = 2u };
        }
        struct hft_ev_add_payload p = { f->order_id, f->ttl_ticks, f->price_ticks, f->qty_lots };
        HftDecodedEvent ev = vvariant_make(HftDecodedEvent, HFT_EV_ADD_BID, add, p);
        return (HftDecodeResult){ .is_ok = true, .value = ev, .err = 0u };
    }
    if (f->msg_kind == HFT_MSG_ADD_ASK) {
        if (f->price_ticks == 0u || f->qty_lots == 0u) {
            return (HftDecodeResult){ .is_ok = false, .value = zero_ev, .err = 2u };
        }
        struct hft_ev_add_payload p = { f->order_id, f->ttl_ticks, f->price_ticks, f->qty_lots };
        HftDecodedEvent ev = vvariant_make(HftDecodedEvent, HFT_EV_ADD_ASK, add, p);
        return (HftDecodeResult){ .is_ok = true, .value = ev, .err = 0u };
    }
    if (f->msg_kind == HFT_MSG_MODIFY_QTY) {
        if (f->qty_lots == 0u) {
            return (HftDecodeResult){ .is_ok = false, .value = zero_ev, .err = 3u };
        }
        struct hft_ev_mod_payload p = { f->order_id, f->price_ticks, f->qty_lots };
        HftDecodedEvent ev = vvariant_make(HftDecodedEvent, HFT_EV_MODIFY_QTY, mod, p);
        return (HftDecodeResult){ .is_ok = true, .value = ev, .err = 0u };
    }
    if (f->msg_kind == HFT_MSG_CANCEL) {
        struct hft_ev_cancel_payload p = { f->order_id };
        HftDecodedEvent ev = vvariant_make(HftDecodedEvent, HFT_EV_CANCEL, cancel, p);
        return (HftDecodeResult){ .is_ok = true, .value = ev, .err = 0u };
    }
    if (f->msg_kind == HFT_MSG_TRADE) {
        if (f->price_ticks == 0u || f->qty_lots == 0u) {
            return (HftDecodeResult){ .is_ok = false, .value = zero_ev, .err = 4u };
        }
        struct hft_ev_mod_payload p = { f->order_id, f->price_ticks, f->qty_lots };
        HftDecodedEvent ev = vvariant_make(HftDecodedEvent, HFT_EV_TRADE, mod, p);
        return (HftDecodeResult){ .is_ok = true, .value = ev, .err = 0u };
    }
    return (HftDecodeResult){ .is_ok = false, .value = zero_ev, .err = 5u };
}

// ===========================================================================
// Step 2: `HftOrderBook` — `@final` Class Owning Capacity & `vblocklist`
// ===========================================================================

__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface HftOrderBook {
@private
    HftOoOrderBlocklist orders;
    uint32_t            timer_to_order_idx[HFT_OO_MAX_ORDERS];
    uint64_t            traded_notional;
    uint32_t            rejected_adds;
    uint16_t            expired_count;
}
- (bool)initWithArena:(struct veriobjc_stack *)arena veriObjC(cold);

- (HftBookAddResult)addOrderId:(uint64_t)order_id
                          side:(uint16_t)side
                    priceTicks:(uint32_t)price_ticks
                       qtyLots:(uint32_t)qty_lots
                      ttlTicks:(uint64_t)ttl_ticks
                           now:(vticks)now
                        timers:(HftOoQuoteTimerWheel *)timers veriObjC(nolatency);

- (bool)modifyOrderId:(uint64_t)order_id
           priceTicks:(uint32_t)price_ticks
              qtyLots:(uint32_t)qty_lots veriObjC(nolatency);

- (bool)cancelOrderId:(uint64_t)order_id
               timers:(HftOoQuoteTimerWheel *)timers veriObjC(nolatency);

- (uint32_t)tradeOrderId:(uint64_t)order_id
          execPriceTicks:(uint32_t)price_ticks
             maxFillLots:(uint32_t)qty_lots
                  timers:(HftOoQuoteTimerWheel *)timers veriObjC(nolatency);

- (bool)expireTimerSlot:(uint32_t)tslot
             outOrderId:(uint64_t *)out_order_id veriObjC(nolatency);

- (uint32_t)rejectedAddCount veriObjC(pure, nolatency);

- (void)computeSnapshot:(struct hft_book_snapshot_v1 *)out_snap
               lastTick:(uint64_t)last_tick
           ackedBatches:(uint16_t)acked_batches veriObjC(nolatency);

- (bool)buildPersistedState:(struct hft_oo_persisted_state *)out_state
                   lastTick:(uint64_t)last_tick
               ackedBatches:(uint16_t)acked_batches veriObjC(nolatency);

- (bool)buildCompatV1PersistedState:(struct hft_persisted_state_v1 *)out_state
                           lastTick:(uint64_t)last_tick
                       ackedBatches:(uint16_t)acked_batches veriObjC(nolatency);
@end

@implementation HftOrderBook

- (bool)initWithArena:(struct veriobjc_stack *)arena veriObjC(cold) {
    if (!arena) {
        return false;
    }
    if (vblocklist_init(&self->orders, arena) != VBLOCKLIST_OK) {
        return false;
    }
    self->traded_notional = 0ULL;
    self->rejected_adds   = 0u;
    self->expired_count   = 0u;
    for (uint32_t i = 0u; i < HFT_OO_MAX_ORDERS; ++i) {
        self->timer_to_order_idx[i] = HFT_TIMER_NONE;
    }
    return true;
}

- (HftBookAddResult)addOrderId:(uint64_t)order_id
                          side:(uint16_t)side
                    priceTicks:(uint32_t)price_ticks
                       qtyLots:(uint32_t)qty_lots
                      ttlTicks:(uint64_t)ttl_ticks
                           now:(vticks)now
                        timers:(HftOoQuoteTimerWheel *)timers veriObjC(nolatency) {
    if (order_id == 0ULL || price_ticks == 0u || qty_lots == 0u ||
        (side != HFT_SIDE_BID && side != HFT_SIDE_ASK)) {
        return (HftBookAddResult){ .is_ok = false, .value = 0u, .err = HFT_BOOK_ERR_INVALID_ARG };
    }
    uint32_t new_idx = vblocklist_len(&self->orders);
    if (new_idx >= HFT_OO_MAX_ORDERS) {
        self->rejected_adds++;
        return (HftBookAddResult){ .is_ok = false, .value = 0u, .err = HFT_BOOK_ERR_CAPACITY_FULL };
    }
    struct hft_book_order *slot = vblocklist_push_slot(&self->orders);
    if (!slot) {
        self->rejected_adds++;
        return (HftBookAddResult){ .is_ok = false, .value = 0u, .err = HFT_BOOK_ERR_ARENA_EXHAUST };
    }

    uint32_t tslot = HFT_TIMER_NONE;
    if (ttl_ticks > 0ULL && timers != NULL) {
        vdeadline dl = vdeadline_after(now, (vticks){ .raw = ttl_ticks });
        if (vtimer_wheel_schedule(timers, new_idx, dl) == VTIMER_OK) {
            tslot = new_idx;
            self->timer_to_order_idx[new_idx] = new_idx;
        }
    }

    slot->order_id    = order_id;
    slot->price_ticks = price_ticks;
    slot->qty_lots    = qty_lots;
    slot->side        = side;
    slot->active      = 1u;
    slot->timer_slot  = tslot;
    slot->_pad        = 0ULL;
    return (HftBookAddResult){ .is_ok = true, .value = new_idx, .err = 0u };
}

- (bool)modifyOrderId:(uint64_t)order_id
           priceTicks:(uint32_t)price_ticks
              qtyLots:(uint32_t)qty_lots veriObjC(nolatency) {
    uint32_t total = vblocklist_len(&self->orders);
    for (uint32_t i = 0u; i < total; ++i) {
        struct hft_book_order *ord = (struct hft_book_order *)vblocklist_at(&self->orders, i);
        if (ord && ord->active != 0u && ord->order_id == order_id) {
            ord->qty_lots = qty_lots;
            if (price_ticks != 0u) {
                ord->price_ticks = price_ticks;
            }
            return true;
        }
    }
    return false;
}

- (bool)cancelOrderId:(uint64_t)order_id
               timers:(HftOoQuoteTimerWheel *)timers veriObjC(nolatency) {
    uint32_t total = vblocklist_len(&self->orders);
    for (uint32_t i = 0u; i < total; ++i) {
        struct hft_book_order *ord = (struct hft_book_order *)vblocklist_at(&self->orders, i);
        if (ord && ord->active != 0u && ord->order_id == order_id) {
            if (ord->timer_slot != HFT_TIMER_NONE && timers != NULL) {
                (void)vtimer_wheel_cancel(timers, ord->timer_slot);
                ord->timer_slot = HFT_TIMER_NONE;
            }
            ord->active = 0u;
            return true;
        }
    }
    return false;
}

- (uint32_t)tradeOrderId:(uint64_t)order_id
          execPriceTicks:(uint32_t)price_ticks
             maxFillLots:(uint32_t)qty_lots
                  timers:(HftOoQuoteTimerWheel *)timers veriObjC(nolatency) {
    uint32_t total = vblocklist_len(&self->orders);
    for (uint32_t i = 0u; i < total; ++i) {
        struct hft_book_order *ord = (struct hft_book_order *)vblocklist_at(&self->orders, i);
        if (ord && ord->active != 0u && ord->order_id == order_id) {
            uint32_t fill = (qty_lots < ord->qty_lots) ? qty_lots : ord->qty_lots;
            ord->qty_lots -= fill;
            if (ord->qty_lots == 0u) {
                if (ord->timer_slot != HFT_TIMER_NONE && timers != NULL) {
                    (void)vtimer_wheel_cancel(timers, ord->timer_slot);
                    ord->timer_slot = HFT_TIMER_NONE;
                }
                ord->active = 0u;
            }
            self->traded_notional += (uint64_t)price_ticks * (uint64_t)fill;
            return fill;
        }
    }
    return 0u;
}

- (bool)expireTimerSlot:(uint32_t)tslot
             outOrderId:(uint64_t *)out_order_id veriObjC(nolatency) {
    if (tslot >= HFT_OO_MAX_ORDERS) {
        return false;
    }
    uint32_t oidx = self->timer_to_order_idx[tslot];
    if (oidx >= HFT_OO_MAX_ORDERS) {
        return false;
    }
    struct hft_book_order *ord = (struct hft_book_order *)vblocklist_at(&self->orders, oidx);
    if (!ord || ord->active == 0u) {
        return false;
    }
    ord->active = 0u;
    ord->timer_slot = HFT_TIMER_NONE;
    self->expired_count++;
    if (out_order_id) {
        *out_order_id = ord->order_id;
    }
    return true;
}

- (uint32_t)rejectedAddCount veriObjC(pure, nolatency) {
    return self->rejected_adds;
}

- (void)computeSnapshot:(struct hft_book_snapshot_v1 *)out_snap
               lastTick:(uint64_t)last_tick
           ackedBatches:(uint16_t)acked_batches veriObjC(nolatency) {
    if (!out_snap) {
        return;
    }
    __builtin_memset(out_snap, 0, sizeof(*out_snap));
    out_snap->last_tick       = last_tick;
    out_snap->traded_notional = self->traded_notional;
    out_snap->expired_count   = self->expired_count;
    out_snap->acked_batches   = acked_batches;

    uint32_t best_bid = 0u;
    uint32_t best_bid_qty = 0u;
    uint32_t best_ask = 0u;
    uint32_t best_ask_qty = 0u;
    uint32_t active_n = 0u;

    uint32_t total = vblocklist_len(&self->orders);
    for (uint32_t i = 0u; i < total; ++i) {
        const struct hft_book_order *ord =
            (const struct hft_book_order *)vblocklist_at(&self->orders, i);
        if (!ord || ord->active == 0u || ord->qty_lots == 0u) {
            continue;
        }
        active_n++;
        if (ord->side == HFT_SIDE_BID) {
            if (ord->price_ticks > best_bid) {
                best_bid = ord->price_ticks;
                best_bid_qty = ord->qty_lots;
            } else if (ord->price_ticks == best_bid) {
                best_bid_qty += ord->qty_lots;
            }
        } else if (ord->side == HFT_SIDE_ASK) {
            if (best_ask == 0u || ord->price_ticks < best_ask) {
                best_ask = ord->price_ticks;
                best_ask_qty = ord->qty_lots;
            } else if (ord->price_ticks == best_ask) {
                best_ask_qty += ord->qty_lots;
            }
        }
    }

    out_snap->best_bid_ticks     = best_bid;
    out_snap->best_bid_lots      = best_bid_qty;
    out_snap->best_ask_ticks     = best_ask;
    out_snap->best_ask_lots      = best_ask_qty;
    out_snap->active_order_count = active_n;
}

- (bool)buildPersistedState:(struct hft_oo_persisted_state *)out_state
                   lastTick:(uint64_t)last_tick
               ackedBatches:(uint16_t)acked_batches veriObjC(nolatency) {
    if (!out_state) {
        return false;
    }
    uint32_t total = vblocklist_len(&self->orders);
    if (total > HFT_OO_MAX_ORDERS) {
        return false;
    }
    __builtin_memset(out_state, 0, sizeof(*out_state));
    [self computeSnapshot:&out_state->summary lastTick:last_tick ackedBatches:acked_batches];
    for (uint32_t i = 0u; i < total; ++i) {
        const struct hft_book_order *ord =
            (const struct hft_book_order *)vblocklist_at(&self->orders, i);
        if (ord) {
            out_state->slots[i].order_id_lo = (uint32_t)ord->order_id;
            out_state->slots[i].price_ticks = ord->price_ticks;
            out_state->slots[i].qty_lots    = ord->qty_lots;
            out_state->slots[i].side        = ord->side;
            out_state->slots[i].active      = ord->active;
        }
    }
    return true;
}

- (bool)buildCompatV1PersistedState:(struct hft_persisted_state_v1 *)out_state
                           lastTick:(uint64_t)last_tick
                       ackedBatches:(uint16_t)acked_batches veriObjC(nolatency) {
    if (!out_state) {
        return false;
    }
    uint32_t total = vblocklist_len(&self->orders);
    // Fail closed instead of silently truncating orders beyond the 8-slot V1 frame.
    if (total > HFT_SNAPSHOT_MAX_ORDERS) {
        return false;
    }
    __builtin_memset(out_state, 0, sizeof(*out_state));
    [self computeSnapshot:&out_state->summary lastTick:last_tick ackedBatches:acked_batches];
    for (uint32_t i = 0u; i < total; ++i) {
        const struct hft_book_order *ord =
            (const struct hft_book_order *)vblocklist_at(&self->orders, i);
        if (ord) {
            out_state->slots[i].order_id_lo = (uint32_t)ord->order_id;
            out_state->slots[i].price_ticks = ord->price_ticks;
            out_state->slots[i].qty_lots    = ord->qty_lots;
            out_state->slots[i].side        = ord->side;
            out_state->slots[i].active      = ord->active;
        }
    }
    return true;
}

@end

// ===========================================================================
// Step 1: `HftPollable` `@sealed` Hierarchy & Base-Pointer Runloop Adapter
// ===========================================================================

__attribute__((objc_root_class))
veriObjC(sealed)
@interface HftPollable {
@protected
    uint32_t poll_slot_id;
}
- (HftPollResult)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency);
@end

@implementation HftPollable
- (HftPollResult)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency) {
    (void)now;
    (void)budget;
    return (HftPollResult){ .is_ok = true, .value = 0u, .err = 0u };
}
@end

// --- Subclass 0: Quote TTL Timer Expiry Pollable ---------------------------

veriObjC(sealed, final)
@interface HftQuoteTimerPollable : HftPollable {
@private
    HftOoQuoteTimerWheel *timers;
    HftOrderBook         *book;
    HftOoTrafficJournal  *journal;
    uint64_t             *last_event_tick;
}
- (void)initWithTimers:(HftOoQuoteTimerWheel *)timers_ptr
                  book:(HftOrderBook *)book_ptr
               journal:(HftOoTrafficJournal *)journal_ptr
              lastTick:(uint64_t *)last_tick_ptr veriObjC(cold);
- (HftPollResult)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency);
@end

@implementation HftQuoteTimerPollable

- (void)initWithTimers:(HftOoQuoteTimerWheel *)timers_ptr
                  book:(HftOrderBook *)book_ptr
               journal:(HftOoTrafficJournal *)journal_ptr
              lastTick:(uint64_t *)last_tick_ptr veriObjC(cold) {
    self->poll_slot_id    = 0u;
    self->timers          = timers_ptr;
    self->book            = book_ptr;
    self->journal         = journal_ptr;
    self->last_event_tick = last_tick_ptr;
}

- (HftPollResult)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency) {
    if (!self->timers || !self->book || !self->journal || !self->last_event_tick) {
        return (HftPollResult){ .is_ok = false, .value = 0u, .err = HFT_POLL_ERR_INVALID_STATE };
    }
    uint32_t expired_ids[16];
    uint32_t cap = (budget <= 16u) ? budget : 16u;
    uint32_t fired = 0u;
    if (vrunloop_poll_timers(self->timers, now, expired_ids, cap, &fired) != VRUNLOOP_OK) {
        return (HftPollResult){ .is_ok = true, .value = 0u, .err = 0u };
    }
    for (uint32_t i = 0u; i < fired; ++i) {
        if (self->journal->core.count >= self->journal->core.capacity) {
            return (HftPollResult){ .is_ok = false, .value = i, .err = HFT_POLL_ERR_JOURNAL_FULL };
        }
        uint64_t expired_order_id = 0ULL;
        if ([self->book expireTimerSlot:expired_ids[i] outOrderId:&expired_order_id]) {
            *self->last_event_tick = now.raw;
            struct hft_timer_expire_jrec jrec = { .order_id = expired_order_id };
            if (vjournal_append_raw(
                    self->journal, now, VJOURNAL_SRC_SPSC,
                    HFT_JSRC_TIMER_EXPIRE, &jrec, sizeof(jrec)) != VJOURNAL_OK) {
                return (HftPollResult){ .is_ok = false, .value = i, .err = HFT_POLL_ERR_JOURNAL_FULL };
            }
        }
    }
    return (HftPollResult){ .is_ok = true, .value = fired, .err = 0u };
}

@end

// --- Subclass 1: Wire DMA Market-Data Receiver Pollable --------------------

veriObjC(sealed, final)
@interface HftMarketDataRxPollable : HftPollable {
@private
    HftOoInboundDmaRing  *rx_ring;
    HftOoOutboundDmaRing *tx_ring;
    HftOrderBook         *book;
    HftOoQuoteTimerWheel *timers;
    HftOoTrafficJournal  *journal;
    HftOoAuditBatchEx    *audit_batch;
    uint64_t             *last_event_tick;
    uint16_t             *acked_batches;
    uint32_t              rejected_wire_adds;
}
- (void)initWithRxRing:(HftOoInboundDmaRing *)rx_ptr
                txRing:(HftOoOutboundDmaRing *)tx_ptr
                  book:(HftOrderBook *)book_ptr
                timers:(HftOoQuoteTimerWheel *)timers_ptr
               journal:(HftOoTrafficJournal *)journal_ptr
            auditBatch:(HftOoAuditBatchEx *)batch_ptr
              lastTick:(uint64_t *)last_tick_ptr
          ackedBatches:(uint16_t *)acked_ptr veriObjC(cold);
- (HftPollResult)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency);
@end

@implementation HftMarketDataRxPollable

- (void)initWithRxRing:(HftOoInboundDmaRing *)rx_ptr
                txRing:(HftOoOutboundDmaRing *)tx_ptr
                  book:(HftOrderBook *)book_ptr
                timers:(HftOoQuoteTimerWheel *)timers_ptr
               journal:(HftOoTrafficJournal *)journal_ptr
            auditBatch:(HftOoAuditBatchEx *)batch_ptr
              lastTick:(uint64_t *)last_tick_ptr
          ackedBatches:(uint16_t *)acked_ptr veriObjC(cold) {
    self->poll_slot_id       = 1u;
    self->rx_ring            = rx_ptr;
    self->tx_ring            = tx_ptr;
    self->book               = book_ptr;
    self->timers             = timers_ptr;
    self->journal            = journal_ptr;
    self->audit_batch        = batch_ptr;
    self->last_event_tick    = last_tick_ptr;
    self->acked_batches      = acked_ptr;
    self->rejected_wire_adds = 0u;
}

- (HftPollResult)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency) {
    if (!self->rx_ring || !self->tx_ring || !self->book || !self->timers ||
        !self->journal || !self->audit_batch || !self->last_event_tick || !self->acked_batches) {
        return (HftPollResult){ .is_ok = false, .value = 0u, .err = HFT_POLL_ERR_INVALID_STATE };
    }
    struct hft_wire_frame rx_frames[8];
    uint32_t rx_lens[8];
    uint32_t max_rx = (budget <= 8u) ? budget : 8u;
    uint32_t drained = 0u;

    if (vrunloop_drain_dma_ring(
            self->rx_ring, rx_frames, sizeof(struct hft_wire_frame),
            max_rx, rx_lens, &drained) != VRUNLOOP_OK || drained == 0u) {
        return (HftPollResult){ .is_ok = true, .value = 0u, .err = 0u };
    }

    bool book_changed = false;
    for (uint32_t i = 0u; i < drained; ++i) {
        if (rx_lens[i] != sizeof(struct hft_wire_frame)) {
            continue;
        }
        HftDecodeResult dec = hft_oo_decode_wire_frame(&rx_frames[i]);
        if (vresult_is_ok(dec)) {
            HftDecodedEvent ev = vresult_unwrap_checked(dec);

            // Fail closed BEFORE mutating OrderBook if the journal cannot record
            // both this wire event and the trailing TOB DMA tick.
            if (self->journal->core.count + 1u >= self->journal->core.capacity) {
                return (HftPollResult){ .is_ok = false, .value = i, .err = HFT_POLL_ERR_JOURNAL_FULL };
            }

            vmatch(ev) {
                case HFT_EV_ADD_BID:
                case HFT_EV_ADD_ASK: {
                    uint16_t side = (ev.tag == HFT_EV_ADD_BID) ? HFT_SIDE_BID : HFT_SIDE_ASK;
                    // Capacity check runs BEFORE journal append: rejected full-book
                    // adds never produce phantom WIRE_RX mutations in the journal.
                    HftBookAddResult add_res = [self->book addOrderId:ev.payload.add.order_id
                                                                 side:side
                                                           priceTicks:ev.payload.add.price_ticks
                                                              qtyLots:ev.payload.add.qty_lots
                                                             ttlTicks:ev.payload.add.ttl_ticks
                                                                  now:now
                                                               timers:self->timers];
                    if (vresult_is_ok(add_res)) {
                        (void)vresult_unwrap_checked(add_res);
                        if (vjournal_append_raw(
                                self->journal, now, VJOURNAL_SRC_DMA_RING,
                                HFT_JSRC_WIRE_RX, &rx_frames[i],
                                sizeof(struct hft_wire_frame)) != VJOURNAL_OK) {
                            return (HftPollResult){
                                .is_ok = false, .value = i, .err = HFT_POLL_ERR_JOURNAL_FULL
                            };
                        }
                        *self->last_event_tick = now.raw;
                        book_changed = true;
                    } else {
                        self->rejected_wire_adds++;
                    }
                    break;
                }
                case HFT_EV_MODIFY_QTY: {
                    if (vjournal_append_raw(
                            self->journal, now, VJOURNAL_SRC_DMA_RING,
                            HFT_JSRC_WIRE_RX, &rx_frames[i],
                            sizeof(struct hft_wire_frame)) != VJOURNAL_OK) {
                        return (HftPollResult){
                            .is_ok = false, .value = i, .err = HFT_POLL_ERR_JOURNAL_FULL
                        };
                    }
                    *self->last_event_tick = now.raw;
                    book_changed = true;
                    (void)[self->book modifyOrderId:ev.payload.mod.order_id
                                         priceTicks:ev.payload.mod.price_ticks
                                            qtyLots:ev.payload.mod.qty_lots];
                    break;
                }
                case HFT_EV_CANCEL: {
                    if (vjournal_append_raw(
                            self->journal, now, VJOURNAL_SRC_DMA_RING,
                            HFT_JSRC_WIRE_RX, &rx_frames[i],
                            sizeof(struct hft_wire_frame)) != VJOURNAL_OK) {
                        return (HftPollResult){
                            .is_ok = false, .value = i, .err = HFT_POLL_ERR_JOURNAL_FULL
                        };
                    }
                    *self->last_event_tick = now.raw;
                    book_changed = true;
                    (void)[self->book cancelOrderId:ev.payload.cancel.order_id
                                             timers:self->timers];
                    break;
                }
                case HFT_EV_TRADE: {
                    if (vjournal_append_raw(
                            self->journal, now, VJOURNAL_SRC_DMA_RING,
                            HFT_JSRC_WIRE_RX, &rx_frames[i],
                            sizeof(struct hft_wire_frame)) != VJOURNAL_OK) {
                        return (HftPollResult){
                            .is_ok = false, .value = i, .err = HFT_POLL_ERR_JOURNAL_FULL
                        };
                    }
                    *self->last_event_tick = now.raw;
                    book_changed = true;
                    uint32_t fill = [self->book tradeOrderId:ev.payload.mod.order_id
                                              execPriceTicks:ev.payload.mod.price_ticks
                                                 maxFillLots:ev.payload.mod.qty_lots
                                                      timers:self->timers];
                    if (fill > 0u) {
                        struct hft_audit_req req = {
                            .order_id    = ev.payload.mod.order_id,
                            .price_ticks = ev.payload.mod.price_ticks,
                            .fill_lots   = fill
                        };
                        (void)vbatch_submit_steady(self->audit_batch, req);
                    }
                    break;
                }
            }
        }
    }

    if (book_changed) {
        if ((self->tx_ring->head - self->tx_ring->tail) >= self->tx_ring->ring_cap) {
            uint8_t discard[32];
            uint32_t dlen = 0u;
            (void)vdma_ring_poll(self->tx_ring, discard, sizeof(discard), &dlen);
        }
        struct hft_book_snapshot_v1 snap;
        [self->book computeSnapshot:&snap
                           lastTick:*self->last_event_tick
                       ackedBatches:*self->acked_batches];
        struct hft_tob_tick tob = {
            .emit_ticks     = now.raw,
            .best_bid_ticks = snap.best_bid_ticks,
            .best_ask_ticks = snap.best_ask_ticks,
            .best_bid_lots  = snap.best_bid_lots,
            .best_ask_lots  = snap.best_ask_lots
        };
        if (vjournal_submit_dma(
                self->journal, now, HFT_JSRC_TOB_DMA_TX,
                self->tx_ring, &tob, sizeof(tob)) != VJOURNAL_OK) {
            return (HftPollResult){ .is_ok = false, .value = drained, .err = HFT_POLL_ERR_JOURNAL_FULL };
        }
    }

    return (HftPollResult){ .is_ok = true, .value = drained, .err = 0u };
}

@end

// --- Subclass 2: Non-Blocking Cold-Batch Completion Pollable ---------------

veriObjC(sealed, final)
@interface HftBatchAckPollable : HftPollable {
@private
    HftOoAuditBatchEx   *audit_batch;
    HftOoTrafficJournal *journal;
    uint16_t            *acked_batches;
    uint64_t            *last_event_tick;
}
- (void)initWithBatch:(HftOoAuditBatchEx *)batch_ptr
              journal:(HftOoTrafficJournal *)journal_ptr
         ackedBatches:(uint16_t *)acked_ptr
             lastTick:(uint64_t *)last_tick_ptr veriObjC(cold);
- (HftPollResult)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency);
@end

@implementation HftBatchAckPollable

- (void)initWithBatch:(HftOoAuditBatchEx *)batch_ptr
              journal:(HftOoTrafficJournal *)journal_ptr
         ackedBatches:(uint16_t *)acked_ptr
             lastTick:(uint64_t *)last_tick_ptr veriObjC(cold) {
    self->poll_slot_id    = 2u;
    self->audit_batch     = batch_ptr;
    self->journal         = journal_ptr;
    self->acked_batches   = acked_ptr;
    self->last_event_tick = last_tick_ptr;
}

- (HftPollResult)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency) {
    if (!self->audit_batch || !self->journal || !self->acked_batches || !self->last_event_tick) {
        return (HftPollResult){ .is_ok = false, .value = 0u, .err = HFT_POLL_ERR_INVALID_STATE };
    }
    struct hft_audit_ack acks[8];
    uint32_t cap = (budget <= 8u) ? budget : 8u;
    uint32_t drained = 0u;
    if (vbatch_poll_completions_steady(self->audit_batch, acks, cap, &drained) != VBATCH_OK) {
        return (HftPollResult){ .is_ok = true, .value = 0u, .err = 0u };
    }
    if (drained > 0u) {
        struct hft_batch_ack_jrec jrec = { .ack_count = drained, ._pad = 0u };
        if (vjournal_append_raw(
                self->journal, now, VJOURNAL_SRC_SPSC,
                HFT_JSRC_BATCH_ACK, &jrec, sizeof(jrec)) != VJOURNAL_OK) {
            return (HftPollResult){ .is_ok = false, .value = drained, .err = HFT_POLL_ERR_JOURNAL_FULL };
        }
        *self->acked_batches = (uint16_t)(*self->acked_batches + (uint16_t)drained);
        *self->last_event_tick = now.raw;
    }
    return (HftPollResult){ .is_ok = true, .value = drained, .err = 0u };
}

@end

// --- Polymorphic `HftPollable *` Runloop (`@final` Class; `<vstd/runloop.h>` Untouched)

vspan_def(HftPollableSpan, HftPollable *);

__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface HftPollableRunloop {
@private
    HftPollable *slots[HFT_OO_POLLABLE_COUNT];
    uint32_t     budgets[HFT_OO_POLLABLE_COUNT];
    uint32_t     count;
    vticks       last_step_tick;
    uint64_t     step_seq;
}
- (void)initAtTick:(vticks)start_tick veriObjC(cold);
- (bool)registerPollable:(HftPollable *)pollable budget:(uint32_t)budget veriObjC(cold);
- (vrunloop_status_t)stepAt:(vticks)now
                      trace:(struct vrunloop_step_result *)out_trace veriObjC(nolatency);
@end

@implementation HftPollableRunloop

- (void)initAtTick:(vticks)start_tick veriObjC(cold) {
    for (uint32_t i = 0u; i < HFT_OO_POLLABLE_COUNT; ++i) {
        self->slots[i]   = (HftPollable *)NULL;
        self->budgets[i] = 0u;
    }
    self->count          = 0u;
    self->last_step_tick = start_tick;
    self->step_seq       = 0ULL;
}

- (bool)registerPollable:(HftPollable *)pollable budget:(uint32_t)budget veriObjC(cold) {
    if (!pollable || budget == 0u || budget > VRUNLOOP_LMAX_CAP ||
        self->count >= HFT_OO_POLLABLE_COUNT) {
        return false;
    }
    self->slots[self->count]   = pollable;
    self->budgets[self->count] = budget;
    self->count += 1u;
    return true;
}

- (vrunloop_status_t)stepAt:(vticks)now
                      trace:(struct vrunloop_step_result *)out_trace veriObjC(nolatency) {
    if (vticks_lt(now, self->last_step_tick)) {
        return VRUNLOOP_ERR_CLOCK_REGRESSION;
    }

    HftPollableSpan pollables = vspan_from_array(HftPollableSpan, self->slots);
    uint32_t total_work = 0u;
    for (size_t i = 0u; i < (size_t)self->count && i < pollables.len; ++i) {
        HftPollable **p_slot = vspan_at(&pollables, i);
        uint32_t budget = self->budgets[i];
        if (p_slot && *p_slot) {
            HftPollResult res = [*p_slot poll:now budget:budget];
            if (vresult_is_ok(res)) {
                uint32_t work = vresult_unwrap_checked(res);
                if (work > budget) {
                    return VRUNLOOP_ERR_BUDGET_EXCEEDED;
                }
                total_work += work;
            } else {
                return VRUNLOOP_ERR_INVALID_ARG;
            }
        }
    }

    self->last_step_tick = now;
    self->step_seq += 1ULL;
    if (out_trace) {
        __builtin_memset(out_trace, 0, sizeof(*out_trace));
        out_trace->tick           = now;
        out_trace->step_seq       = self->step_seq;
        out_trace->pollable_count = self->count;
        out_trace->total_work     = total_work;
    }
    return VRUNLOOP_OK;
}

@end

// --- `HftFeedPipeline` (`@final` Class Owning Boot, Steady & Cold Lifecycle)

static inline bool hft_oo_cold_audit_handler_(const void *req_raw, void *resp_raw, void *ctx) {
    const struct hft_audit_req *req = (const struct hft_audit_req *)req_raw;
    struct hft_audit_ack *ack = (struct hft_audit_ack *)resp_raw;
    uint64_t *persisted_lots = (uint64_t *)ctx;
    if (persisted_lots) {
        *persisted_lots += (uint64_t)req->fill_lots;
    }
    ack->order_id  = req->order_id;
    ack->status_ok = 1u;
    ack->fill_lots = req->fill_lots;
    return true;
}

__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface HftFeedPipeline {
@private
    // Boot-time calibrated & capability-sealed resources (7a.1 + 7a.2)
    uint64_t                   vclock_ticks;
    struct sys0_virtual_clock *vclock;
    struct sys0_clock_cal      clock_cal;
    vcore_set                  core_cap;
    varena_cap                 arena_cap;
    vmap_cap                   map_cap;

    // Kit rings/wheels/journal/batch + boot-bound @sealed objects
    HftOoInboundDmaRing        rx_ring;
    HftOoOutboundDmaRing       tx_ring;
    HftOoQuoteTimerWheel       timers;
    HftOoTrafficJournal        journal;
    HftOoAuditBatchEx          audit_batch;

    HftOrderBook              *book;
    HftPollableRunloop        *runloop;

    uint64_t                   last_event_tick;
    uint64_t                   cold_persisted_lots;
    uint16_t                   acked_batches;
}
// Per LG-011 (`docs/veriobjc-lowlatency-frictions.md`), the owning `@cold` frame
// allocates `HftFeedPipeline`, `HftOrderBook`, `HftPollableRunloop`, and the three
// `HftPollable` subclasses on `steady_arena` at one shared lexical depth and binds
// them into `HftFeedPipeline` here.
- (bool)bootWithClock:(struct sys0_virtual_clock *)vclock_ptr
             arenaCap:(varena_cap)boot_arena_cap
          steadyArena:(struct veriobjc_stack *)steady_arena
         initialTicks:(uint64_t)initial_ticks
                 book:(HftOrderBook *)book_obj
              runloop:(HftPollableRunloop *)runloop_obj
            timerPoll:(HftQuoteTimerPollable *)timer_poll
               rxPoll:(HftMarketDataRxPollable *)rx_poll
              ackPoll:(HftBatchAckPollable *)ack_poll veriObjC(cold, effect_io);

- (bool)enqueueWireFrame:(struct hft_wire_frame)frame veriObjC(nolatency);
- (bool)stepSteady veriObjC(nolatency);
- (bool)hotStep:(struct hft_wire_frame)wire_msg veriObjC(nolatency);

- (HftBookAddResult)tryDirectAddOrderId:(uint64_t)order_id
                                   side:(uint16_t)side
                             priceTicks:(uint32_t)price_ticks
                                qtyLots:(uint32_t)qty_lots
                               ttlTicks:(uint64_t)ttl_ticks veriObjC(nolatency);
- (uint32_t)rejectedAddCount veriObjC(nolatency);

- (void)computeSnapshot:(struct hft_book_snapshot_v1 *)out_snap veriObjC(nolatency);
- (size_t)serializeStateVobj:(void *)out_buf cap:(size_t)out_cap veriObjC(nolatency);
- (bool)markCheckpointSteady:(void *)out_state_vobj
                         cap:(size_t)out_cap
                     written:(size_t *)out_written
                         seq:(uint64_t *)out_checkpoint_seq veriObjC(nolatency);

- (size_t)serializeCompatV1StateVobj:(void *)out_buf cap:(size_t)out_cap veriObjC(nolatency);
- (bool)markCompatV1CheckpointSteady:(void *)out_state_vobj
                                 cap:(size_t)out_cap
                             written:(size_t *)out_written
                                 seq:(uint64_t *)out_checkpoint_seq veriObjC(nolatency);

- (size_t)exportJournalVobj:(void *)out_buf cap:(size_t)out_cap veriObjC(nolatency);
- (bool)drainColdAuditOnce:(uint32_t *)out_drained veriObjC(cold, effect_io, effect_blocking);
@end

@implementation HftFeedPipeline

- (bool)bootWithClock:(struct sys0_virtual_clock *)vclock_ptr
             arenaCap:(varena_cap)boot_arena_cap
          steadyArena:(struct veriobjc_stack *)steady_arena
         initialTicks:(uint64_t)initial_ticks
                 book:(HftOrderBook *)book_obj
              runloop:(HftPollableRunloop *)runloop_obj
            timerPoll:(HftQuoteTimerPollable *)timer_poll
               rxPoll:(HftMarketDataRxPollable *)rx_poll
              ackPoll:(HftBatchAckPollable *)ack_poll veriObjC(cold, effect_io) {
    if (!vclock_ptr || !steady_arena || !book_obj || !runloop_obj ||
        !timer_poll || !rx_poll || !ack_poll) {
        return false;
    }

    self->vclock_ticks        = initial_ticks;
    self->last_event_tick     = initial_ticks;
    self->cold_persisted_lots = 0ULL;
    self->acked_batches       = 0u;
    vclock_ptr->read_fn       = hft_oo_vclock_read_cb_;
    vclock_ptr->ctx           = &self->vclock_ticks;
    self->vclock              = vclock_ptr;

    vticks start_vt = { .raw = initial_ticks };
    if (!sys0_clock_cal_init(&self->clock_cal, 1000000000ULL, start_vt)) {
        return false;
    }

    self->core_cap  = sys0_boot_reserve_cores(0x3ULL, 0u);
    self->arena_cap = boot_arena_cap;
    self->map_cap   = sys0_boot_map_from_arena(
        self->arena_cap, SYS0_MAP_FLAG_READ | SYS0_MAP_FLAG_WRITE | SYS0_MAP_FLAG_PINNED);

    if (!sys0_core_set_is_valid(self->core_cap) ||
        !sys0_arena_cap_is_valid(self->arena_cap) ||
        !sys0_map_cap_is_valid(self->map_cap)) {
        return false;
    }

    vdma_ring_init(&self->rx_ring);
    vdma_ring_init(&self->tx_ring);
    vtimer_wheel_init(&self->timers, start_vt);
    vjournal_init(&self->journal, start_vt);
    if (vbatch_exchange_init(&self->audit_batch) != VBATCH_OK) {
        return false;
    }

    if (![book_obj initWithArena:steady_arena]) {
        return false;
    }
    self->book    = book_obj;
    self->runloop = runloop_obj;
    [self->runloop initAtTick:start_vt];

    [timer_poll initWithTimers:&self->timers
                          book:self->book
                       journal:&self->journal
                      lastTick:&self->last_event_tick];
    [rx_poll initWithRxRing:&self->rx_ring
                     txRing:&self->tx_ring
                       book:self->book
                     timers:&self->timers
                    journal:&self->journal
                 auditBatch:&self->audit_batch
                   lastTick:&self->last_event_tick
               ackedBatches:&self->acked_batches];
    [ack_poll initWithBatch:&self->audit_batch
                    journal:&self->journal
               ackedBatches:&self->acked_batches
                   lastTick:&self->last_event_tick];

    if (![self->runloop registerPollable:timer_poll budget:16u] ||
        ![self->runloop registerPollable:rx_poll budget:8u] ||
        ![self->runloop registerPollable:ack_poll budget:8u]) {
        return false;
    }
    return true;
}

- (bool)enqueueWireFrame:(struct hft_wire_frame)frame veriObjC(nolatency) {
    return vdma_ring_submit(&self->rx_ring, &frame, sizeof(frame));
}

- (bool)stepSteady veriObjC(nolatency) {
    if (!self->vclock || !self->runloop) {
        return false;
    }
    vticks now = sys0_virtual_clock_read(self->vclock);
    struct vrunloop_step_result trace;
    return [self->runloop stepAt:now trace:&trace] == VRUNLOOP_OK;
}

- (bool)hotStep:(struct hft_wire_frame)wire_msg veriObjC(nolatency) {
    if (![self enqueueWireFrame:wire_msg]) {
        return false;
    }
    return [self stepSteady];
}

- (HftBookAddResult)tryDirectAddOrderId:(uint64_t)order_id
                                   side:(uint16_t)side
                             priceTicks:(uint32_t)price_ticks
                                qtyLots:(uint32_t)qty_lots
                               ttlTicks:(uint64_t)ttl_ticks veriObjC(nolatency) {
    if (!self->book || !self->vclock) {
        return (HftBookAddResult){ .is_ok = false, .value = 0u, .err = HFT_BOOK_ERR_INVALID_ARG };
    }
    vticks now = sys0_virtual_clock_read(self->vclock);
    return [self->book addOrderId:order_id
                             side:side
                       priceTicks:price_ticks
                          qtyLots:qty_lots
                         ttlTicks:ttl_ticks
                              now:now
                           timers:&self->timers];
}

- (uint32_t)rejectedAddCount veriObjC(nolatency) {
    if (!self->book) {
        return 0u;
    }
    return [self->book rejectedAddCount];
}

- (void)computeSnapshot:(struct hft_book_snapshot_v1 *)out_snap veriObjC(nolatency) {
    if (!self->book || !out_snap) {
        return;
    }
    [self->book computeSnapshot:out_snap
                       lastTick:self->last_event_tick
                   ackedBatches:self->acked_batches];
}

- (size_t)serializeStateVobj:(void *)out_buf cap:(size_t)out_cap veriObjC(nolatency) {
    if (!self->book || !out_buf) {
        return 0u;
    }
    struct hft_oo_persisted_state st;
    if (![self->book buildPersistedState:&st
                                lastTick:self->last_event_tick
                            ackedBatches:self->acked_batches]) {
        return 0u;
    }
    return veriobjc_to_bytes(
        &st, (uint32_t)sizeof(st), 1u, HFT_OO_BOOK_SNAPSHOT_TAG, out_buf, out_cap);
}

- (bool)markCheckpointSteady:(void *)out_state_vobj
                         cap:(size_t)out_cap
                     written:(size_t *)out_written
                         seq:(uint64_t *)out_checkpoint_seq veriObjC(nolatency) {
    if (!self->book || !self->vclock || !out_state_vobj) {
        return false;
    }
    vticks now = sys0_virtual_clock_read(self->vclock);
    struct hft_oo_persisted_state st;
    if (![self->book buildPersistedState:&st
                                lastTick:self->last_event_tick
                            ackedBatches:self->acked_batches]) {
        return false;
    }
    struct veriobjc_journal_checkpoint_v1 desc;
    if (vjournal_mark_checkpoint(
            &self->journal, now, HFT_JSRC_CHECKPOINT,
            &st, sizeof(st), 1u, HFT_OO_BOOK_SNAPSHOT_TAG,
            out_state_vobj, out_cap, out_written, &desc) != VJOURNAL_OK) {
        return false;
    }
    if (out_checkpoint_seq) {
        *out_checkpoint_seq = desc.journal_seq;
    }
    return true;
}

- (size_t)serializeCompatV1StateVobj:(void *)out_buf cap:(size_t)out_cap veriObjC(nolatency) {
    if (!self->book || !out_buf) {
        return 0u;
    }
    struct hft_persisted_state_v1 st;
    if (![self->book buildCompatV1PersistedState:&st
                                        lastTick:self->last_event_tick
                                    ackedBatches:self->acked_batches]) {
        return 0u;
    }
    return veriobjc_to_bytes(
        &st, (uint32_t)sizeof(st), 1u, HFT_BOOK_SNAPSHOT_V1_TAG, out_buf, out_cap);
}

- (bool)markCompatV1CheckpointSteady:(void *)out_state_vobj
                                 cap:(size_t)out_cap
                             written:(size_t *)out_written
                                 seq:(uint64_t *)out_checkpoint_seq veriObjC(nolatency) {
    if (!self->book || !self->vclock || !out_state_vobj) {
        return false;
    }
    vticks now = sys0_virtual_clock_read(self->vclock);
    struct hft_persisted_state_v1 st;
    if (![self->book buildCompatV1PersistedState:&st
                                        lastTick:self->last_event_tick
                                    ackedBatches:self->acked_batches]) {
        return false;
    }
    struct veriobjc_journal_checkpoint_v1 desc;
    if (vjournal_mark_checkpoint(
            &self->journal, now, HFT_JSRC_CHECKPOINT,
            &st, sizeof(st), 1u, HFT_BOOK_SNAPSHOT_V1_TAG,
            out_state_vobj, out_cap, out_written, &desc) != VJOURNAL_OK) {
        return false;
    }
    if (out_checkpoint_seq) {
        *out_checkpoint_seq = desc.journal_seq;
    }
    return true;
}

- (size_t)exportJournalVobj:(void *)out_buf cap:(size_t)out_cap veriObjC(nolatency) {
    if (!out_buf) {
        return 0u;
    }
    size_t written = 0u;
    if (vjournal_to_bytes(&self->journal, out_buf, out_cap, &written) != VJOURNAL_OK) {
        return 0u;
    }
    return written;
}

- (bool)drainColdAuditOnce:(uint32_t *)out_drained veriObjC(cold, effect_io, effect_blocking) {
    return vbatch_cold_drain_batch(
               &self->audit_batch, 16u, hft_oo_cold_audit_handler_,
               &self->cold_persisted_lots, NULL, NULL, out_drained) == VBATCH_OK;
}

@end

// ===========================================================================
// Offline Deterministic Replay State Machine (Shared `HFT_OO_MAX_ORDERS = 64`)
// ===========================================================================

static inline void hft_oo_replay_recompute_slots_(
    struct hft_book_snapshot_v1 *summary,
    const struct hft_compact_order_v1 *slots,
    uint32_t max_slots
) {
    uint32_t best_bid = 0u;
    uint32_t best_bid_qty = 0u;
    uint32_t best_ask = 0u;
    uint32_t best_ask_qty = 0u;
    uint32_t active_n = 0u;

    for (uint32_t i = 0u; i < max_slots; ++i) {
        const struct hft_compact_order_v1 *ord = &slots[i];
        if (ord->order_id_lo == 0u || ord->active == 0u || ord->qty_lots == 0u) {
            continue;
        }
        active_n++;
        if (ord->side == HFT_SIDE_BID) {
            if (ord->price_ticks > best_bid) {
                best_bid = ord->price_ticks;
                best_bid_qty = ord->qty_lots;
            } else if (ord->price_ticks == best_bid) {
                best_bid_qty += ord->qty_lots;
            }
        } else if (ord->side == HFT_SIDE_ASK) {
            if (best_ask == 0u || ord->price_ticks < best_ask) {
                best_ask = ord->price_ticks;
                best_ask_qty = ord->qty_lots;
            } else if (ord->price_ticks == best_ask) {
                best_ask_qty += ord->qty_lots;
            }
        }
    }

    summary->best_bid_ticks     = best_bid;
    summary->best_bid_lots      = best_bid_qty;
    summary->best_ask_ticks     = best_ask;
    summary->best_ask_lots      = best_ask_qty;
    summary->active_order_count = active_n;
}

static inline struct hft_compact_order_v1 *hft_oo_replay_find_active_slot_(
    struct hft_compact_order_v1 *slots,
    uint32_t max_slots,
    uint32_t order_id_lo
) {
    for (uint32_t i = 0u; i < max_slots; ++i) {
        if (slots[i].active != 0u && slots[i].order_id_lo == order_id_lo) {
            return &slots[i];
        }
    }
    return (struct hft_compact_order_v1 *)NULL;
}

static inline bool hft_oo_replay_apply_to_slots_(
    const struct veriobjc_journal_record_v1 *rec,
    struct hft_book_snapshot_v1 *summary,
    struct hft_compact_order_v1 *slots,
    uint32_t max_slots
) {
    if (!summary || !slots || !rec) {
        return false;
    }
    if (rec->source_kind == VJOURNAL_SRC_CHECKPOINT) {
        return true;
    }
    if (rec->source_id == HFT_JSRC_TOB_DMA_TX) {
        return rec->payload_len == sizeof(struct hft_tob_tick);
    }
    if (rec->source_id == HFT_JSRC_TIMER_EXPIRE) {
        if (rec->payload_len != sizeof(struct hft_timer_expire_jrec)) {
            return false;
        }
        struct hft_timer_expire_jrec jrec;
        __builtin_memcpy(&jrec, rec->payload, sizeof(jrec));
        struct hft_compact_order_v1 *ord =
            hft_oo_replay_find_active_slot_(slots, max_slots, (uint32_t)jrec.order_id);
        if (ord) {
            ord->active = 0u;
            summary->expired_count++;
            summary->last_tick = rec->tick_raw;
            hft_oo_replay_recompute_slots_(summary, slots, max_slots);
        }
        return true;
    }
    if (rec->source_id == HFT_JSRC_BATCH_ACK) {
        if (rec->payload_len != sizeof(struct hft_batch_ack_jrec)) {
            return false;
        }
        struct hft_batch_ack_jrec jrec;
        __builtin_memcpy(&jrec, rec->payload, sizeof(jrec));
        summary->acked_batches =
            (uint16_t)(summary->acked_batches + (uint16_t)jrec.ack_count);
        summary->last_tick = rec->tick_raw;
        return true;
    }
    if (rec->source_id == HFT_JSRC_WIRE_RX) {
        if (rec->payload_len != sizeof(struct hft_wire_frame)) {
            return false;
        }
        struct hft_wire_frame wf;
        __builtin_memcpy(&wf, rec->payload, sizeof(wf));
        HftDecodeResult dec = hft_oo_decode_wire_frame(&wf);
        if (vresult_is_ok(dec)) {
            HftDecodedEvent ev = vresult_unwrap_checked(dec);
            summary->last_tick = rec->tick_raw;

            vmatch(ev) {
                case HFT_EV_ADD_BID:
                case HFT_EV_ADD_ASK: {
                    uint32_t free_idx = max_slots;
                    for (uint32_t i = 0u; i < max_slots; ++i) {
                        if (slots[i].order_id_lo == 0u) {
                            free_idx = i;
                            break;
                        }
                    }
                    if (free_idx >= max_slots) {
                        return false;
                    }
                    struct hft_compact_order_v1 *slot = &slots[free_idx];
                    slot->order_id_lo = (uint32_t)ev.payload.add.order_id;
                    slot->price_ticks = ev.payload.add.price_ticks;
                    slot->qty_lots    = ev.payload.add.qty_lots;
                    slot->side = (ev.tag == HFT_EV_ADD_BID) ? HFT_SIDE_BID : HFT_SIDE_ASK;
                    slot->active      = 1u;
                    break;
                }
                case HFT_EV_MODIFY_QTY: {
                    struct hft_compact_order_v1 *ord =
                        hft_oo_replay_find_active_slot_(
                            slots, max_slots, (uint32_t)ev.payload.mod.order_id);
                    if (ord) {
                        ord->qty_lots = ev.payload.mod.qty_lots;
                        if (ev.payload.mod.price_ticks != 0u) {
                            ord->price_ticks = ev.payload.mod.price_ticks;
                        }
                    }
                    break;
                }
                case HFT_EV_CANCEL: {
                    struct hft_compact_order_v1 *ord =
                        hft_oo_replay_find_active_slot_(
                            slots, max_slots, (uint32_t)ev.payload.cancel.order_id);
                    if (ord) {
                        ord->active = 0u;
                    }
                    break;
                }
                case HFT_EV_TRADE: {
                    struct hft_compact_order_v1 *ord =
                        hft_oo_replay_find_active_slot_(
                            slots, max_slots, (uint32_t)ev.payload.mod.order_id);
                    if (ord) {
                        uint32_t fill = (ev.payload.mod.qty_lots < ord->qty_lots)
                                            ? ev.payload.mod.qty_lots
                                            : ord->qty_lots;
                        ord->qty_lots -= fill;
                        if (ord->qty_lots == 0u) {
                            ord->active = 0u;
                        }
                        summary->traded_notional +=
                            (uint64_t)ev.payload.mod.price_ticks * (uint64_t)fill;
                    }
                    break;
                }
            }
            hft_oo_replay_recompute_slots_(summary, slots, max_slots);
            return true;
        }
        return false;
    }
    return false;
}

static inline void hft_oo_replay_state_init(
    struct hft_oo_persisted_state *st,
    uint64_t initial_ticks
) {
    if (!st) {
        return;
    }
    __builtin_memset(st, 0, sizeof(*st));
    st->summary.last_tick = initial_ticks;
}

static inline bool hft_oo_replay_apply_journal_record(
    const struct veriobjc_journal_record_v1 *rec,
    void *ctx
) {
    struct hft_oo_persisted_state *st = (struct hft_oo_persisted_state *)ctx;
    if (!st) {
        return false;
    }
    return hft_oo_replay_apply_to_slots_(rec, &st->summary, st->slots, HFT_OO_MAX_ORDERS);
}

static inline void hft_oo_compat_v1_replay_state_init(
    struct hft_persisted_state_v1 *st,
    uint64_t initial_ticks
) {
    if (!st) {
        return;
    }
    __builtin_memset(st, 0, sizeof(*st));
    st->summary.last_tick = initial_ticks;
}

static inline bool hft_oo_compat_v1_replay_apply_journal_record(
    const struct veriobjc_journal_record_v1 *rec,
    void *ctx
) {
    struct hft_persisted_state_v1 *st = (struct hft_persisted_state_v1 *)ctx;
    if (!st) {
        return false;
    }
    return hft_oo_replay_apply_to_slots_(rec, &st->summary, st->slots, HFT_SNAPSHOT_MAX_ORDERS);
}
