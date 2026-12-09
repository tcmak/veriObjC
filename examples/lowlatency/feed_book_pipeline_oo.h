#pragma once
// ---------------------------------------------------------------------------
// feed_book_pipeline_oo.h — Object-Style HFT Feed-Handler & OrderBook
//
// Struct-vs-Class Architecture (`examples/README.md` House Idiom):
//   - Padding-free `veriObjC(flat)` structs for fixed-layout wire frames, book
//     orders, TOB ticks, audit records, journal records, and persisted states.
//   - `@sealed` / `@final` classes with `@private` ivars for stateful invariants
//     and closed-world behavioural variants:
//       * `HftOrderBook` (`@final`): single order-book implementation shared by
//         live steady execution and offline journal replay, owning both
//         `HftOoOrderBlocklist` and `HftOoQuoteTimerWheel`.
//       * `HftLedger` (`@final`): single owner of `HftOoTrafficJournal`,
//         `last_event_tick`, and `acked_batches`.
//       * `HftAuditChannel` (`@final`): single owner of `HftOoAuditBatchEx`
//         and `cold_persisted_lots`.
//       * `HftPollable` (`@sealed`, fail-closed base) -> `@final`
//         `HftQuoteTimerPollable`, `HftMarketDataRxPollable` (owning `rx_ring`
//         and `tx_ring`), and `HftBatchAckPollable`.
//       * `HftPollableRunloop` & `HftFeedPipeline` (`@final`): constructed via
//         `hft_oo_create_pipeline` under the three-way error protocol
//         (mutations return `vresult`, queries return values, output-parameter
//         methods return `bool`), leaving Stable `<vstd/runloop.h>` and
//         `<host/journal_replay.h>` untouched.
//
// Canonical Three-Source Journal-First Invariant:
//   Every steady event source (`HftQuoteTimerPollable`, `HftMarketDataRxPollable`,
//   and `HftBatchAckPollable`) enforces the exact same three-step order:
//     1. Check journal room (`-[HftLedger hasRoomForRecords:]`) before any mutation.
//     2. Append the journal record(s) (`recordTimerExpiry:at:`, `recordWireFrame:at:`,
//        `recordBatchAcks:at:`).
//     3. Mutate live state (`expireOrderId:`, `applyDecodedEvent:at:`,
//        `pollSteadyCompletions:maxItems:outDrained:`).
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

// --- Domain Geometry, Capacities & Budgets ---------------------------------

#define HFT_OO_BOOK_SNAPSHOT_TAG       0x484Fu  /* "HO" — 64-order persisted state */
#define HFT_OO_SCHEMA_VERSION          1u
#define HFT_OO_BLOCK_CAP               8u
#define HFT_OO_MAX_BLOCKS              8u
#define HFT_OO_MAX_ORDERS              (HFT_OO_BLOCK_CAP * HFT_OO_MAX_BLOCKS) /* 64u */

#define HFT_TIMER_NONE                 0xFFFFFFFFu
#define HFT_OO_POLLABLE_COUNT          3u
#define HFT_OO_TIMER_POLL_BUDGET       16u
#define HFT_OO_RX_POLL_BUDGET          8u
#define HFT_OO_ACK_POLL_BUDGET         8u
#define HFT_OO_DMA_FRAME_BYTES         32u
#define HFT_OO_DMA_RING_CAP            16u
#define HFT_OO_JOURNAL_RECORD_CAP      256u
#define HFT_OO_AUDIT_CHANNEL_CAP       16u

#define HFT_OO_REF_CLOCK_HZ            1000000000ULL
#define HFT_OO_BOOT_CORE_MASK          0x3ULL

// --- Wire Protocol, Book Sides & Journal Source Identifiers ----------------

#define HFT_MSG_ADD_BID                1u
#define HFT_MSG_ADD_ASK                2u
#define HFT_MSG_MODIFY_QTY             3u
#define HFT_MSG_CANCEL                 4u
#define HFT_MSG_TRADE                  5u

#define HFT_SIDE_BID                   1u
#define HFT_SIDE_ASK                   2u

#define HFT_JSRC_WIRE_RX               1u
#define HFT_JSRC_TIMER_EXPIRE          2u
#define HFT_JSRC_BATCH_ACK             3u
#define HFT_JSRC_TOB_DMA_TX            4u
#define HFT_JSRC_CHECKPOINT            5u

// --- Domain Error Codes ----------------------------------------------------

#define HFT_DECODE_ERR_NULL_OR_ZERO_ID 1u
#define HFT_DECODE_ERR_INVALID_ADD     2u
#define HFT_DECODE_ERR_INVALID_MODIFY  3u
#define HFT_DECODE_ERR_INVALID_TRADE   4u
#define HFT_DECODE_ERR_UNKNOWN_KIND    5u

#define HFT_BOOK_ERR_INVALID_ARG       1u
#define HFT_BOOK_ERR_CAPACITY_FULL     2u
#define HFT_BOOK_ERR_ARENA_EXHAUST     3u
#define HFT_BOOK_ERR_TIMER_REFUSED     4u
#define HFT_BOOK_ERR_NOT_FOUND         5u

#define HFT_LEDGER_ERR_INVALID_ARG     1u
#define HFT_LEDGER_ERR_JOURNAL_FULL    2u

#define HFT_AUDIT_ERR_CHANNEL_FULL     1u

#define HFT_POLL_ERR_INVALID_STATE     1u
#define HFT_POLL_ERR_JOURNAL_FULL      2u
#define HFT_STEP_ERR_CLOCK_REGRESSION  3u
#define HFT_STEP_ERR_BUDGET_EXCEEDED   4u
#define HFT_STEP_ERR_RX_RING_FULL      5u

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
HFT_OO_STATIC_ASSERT(sizeof(struct hft_wire_frame) == HFT_OO_DMA_FRAME_BYTES,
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

struct veriObjC(flat) hft_book_apply_outcome {
    uint64_t traded_order_id;
    uint32_t traded_price_ticks;
    uint32_t fill_lots;
};

vresult_def(HftDecodeResult, HftDecodedEvent, uint32_t);
vresult_def(HftBookOpResult, uint32_t, uint32_t);
typedef HftBookOpResult HftBookAddResult;
vresult_def(HftBookApplyResult, struct hft_book_apply_outcome, uint32_t);
vresult_def(HftLedgerResult, uint32_t, uint32_t);
vresult_def(HftAuditResult, uint32_t, uint32_t);
vresult_def(HftPollResult, uint32_t, uint32_t);
vresult_def(HftStepResult, uint32_t, uint32_t);

veriObjC(pure, nolatency)
static inline bool hft_step_ok(HftStepResult res) {
    return vresult_is_ok(res);
}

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

struct veriObjC(flat) hft_oo_order_slot {
    uint64_t order_id;
    uint32_t price_ticks;
    uint32_t qty_lots;
    uint16_t side;
    uint16_t active;
    uint32_t _pad;
};
HFT_OO_STATIC_ASSERT(sizeof(struct hft_oo_order_slot) == 24u,
                     "hft_oo_order_slot must be 24 bytes with zero implicit padding");

struct veriObjC(flat) hft_oo_persisted_state {
    struct hft_book_snapshot_v1 summary;
    uint32_t                    allocated_slots;
    uint32_t                    rejected_adds;
    uint32_t                    unknown_modify_count;
    uint32_t                    unknown_cancel_count;
    struct hft_oo_order_slot    slots[HFT_OO_MAX_ORDERS];
};
HFT_OO_STATIC_ASSERT(sizeof(struct hft_oo_persisted_state) == 1592u,
                     "hft_oo_persisted_state must be 1592 bytes with zero implicit padding");

// --- Kit Container Specializations (7a + 7e) -------------------------------

vblocklist_def(HftOoOrderBlocklist, struct hft_book_order, HFT_OO_BLOCK_CAP, HFT_OO_MAX_BLOCKS);
vdma_ring_def(HftOoInboundDmaRing, HFT_OO_DMA_FRAME_BYTES, HFT_OO_DMA_RING_CAP);
vdma_ring_def(HftOoOutboundDmaRing, HFT_OO_DMA_FRAME_BYTES, HFT_OO_DMA_RING_CAP);
vtimer_wheel_def(HftOoQuoteTimerWheel, 6, 2, HFT_OO_MAX_ORDERS);
vjournal_def(HftOoTrafficJournal, HFT_OO_JOURNAL_RECORD_CAP);
vbatch_exchange_def(HftOoAuditBatchEx, struct hft_audit_req, struct hft_audit_ack, HFT_OO_AUDIT_CHANNEL_CAP);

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
static inline HftDecodeResult hft_oo_decode_err_(uint32_t err_code) {
    HftDecodedEvent zero_ev;
    __builtin_memset(&zero_ev, 0, sizeof(zero_ev));
    return (HftDecodeResult){ .is_ok = false, .value = zero_ev, .err = err_code };
}

veriObjC(pure, nolatency)
static inline HftDecodeResult hft_oo_decode_wire_frame(const struct hft_wire_frame *f) {
    if (!f || f->order_id == 0ULL) {
        return hft_oo_decode_err_(HFT_DECODE_ERR_NULL_OR_ZERO_ID);
    }
    if (f->msg_kind == HFT_MSG_ADD_BID || f->msg_kind == HFT_MSG_ADD_ASK) {
        if (f->price_ticks == 0u || f->qty_lots == 0u) {
            return hft_oo_decode_err_(HFT_DECODE_ERR_INVALID_ADD);
        }
        struct hft_ev_add_payload p = { f->order_id, f->ttl_ticks, f->price_ticks, f->qty_lots };
        hft_event_tag_t tag = (f->msg_kind == HFT_MSG_ADD_BID) ? HFT_EV_ADD_BID : HFT_EV_ADD_ASK;
        return vresult_ok(HftDecodeResult, vvariant_make(HftDecodedEvent, tag, add, p));
    }
    if (f->msg_kind == HFT_MSG_MODIFY_QTY) {
        if (f->qty_lots == 0u) {
            return hft_oo_decode_err_(HFT_DECODE_ERR_INVALID_MODIFY);
        }
        struct hft_ev_mod_payload p = { f->order_id, f->price_ticks, f->qty_lots };
        return vresult_ok(HftDecodeResult, vvariant_make(HftDecodedEvent, HFT_EV_MODIFY_QTY, mod, p));
    }
    if (f->msg_kind == HFT_MSG_CANCEL) {
        struct hft_ev_cancel_payload p = { f->order_id };
        return vresult_ok(HftDecodeResult, vvariant_make(HftDecodedEvent, HFT_EV_CANCEL, cancel, p));
    }
    if (f->msg_kind == HFT_MSG_TRADE) {
        if (f->price_ticks == 0u || f->qty_lots == 0u) {
            return hft_oo_decode_err_(HFT_DECODE_ERR_INVALID_TRADE);
        }
        struct hft_ev_mod_payload p = { f->order_id, f->price_ticks, f->qty_lots };
        return vresult_ok(HftDecodeResult, vvariant_make(HftDecodedEvent, HFT_EV_TRADE, mod, p));
    }
    return hft_oo_decode_err_(HFT_DECODE_ERR_UNKNOWN_KIND);
}

// ===========================================================================
// `HftOrderBook` — Single `@final` Class Owning `vblocklist` & `vtimer_wheel`
// ===========================================================================

veriObjC(pure, nolatency)
static inline void hft_oo_accumulate_order_into_tob_(
    const struct hft_book_order *ord,
    struct hft_book_snapshot_v1 *snap
) {
    snap->active_order_count++;
    if (ord->side == HFT_SIDE_BID) {
        if (ord->price_ticks > snap->best_bid_ticks) {
            snap->best_bid_ticks = ord->price_ticks;
            snap->best_bid_lots  = ord->qty_lots;
        } else if (ord->price_ticks == snap->best_bid_ticks) {
            snap->best_bid_lots += ord->qty_lots;
        }
    } else if (ord->side == HFT_SIDE_ASK) {
        if (snap->best_ask_ticks == 0u || ord->price_ticks < snap->best_ask_ticks) {
            snap->best_ask_ticks = ord->price_ticks;
            snap->best_ask_lots  = ord->qty_lots;
        } else if (ord->price_ticks == snap->best_ask_ticks) {
            snap->best_ask_lots += ord->qty_lots;
        }
    }
}

__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface HftOrderBook {
@private
    struct veriobjc_stack *backing_arena;
    HftOoOrderBlocklist    orders;
    HftOoQuoteTimerWheel   timers;
    uint64_t               traded_notional;
    uint32_t               rejected_adds;
    uint32_t               unknown_modify_count;
    uint32_t               unknown_cancel_count;
    uint16_t               expired_count;
}
- (bool)initWithArena:(struct veriobjc_stack *)arena
            startTick:(vticks)start_tick veriObjC(cold);

- (HftBookAddResult)addOrder:(struct hft_ev_add_payload)add
                        side:(uint16_t)side
                          at:(vticks)now veriObjC(nolatency);
- (HftBookOpResult)modifyOrder:(struct hft_ev_mod_payload)mod veriObjC(nolatency);
- (HftBookOpResult)cancelOrder:(struct hft_ev_cancel_payload)cancel veriObjC(nolatency);
- (HftBookOpResult)tradeOrder:(struct hft_ev_mod_payload)trade veriObjC(nolatency);
- (HftBookOpResult)expireOrderId:(uint64_t)order_id veriObjC(nolatency);
- (HftBookApplyResult)applyDecodedEvent:(HftDecodedEvent)ev
                                     at:(vticks)now veriObjC(nolatency);

- (uint32_t)rejectedAddCount veriObjC(pure, nolatency);
- (uint32_t)unknownModifyCount veriObjC(pure, nolatency);
- (uint32_t)unknownCancelCount veriObjC(pure, nolatency);

- (bool)pollExpiredAt:(vticks)now
          outOrderIds:(uint64_t *)out_ids
           maxExpired:(uint32_t)cap
             outCount:(uint32_t *)out_expired veriObjC(nolatency);
- (bool)computeSnapshot:(struct hft_book_snapshot_v1 *)out_snap
               lastTick:(uint64_t)last_tick
           ackedBatches:(uint16_t)acked_batches veriObjC(nolatency);
- (bool)buildPersistedState:(struct hft_oo_persisted_state *)out_state
                   lastTick:(uint64_t)last_tick
               ackedBatches:(uint16_t)acked_batches veriObjC(nolatency);
- (bool)restoreFromPersistedState:(const struct hft_oo_persisted_state *)state
                           atTick:(vticks)tick veriObjC(cold);

// Compat-V1 hooks only — delete with `feed_book_pipeline_compat_v1.h` in Tasks 7f.8 / 7f.9:
- (uint32_t)slotCountUsed veriObjC(nolatency);
- (bool)readOrderSlotAt:(uint32_t)idx
               outOrder:(struct hft_book_order *)out_order veriObjC(nolatency);
- (bool)restoreRawOrderSlot:(struct hft_book_order)ord
             tradedNotional:(uint64_t)notional
               expiredCount:(uint16_t)expired veriObjC(cold);
@end

@implementation HftOrderBook

veriObjC(nolatency)
static inline struct hft_book_order *hft_book_find_active_order_(
    HftOrderBook *self,
    uint64_t order_id
) {
    uint32_t total = vblocklist_len(&self->orders);
    for (uint32_t i = 0u; i < total; ++i) {
        struct hft_book_order *ord = (struct hft_book_order *)vblocklist_at(&self->orders, i);
        if (ord && ord->active != 0u && ord->order_id == order_id) {
            return ord;
        }
    }
    return (struct hft_book_order *)NULL;
}

veriObjC(nolatency)
static inline struct hft_book_order *hft_book_find_reclaimable_slot_(
    HftOrderBook *self,
    uint32_t *out_idx
) {
    uint32_t total = vblocklist_len(&self->orders);
    for (uint32_t i = 0u; i < total; ++i) {
        struct hft_book_order *cand = (struct hft_book_order *)vblocklist_at(&self->orders, i);
        if (cand && cand->active == 0u) {
            *out_idx = i;
            return cand;
        }
    }
    *out_idx = total;
    return (struct hft_book_order *)NULL;
}

veriObjC(nolatency)
static inline void hft_book_deactivate_slot_(
    HftOrderBook *self,
    struct hft_book_order *ord
) {
    if (ord->timer_slot != HFT_TIMER_NONE) {
        (void)vtimer_wheel_cancel(&self->timers, ord->timer_slot);
        ord->timer_slot = HFT_TIMER_NONE;
    }
    ord->active = 0u;
}

veriObjC(nolatency)
static inline void hft_book_slide_idle_timer_horizon_(
    HftOrderBook *self,
    vticks now
) {
    if (!vticks_lt(self->timers.core.now, now)) {
        return;
    }
    for (uint32_t i = 0u; i < HFT_OO_MAX_ORDERS; ++i) {
        if (self->timers.entries[i].active &&
            !vticks_lt(now, self->timers.entries[i].deadline)) {
            return;
        }
    }
    uint32_t dummy[HFT_OO_MAX_ORDERS];
    uint32_t n = 0u;
    (void)vtimer_wheel_advance(&self->timers, now, dummy, HFT_OO_MAX_ORDERS, &n);
}

- (bool)initWithArena:(struct veriobjc_stack *)arena
            startTick:(vticks)start_tick veriObjC(cold) {
    if (!arena || vblocklist_init(&self->orders, arena) != VBLOCKLIST_OK) {
        return false;
    }
    vtimer_wheel_init(&self->timers, start_tick);
    self->backing_arena        = arena;
    self->traded_notional      = 0ULL;
    self->rejected_adds        = 0u;
    self->unknown_modify_count = 0u;
    self->unknown_cancel_count = 0u;
    self->expired_count        = 0u;
    return true;
}

- (HftBookAddResult)addOrder:(struct hft_ev_add_payload)add
                        side:(uint16_t)side
                          at:(vticks)now veriObjC(nolatency) {
    if (add.order_id == 0ULL || add.price_ticks == 0u || add.qty_lots == 0u ||
        (side != HFT_SIDE_BID && side != HFT_SIDE_ASK)) {
        return vresult_err(HftBookAddResult, HFT_BOOK_ERR_INVALID_ARG);
    }

    uint32_t target_idx = 0u;
    struct hft_book_order *reuse_slot = hft_book_find_reclaimable_slot_(self, &target_idx);
    if (reuse_slot) {
        hft_book_deactivate_slot_(self, reuse_slot);
    } else if (target_idx >= HFT_OO_MAX_ORDERS) {
        self->rejected_adds++;
        return vresult_err(HftBookAddResult, HFT_BOOK_ERR_CAPACITY_FULL);
    }

    // Schedule any requested TTL before committing the slot so the book never holds a timerless order.
    uint32_t tslot = HFT_TIMER_NONE;
    if (add.ttl_ticks > 0ULL) {
        hft_book_slide_idle_timer_horizon_(self, now);
        vdeadline dl = vdeadline_after(now, (vticks){ .raw = add.ttl_ticks });
        if (vtimer_wheel_schedule(&self->timers, target_idx, dl) != VTIMER_OK) {
            self->rejected_adds++;
            return vresult_err(HftBookAddResult, HFT_BOOK_ERR_TIMER_REFUSED);
        }
        tslot = target_idx;
    }

    struct hft_book_order *slot = reuse_slot ? reuse_slot : vblocklist_push_slot(&self->orders);
    if (!slot) {
        if (tslot != HFT_TIMER_NONE) {
            (void)vtimer_wheel_cancel(&self->timers, tslot);
        }
        self->rejected_adds++;
        return vresult_err(HftBookAddResult, HFT_BOOK_ERR_ARENA_EXHAUST);
    }

    *slot = (struct hft_book_order){
        .order_id    = add.order_id,
        .price_ticks = add.price_ticks,
        .qty_lots    = add.qty_lots,
        .side        = side,
        .active      = 1u,
        .timer_slot  = tslot,
        ._pad        = 0ULL
    };
    return vresult_ok(HftBookAddResult, target_idx);
}

- (HftBookOpResult)modifyOrder:(struct hft_ev_mod_payload)mod veriObjC(nolatency) {
    struct hft_book_order *ord = hft_book_find_active_order_(self, mod.order_id);
    if (!ord) {
        self->unknown_modify_count++;
        return vresult_err(HftBookOpResult, HFT_BOOK_ERR_NOT_FOUND);
    }
    ord->qty_lots = mod.qty_lots;
    if (mod.price_ticks != 0u) {
        ord->price_ticks = mod.price_ticks;
    }
    return vresult_ok(HftBookOpResult, ord->qty_lots);
}

- (HftBookOpResult)cancelOrder:(struct hft_ev_cancel_payload)cancel veriObjC(nolatency) {
    struct hft_book_order *ord = hft_book_find_active_order_(self, cancel.order_id);
    if (!ord) {
        self->unknown_cancel_count++;
        return vresult_err(HftBookOpResult, HFT_BOOK_ERR_NOT_FOUND);
    }
    hft_book_deactivate_slot_(self, ord);
    return vresult_ok(HftBookOpResult, 1u);
}

- (HftBookOpResult)tradeOrder:(struct hft_ev_mod_payload)trade veriObjC(nolatency) {
    struct hft_book_order *ord = hft_book_find_active_order_(self, trade.order_id);
    if (!ord) {
        return vresult_err(HftBookOpResult, HFT_BOOK_ERR_NOT_FOUND);
    }
    uint32_t fill = (trade.qty_lots < ord->qty_lots) ? trade.qty_lots : ord->qty_lots;
    ord->qty_lots -= fill;
    if (ord->qty_lots == 0u) {
        hft_book_deactivate_slot_(self, ord);
    }
    self->traded_notional += (uint64_t)trade.price_ticks * (uint64_t)fill;
    return vresult_ok(HftBookOpResult, fill);
}

- (HftBookOpResult)expireOrderId:(uint64_t)order_id veriObjC(nolatency) {
    struct hft_book_order *ord = hft_book_find_active_order_(self, order_id);
    if (!ord) {
        return vresult_err(HftBookOpResult, HFT_BOOK_ERR_NOT_FOUND);
    }
    hft_book_deactivate_slot_(self, ord);
    self->expired_count++;
    return vresult_ok(HftBookOpResult, 1u);
}

- (HftBookApplyResult)applyDecodedEvent:(HftDecodedEvent)ev
                                     at:(vticks)now veriObjC(nolatency) {
    struct hft_book_apply_outcome out = { 0ULL, 0u, 0u };
    vmatch(ev) {
        case HFT_EV_ADD_BID:
        case HFT_EV_ADD_ASK: {
            uint16_t side = (ev.tag == HFT_EV_ADD_BID) ? HFT_SIDE_BID : HFT_SIDE_ASK;
            HftBookAddResult add_res = [self addOrder:ev.payload.add side:side at:now];
            if (vresult_is_ok(add_res)) {
                (void)vresult_unwrap_checked(add_res);
                return (HftBookApplyResult){ .is_ok = true, .value = out, .err = 0u };
            }
            return (HftBookApplyResult){ .is_ok = false, .value = out, .err = add_res.err };
        }
        case HFT_EV_MODIFY_QTY: {
            (void)[self modifyOrder:ev.payload.mod];
            return (HftBookApplyResult){ .is_ok = true, .value = out, .err = 0u };
        }
        case HFT_EV_CANCEL: {
            (void)[self cancelOrder:ev.payload.cancel];
            return (HftBookApplyResult){ .is_ok = true, .value = out, .err = 0u };
        }
        case HFT_EV_TRADE: {
            HftBookOpResult tr = [self tradeOrder:ev.payload.mod];
            if (vresult_is_ok(tr)) {
                out.traded_order_id    = ev.payload.mod.order_id;
                out.traded_price_ticks = ev.payload.mod.price_ticks;
                out.fill_lots          = vresult_unwrap_checked(tr);
            }
            return (HftBookApplyResult){ .is_ok = true, .value = out, .err = 0u };
        }
    }
    return (HftBookApplyResult){ .is_ok = false, .value = out, .err = HFT_BOOK_ERR_INVALID_ARG };
}

- (uint32_t)rejectedAddCount veriObjC(pure, nolatency) {
    return self->rejected_adds;
}

- (uint32_t)unknownModifyCount veriObjC(pure, nolatency) {
    return self->unknown_modify_count;
}

- (uint32_t)unknownCancelCount veriObjC(pure, nolatency) {
    return self->unknown_cancel_count;
}

- (uint32_t)slotCountUsed veriObjC(nolatency) {
    return vblocklist_len(&self->orders);
}

- (bool)pollExpiredAt:(vticks)now
          outOrderIds:(uint64_t *)out_ids
           maxExpired:(uint32_t)cap
             outCount:(uint32_t *)out_expired veriObjC(nolatency) {
    if (!out_ids || !out_expired || cap == 0u) {
        return false;
    }
    *out_expired = 0u;
    uint32_t max_n = (cap <= HFT_OO_TIMER_POLL_BUDGET) ? cap : HFT_OO_TIMER_POLL_BUDGET;
    uint64_t due_deadlines[HFT_OO_TIMER_POLL_BUDGET];
    uint32_t due_count = 0u;

    // Pure query: inspect due active order timers without mutating `orders` or `timers`.
    uint32_t total = vblocklist_len(&self->orders);
    for (uint32_t i = 0u; i < total && due_count < max_n; ++i) {
        const struct hft_book_order *ord =
            (const struct hft_book_order *)vblocklist_at(&self->orders, i);
        if (!ord || ord->active == 0u || ord->timer_slot >= HFT_OO_MAX_ORDERS) {
            continue;
        }
        const struct vtimer_entry *ent = &self->timers.entries[ord->timer_slot];
        if (!ent->active || vticks_lt(now, ent->deadline)) {
            continue;
        }
        uint32_t pos = due_count;
        while (pos > 0u && ent->deadline.raw < due_deadlines[pos - 1u]) {
            due_deadlines[pos] = due_deadlines[pos - 1u];
            out_ids[pos]       = out_ids[pos - 1u];
            --pos;
        }
        due_deadlines[pos] = ent->deadline.raw;
        out_ids[pos]       = ord->order_id;
        due_count++;
    }
    *out_expired = due_count;
    return true;
}

- (bool)readOrderSlotAt:(uint32_t)idx
               outOrder:(struct hft_book_order *)out_order veriObjC(nolatency) {
    if (!out_order || idx >= vblocklist_len(&self->orders)) {
        return false;
    }
    const struct hft_book_order *ord =
        (const struct hft_book_order *)vblocklist_at(&self->orders, idx);
    if (!ord) {
        return false;
    }
    *out_order = *ord;
    return true;
}

- (bool)computeSnapshot:(struct hft_book_snapshot_v1 *)out_snap
               lastTick:(uint64_t)last_tick
           ackedBatches:(uint16_t)acked_batches veriObjC(nolatency) {
    if (!out_snap) {
        return false;
    }
    *out_snap = (struct hft_book_snapshot_v1){
        .last_tick       = last_tick,
        .traded_notional = self->traded_notional,
        .expired_count   = self->expired_count,
        .acked_batches   = acked_batches
    };

    uint32_t total = vblocklist_len(&self->orders);
    for (uint32_t i = 0u; i < total; ++i) {
        const struct hft_book_order *ord =
            (const struct hft_book_order *)vblocklist_at(&self->orders, i);
        if (ord && ord->active != 0u && ord->qty_lots != 0u) {
            hft_oo_accumulate_order_into_tob_(ord, out_snap);
        }
    }
    return true;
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
    if (![self computeSnapshot:&out_state->summary lastTick:last_tick ackedBatches:acked_batches]) {
        return false;
    }
    out_state->allocated_slots      = total;
    out_state->rejected_adds        = self->rejected_adds;
    out_state->unknown_modify_count = self->unknown_modify_count;
    out_state->unknown_cancel_count = self->unknown_cancel_count;
    for (uint32_t i = 0u; i < total; ++i) {
        const struct hft_book_order *ord =
            (const struct hft_book_order *)vblocklist_at(&self->orders, i);
        if (ord) {
            out_state->slots[i] = (struct hft_oo_order_slot){
                .order_id    = ord->order_id,
                .price_ticks = ord->price_ticks,
                .qty_lots    = ord->qty_lots,
                .side        = ord->side,
                .active      = ord->active,
                ._pad        = 0u
            };
        }
    }
    return true;
}

- (bool)restoreFromPersistedState:(const struct hft_oo_persisted_state *)state
                           atTick:(vticks)tick veriObjC(cold) {
    if (!state || !self->backing_arena || state->allocated_slots > HFT_OO_MAX_ORDERS) {
        return false;
    }
    if (![self initWithArena:self->backing_arena startTick:tick]) {
        return false;
    }
    self->traded_notional      = state->summary.traded_notional;
    self->expired_count        = state->summary.expired_count;
    self->rejected_adds        = state->rejected_adds;
    self->unknown_modify_count = state->unknown_modify_count;
    self->unknown_cancel_count = state->unknown_cancel_count;

    for (uint32_t i = 0u; i < state->allocated_slots; ++i) {
        struct hft_book_order *slot = vblocklist_push_slot(&self->orders);
        if (!slot) {
            return false;
        }
        *slot = (struct hft_book_order){
            .order_id    = state->slots[i].order_id,
            .price_ticks = state->slots[i].price_ticks,
            .qty_lots    = state->slots[i].qty_lots,
            .side        = state->slots[i].side,
            .active      = state->slots[i].active,
            .timer_slot  = HFT_TIMER_NONE,
            ._pad        = 0ULL
        };
    }
    return true;
}

- (bool)restoreRawOrderSlot:(struct hft_book_order)ord
             tradedNotional:(uint64_t)notional
               expiredCount:(uint16_t)expired veriObjC(cold) {
    struct hft_book_order *slot = vblocklist_push_slot(&self->orders);
    if (!slot) {
        return false;
    }
    *slot                 = ord;
    slot->timer_slot      = HFT_TIMER_NONE;
    self->traded_notional = notional;
    self->expired_count   = expired;
    return true;
}

@end

// ===========================================================================
// `HftLedger` & `HftAuditChannel` — First-Class Collaborator Objects
// ===========================================================================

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

- (bool)markCheckpointPayload:(const void *)payload
                 payloadBytes:(uint32_t)payload_bytes
                      typeTag:(uint16_t)tag
                           at:(vticks)now
                       outBuf:(void *)out_vobj
                          cap:(size_t)out_cap
                      written:(size_t *)out_written
                          seq:(uint64_t *)out_seq veriObjC(nolatency);
- (bool)exportJournalVobj:(void *)out_buf
                      cap:(size_t)out_cap
                  written:(size_t *)out_written veriObjC(nolatency);
@end

@implementation HftLedger

- (void)initAtTick:(vticks)start_tick veriObjC(cold) {
    vjournal_init(&self->journal, start_tick);
    self->last_event_tick = start_tick.raw;
    self->acked_batches   = 0u;
}

- (uint64_t)lastEventTick veriObjC(pure, nolatency) {
    return self->last_event_tick;
}

- (uint16_t)ackedBatches veriObjC(pure, nolatency) {
    return self->acked_batches;
}

- (bool)hasRoomForRecords:(uint32_t)needed veriObjC(pure, nolatency) {
    return (self->journal.core.count + needed) <= self->journal.core.capacity;
}

- (HftLedgerResult)appendJournalSource:(uint8_t)src_kind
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

- (HftLedgerResult)recordWireFrame:(const struct hft_wire_frame *)frame at:(vticks)now veriObjC(nolatency) {
    return [self appendJournalSource:VJOURNAL_SRC_DMA_RING
                            sourceId:HFT_JSRC_WIRE_RX
                             payload:frame
                               bytes:(uint32_t)sizeof(*frame)
                                  at:now];
}

- (HftLedgerResult)recordTimerExpiry:(uint64_t)order_id at:(vticks)now veriObjC(nolatency) {
    struct hft_timer_expire_jrec jrec = { .order_id = order_id };
    return [self appendJournalSource:VJOURNAL_SRC_SPSC
                            sourceId:HFT_JSRC_TIMER_EXPIRE
                             payload:&jrec
                               bytes:(uint32_t)sizeof(jrec)
                                  at:now];
}

- (HftLedgerResult)recordBatchAcks:(uint32_t)ack_count at:(vticks)now veriObjC(nolatency) {
    struct hft_batch_ack_jrec jrec = { .ack_count = ack_count, ._pad = 0u };
    HftLedgerResult res = [self appendJournalSource:VJOURNAL_SRC_SPSC
                                           sourceId:HFT_JSRC_BATCH_ACK
                                            payload:&jrec
                                              bytes:(uint32_t)sizeof(jrec)
                                                 at:now];
    if (vresult_is_ok(res)) {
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
    if ((tx_ring->head - tx_ring->tail) >= tx_ring->ring_cap) {
        uint8_t discard[HFT_OO_DMA_FRAME_BYTES];
        uint32_t dlen = 0u;
        (void)vdma_ring_poll(tx_ring, discard, sizeof(discard), &dlen);
    }
    if (vjournal_submit_dma(
            &self->journal, now, HFT_JSRC_TOB_DMA_TX,
            tx_ring, tob, sizeof(*tob)) != VJOURNAL_OK) {
        return vresult_err(HftLedgerResult, HFT_LEDGER_ERR_JOURNAL_FULL);
    }
    return vresult_ok(HftLedgerResult, 1u);
}

- (bool)markCheckpointPayload:(const void *)payload
                 payloadBytes:(uint32_t)payload_bytes
                      typeTag:(uint16_t)tag
                           at:(vticks)now
                       outBuf:(void *)out_vobj
                          cap:(size_t)out_cap
                      written:(size_t *)out_written
                          seq:(uint64_t *)out_seq veriObjC(nolatency) {
    if (!payload || !out_vobj) {
        return false;
    }
    struct veriobjc_journal_checkpoint_v1 desc;
    if (vjournal_mark_checkpoint(
            &self->journal, now, HFT_JSRC_CHECKPOINT,
            payload, payload_bytes, HFT_OO_SCHEMA_VERSION, tag,
            out_vobj, out_cap, out_written, &desc) != VJOURNAL_OK) {
        return false;
    }
    if (out_seq) {
        *out_seq = desc.journal_seq;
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

@end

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

__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface HftAuditChannel {
@private
    HftOoAuditBatchEx exchange;
    uint64_t          cold_persisted_lots;
}
- (bool)initChannel veriObjC(cold);
- (uint32_t)pendingCompletionCount veriObjC(pure, nolatency);
- (HftAuditResult)submitSteadyFill:(struct hft_audit_req)req veriObjC(nolatency);
- (bool)pollSteadyCompletions:(struct hft_audit_ack *)out_acks
                     maxItems:(uint32_t)cap
                   outDrained:(uint32_t *)out_drained veriObjC(nolatency);
- (bool)drainColdOnce:(uint32_t *)out_drained veriObjC(cold, effect_io, effect_blocking);
@end

@implementation HftAuditChannel

- (bool)initChannel veriObjC(cold) {
    self->cold_persisted_lots = 0ULL;
    return vbatch_exchange_init(&self->exchange) == VBATCH_OK;
}

- (uint32_t)pendingCompletionCount veriObjC(pure, nolatency) {
    return self->exchange.resp_chan.head - self->exchange.resp_chan.tail;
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
    return vbatch_poll_completions_steady(&self->exchange, out_acks, cap, out_drained) == VBATCH_OK;
}

- (bool)drainColdOnce:(uint32_t *)out_drained veriObjC(cold, effect_io, effect_blocking) {
    return vbatch_cold_drain_batch(
               &self->exchange, HFT_OO_AUDIT_CHANNEL_CAP, hft_oo_cold_audit_handler_,
               &self->cold_persisted_lots, NULL, NULL, out_drained) == VBATCH_OK;
}

@end

// ===========================================================================
// `HftPollable` `@sealed` Hierarchy
// ===========================================================================

__attribute__((objc_root_class))
veriObjC(sealed)
@interface HftPollable
- (HftPollResult)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency);
@end

@implementation HftPollable
- (HftPollResult)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency) {
    (void)now;
    (void)budget;
    return vresult_err(HftPollResult, HFT_POLL_ERR_INVALID_STATE);
}
@end

// --- Subclass 0: Quote TTL Timer Expiry Pollable ---------------------------

veriObjC(sealed, final)
@interface HftQuoteTimerPollable : HftPollable {
@private
    HftOrderBook *book;
    HftLedger    *ledger;
}
- (bool)initWithBook:(HftOrderBook *)book_obj ledger:(HftLedger *)ledger_obj veriObjC(cold);
- (HftPollResult)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency);
@end

@implementation HftQuoteTimerPollable

- (bool)initWithBook:(HftOrderBook *)book_obj ledger:(HftLedger *)ledger_obj veriObjC(cold) {
    if (!book_obj || !ledger_obj) {
        self->book   = (HftOrderBook *)NULL;
        self->ledger = (HftLedger *)NULL;
        return false;
    }
    self->ledger = ledger_obj;
    self->book   = book_obj;
    return true;
}

- (HftPollResult)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency) {
    if (!self->book) {
        return vresult_err(HftPollResult, HFT_POLL_ERR_INVALID_STATE);
    }
    uint64_t expired_order_ids[HFT_OO_TIMER_POLL_BUDGET];
    uint32_t cap = (budget <= HFT_OO_TIMER_POLL_BUDGET) ? budget : HFT_OO_TIMER_POLL_BUDGET;
    uint32_t expired_n = 0u;
    if (![self->book pollExpiredAt:now
                       outOrderIds:expired_order_ids
                        maxExpired:cap
                          outCount:&expired_n] ||
        expired_n == 0u) {
        return vresult_ok(HftPollResult, 0u);
    }
    if (![self->ledger hasRoomForRecords:expired_n]) {
        return vresult_err(HftPollResult, HFT_POLL_ERR_JOURNAL_FULL);
    }
    for (uint32_t i = 0u; i < expired_n; ++i) {
        if (!vresult_is_ok([self->ledger recordTimerExpiry:expired_order_ids[i] at:now])) {
            return (HftPollResult){ .is_ok = false, .value = i, .err = HFT_POLL_ERR_JOURNAL_FULL };
        }
        (void)[self->book expireOrderId:expired_order_ids[i]];
    }
    return vresult_ok(HftPollResult, expired_n);
}

@end

// --- Subclass 1: Wire DMA Market-Data Receiver Pollable --------------------

veriObjC(sealed, final)
@interface HftMarketDataRxPollable : HftPollable {
@private
    HftOoInboundDmaRing  rx_ring;
    HftOoOutboundDmaRing tx_ring;
    HftOrderBook        *book;
    HftLedger           *ledger;
    HftAuditChannel     *audit;
}
- (bool)initWithBook:(HftOrderBook *)book_obj
              ledger:(HftLedger *)ledger_obj
               audit:(HftAuditChannel *)audit_obj veriObjC(cold);
- (HftStepResult)enqueueWireFrame:(struct hft_wire_frame)frame veriObjC(nolatency);
- (bool)processWireFrame:(const struct hft_wire_frame *)frame
                      at:(vticks)now
           ioBookChanged:(bool *)io_changed veriObjC(nolatency);
- (bool)emitTopOfBookAt:(vticks)now veriObjC(nolatency);
- (HftPollResult)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency);
@end

@implementation HftMarketDataRxPollable

- (bool)initWithBook:(HftOrderBook *)book_obj
              ledger:(HftLedger *)ledger_obj
               audit:(HftAuditChannel *)audit_obj veriObjC(cold) {
    vdma_ring_init(&self->rx_ring);
    vdma_ring_init(&self->tx_ring);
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

- (HftStepResult)enqueueWireFrame:(struct hft_wire_frame)frame veriObjC(nolatency) {
    if (!vdma_ring_submit(&self->rx_ring, &frame, sizeof(frame))) {
        return vresult_err(HftStepResult, HFT_STEP_ERR_RX_RING_FULL);
    }
    return vresult_ok(HftStepResult, 1u);
}

- (bool)processWireFrame:(const struct hft_wire_frame *)frame
                      at:(vticks)now
           ioBookChanged:(bool *)io_changed veriObjC(nolatency) {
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
            *io_changed = true;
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
    struct hft_book_snapshot_v1 snap;
    if (![self->book computeSnapshot:&snap
                            lastTick:[self->ledger lastEventTick]
                        ackedBatches:[self->ledger ackedBatches]]) {
        return false;
    }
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
    if (!self->book) {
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
        return vresult_err(HftPollResult, HFT_POLL_ERR_JOURNAL_FULL);
    }

    bool book_changed = false;
    for (uint32_t i = 0u; i < drained; ++i) {
        if (rx_lens[i] == sizeof(struct hft_wire_frame) &&
            ![self processWireFrame:&rx_frames[i] at:now ioBookChanged:&book_changed]) {
            return (HftPollResult){ .is_ok = false, .value = i, .err = HFT_POLL_ERR_JOURNAL_FULL };
        }
    }
    if (book_changed && ![self emitTopOfBookAt:now]) {
        return (HftPollResult){ .is_ok = false, .value = drained, .err = HFT_POLL_ERR_JOURNAL_FULL };
    }
    return vresult_ok(HftPollResult, drained);
}

@end

// --- Subclass 2: Non-Blocking Cold-Batch Completion Pollable ---------------

veriObjC(sealed, final)
@interface HftBatchAckPollable : HftPollable {
@private
    HftAuditChannel *audit;
    HftLedger       *ledger;
}
- (bool)initWithAudit:(HftAuditChannel *)audit_obj ledger:(HftLedger *)ledger_obj veriObjC(cold);
- (HftPollResult)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency);
@end

@implementation HftBatchAckPollable

- (bool)initWithAudit:(HftAuditChannel *)audit_obj ledger:(HftLedger *)ledger_obj veriObjC(cold) {
    if (!audit_obj || !ledger_obj) {
        self->audit  = (HftAuditChannel *)NULL;
        self->ledger = (HftLedger *)NULL;
        return false;
    }
    self->ledger = ledger_obj;
    self->audit  = audit_obj;
    return true;
}

- (HftPollResult)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency) {
    if (!self->audit) {
        return vresult_err(HftPollResult, HFT_POLL_ERR_INVALID_STATE);
    }
    uint32_t cap = (budget <= HFT_OO_ACK_POLL_BUDGET) ? budget : HFT_OO_ACK_POLL_BUDGET;
    uint32_t pending = [self->audit pendingCompletionCount];
    if (cap == 0u || pending == 0u) {
        return vresult_ok(HftPollResult, 0u);
    }
    if (![self->ledger hasRoomForRecords:1u]) {
        return vresult_err(HftPollResult, HFT_POLL_ERR_JOURNAL_FULL);
    }
    uint32_t target = (pending <= cap) ? pending : cap;
    if (!vresult_is_ok([self->ledger recordBatchAcks:target at:now])) {
        return vresult_err(HftPollResult, HFT_POLL_ERR_JOURNAL_FULL);
    }
    struct hft_audit_ack acks[HFT_OO_ACK_POLL_BUDGET];
    uint32_t drained = 0u;
    if (![self->audit pollSteadyCompletions:acks maxItems:target outDrained:&drained]) {
        return vresult_err(HftPollResult, HFT_POLL_ERR_INVALID_STATE);
    }
    return vresult_ok(HftPollResult, drained);
}

@end

// --- Polymorphic `HftPollable *` Runloop (`<vstd/runloop.h>` Untouched) ----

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
- (HftStepResult)stepAt:(vticks)now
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

- (HftStepResult)stepAt:(vticks)now
                  trace:(struct vrunloop_step_result *)out_trace veriObjC(nolatency) {
    if (vticks_lt(now, self->last_step_tick)) {
        return vresult_err(HftStepResult, HFT_STEP_ERR_CLOCK_REGRESSION);
    }

    HftPollableSpan pollables = vspan_from_array(HftPollableSpan, self->slots);
    uint32_t total_work = 0u;
    for (size_t i = 0u; i < (size_t)self->count && i < pollables.len; ++i) {
        HftPollable **p_slot = vspan_at(&pollables, i);
        uint32_t budget = self->budgets[i];
        HftPollResult res = [*p_slot poll:now budget:budget];
        if (vresult_is_ok(res)) {
            uint32_t work = vresult_unwrap_checked(res);
            if (work > budget) {
                return vresult_err(HftStepResult, HFT_STEP_ERR_BUDGET_EXCEEDED);
            }
            total_work += work;
        } else {
            return vresult_err(HftStepResult, res.err);
        }
    }

    self->last_step_tick = now;
    self->step_seq += 1ULL;
    if (out_trace) {
        *out_trace = (struct vrunloop_step_result){
            .tick           = now,
            .step_seq       = self->step_seq,
            .pollable_count = self->count,
            .total_work     = total_work
        };
    }
    return vresult_ok(HftStepResult, total_work);
}

@end

// --- `HftFeedPipeline` (`@final` Class Orchestrating Object Collaborators) -

__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface HftFeedPipeline {
@private
    uint64_t                   vclock_ticks;
    struct sys0_virtual_clock *vclock;
    struct sys0_clock_cal      clock_cal;
    vcore_set                  core_cap;
    varena_cap                 arena_cap;
    vmap_cap                   map_cap;

    HftOrderBook              *book;
    HftLedger                 *ledger;
    HftAuditChannel           *audit;
    HftPollableRunloop        *runloop;
    HftMarketDataRxPollable   *rx_poll;
}
- (bool)bootWithClock:(struct sys0_virtual_clock *)vclock_ptr
             arenaCap:(varena_cap)boot_arena_cap
          steadyArena:(struct veriobjc_stack *)steady_arena
         initialTicks:(uint64_t)initial_ticks
                 book:(HftOrderBook *)book_obj
               ledger:(HftLedger *)ledger_obj
                audit:(HftAuditChannel *)audit_obj
              runloop:(HftPollableRunloop *)runloop_obj
            timerPoll:(HftQuoteTimerPollable *)timer_poll
               rxPoll:(HftMarketDataRxPollable *)rx_poll_obj
              ackPoll:(HftBatchAckPollable *)ack_poll veriObjC(cold, effect_io);

- (HftStepResult)enqueueWireFrame:(struct hft_wire_frame)frame veriObjC(nolatency);
- (HftStepResult)stepSteady veriObjC(nolatency);
- (HftStepResult)hotStep:(struct hft_wire_frame)wire_msg veriObjC(nolatency);

- (uint32_t)rejectedAddCount veriObjC(nolatency);
- (uint32_t)unknownModifyCount veriObjC(nolatency);
- (uint32_t)unknownCancelCount veriObjC(nolatency);

- (bool)capturePersistedState:(struct hft_oo_persisted_state *)out_state veriObjC(nolatency);
- (bool)computeSnapshot:(struct hft_book_snapshot_v1 *)out_snap veriObjC(nolatency);
- (bool)serializeStateVobj:(void *)out_buf
                       cap:(size_t)out_cap
                   written:(size_t *)out_written veriObjC(nolatency);
- (bool)markCheckpointSteady:(void *)out_state_vobj
                         cap:(size_t)out_cap
                     written:(size_t *)out_written
                         seq:(uint64_t *)out_checkpoint_seq veriObjC(nolatency);
- (bool)exportJournalVobj:(void *)out_buf
                      cap:(size_t)out_cap
                  written:(size_t *)out_written veriObjC(nolatency);
- (bool)drainColdAuditOnce:(uint32_t *)out_drained veriObjC(cold, effect_io, effect_blocking);

// Compat-V1 hooks only — delete with `feed_book_pipeline_compat_v1.h` in Tasks 7f.8 / 7f.9:
- (HftOrderBook *)orderBook veriObjC(pure, nolatency);
- (HftLedger *)eventLedger veriObjC(pure, nolatency);
- (vticks)currentClockTicks veriObjC(nolatency);
@end

@implementation HftFeedPipeline

- (bool)bootWithClock:(struct sys0_virtual_clock *)vclock_ptr
             arenaCap:(varena_cap)boot_arena_cap
          steadyArena:(struct veriobjc_stack *)steady_arena
         initialTicks:(uint64_t)initial_ticks
                 book:(HftOrderBook *)book_obj
               ledger:(HftLedger *)ledger_obj
                audit:(HftAuditChannel *)audit_obj
              runloop:(HftPollableRunloop *)runloop_obj
            timerPoll:(HftQuoteTimerPollable *)timer_poll
               rxPoll:(HftMarketDataRxPollable *)rx_poll_obj
              ackPoll:(HftBatchAckPollable *)ack_poll veriObjC(cold, effect_io) {
    self->runloop = (HftPollableRunloop *)NULL;
    if (!vclock_ptr || !steady_arena || !book_obj || !ledger_obj ||
        !audit_obj || !runloop_obj || !timer_poll || !rx_poll_obj || !ack_poll) {
        return false;
    }

    self->vclock_ticks  = initial_ticks;
    vclock_ptr->read_fn = hft_oo_vclock_read_cb_;
    vclock_ptr->ctx     = &self->vclock_ticks;

    vticks start_vt = { .raw = initial_ticks };
    if (!sys0_clock_cal_init(&self->clock_cal, HFT_OO_REF_CLOCK_HZ, start_vt)) {
        return false;
    }

    self->core_cap  = sys0_boot_reserve_cores(HFT_OO_BOOT_CORE_MASK, 0u);
    self->arena_cap = boot_arena_cap;
    self->map_cap   = sys0_boot_map_from_arena(
        self->arena_cap, SYS0_MAP_FLAG_READ | SYS0_MAP_FLAG_WRITE | SYS0_MAP_FLAG_PINNED);

    if (!sys0_core_set_is_valid(self->core_cap) ||
        !sys0_arena_cap_is_valid(self->arena_cap) ||
        !sys0_map_cap_is_valid(self->map_cap)) {
        return false;
    }

    if (![book_obj initWithArena:steady_arena startTick:start_vt] ||
        ![audit_obj initChannel]) {
        return false;
    }
    [ledger_obj initAtTick:start_vt];
    [runloop_obj initAtTick:start_vt];

    if (![timer_poll initWithBook:book_obj ledger:ledger_obj] ||
        ![rx_poll_obj initWithBook:book_obj ledger:ledger_obj audit:audit_obj] ||
        ![ack_poll initWithAudit:audit_obj ledger:ledger_obj]) {
        return false;
    }
    if (![runloop_obj registerPollable:timer_poll budget:HFT_OO_TIMER_POLL_BUDGET] ||
        ![runloop_obj registerPollable:rx_poll_obj budget:HFT_OO_RX_POLL_BUDGET] ||
        ![runloop_obj registerPollable:ack_poll budget:HFT_OO_ACK_POLL_BUDGET]) {
        return false;
    }

    self->vclock  = vclock_ptr;
    self->book    = book_obj;
    self->ledger  = ledger_obj;
    self->audit   = audit_obj;
    self->rx_poll = rx_poll_obj;
    self->runloop = runloop_obj;
    return true;
}

- (HftStepResult)enqueueWireFrame:(struct hft_wire_frame)frame veriObjC(nolatency) {
    if (!self->rx_poll) {
        return vresult_err(HftStepResult, HFT_POLL_ERR_INVALID_STATE);
    }
    return [self->rx_poll enqueueWireFrame:frame];
}

- (HftStepResult)stepSteady veriObjC(nolatency) {
    if (!self->runloop) {
        return vresult_err(HftStepResult, HFT_POLL_ERR_INVALID_STATE);
    }
    vticks now = sys0_virtual_clock_read(self->vclock);
    struct vrunloop_step_result trace;
    return [self->runloop stepAt:now trace:&trace];
}

- (HftStepResult)hotStep:(struct hft_wire_frame)wire_msg veriObjC(nolatency) {
    HftStepResult enq = [self enqueueWireFrame:wire_msg];
    if (vresult_is_ok(enq)) {
        (void)vresult_unwrap_checked(enq);
        return [self stepSteady];
    }
    return enq;
}

- (uint32_t)rejectedAddCount veriObjC(nolatency) {
    return self->book ? [self->book rejectedAddCount] : 0u;
}

- (uint32_t)unknownModifyCount veriObjC(nolatency) {
    return self->book ? [self->book unknownModifyCount] : 0u;
}

- (uint32_t)unknownCancelCount veriObjC(nolatency) {
    return self->book ? [self->book unknownCancelCount] : 0u;
}

- (HftOrderBook *)orderBook veriObjC(pure, nolatency) {
    return self->book;
}

- (HftLedger *)eventLedger veriObjC(pure, nolatency) {
    return self->ledger;
}

- (vticks)currentClockTicks veriObjC(nolatency) {
    return self->vclock ? sys0_virtual_clock_read(self->vclock) : (vticks){ .raw = 0ULL };
}

- (bool)capturePersistedState:(struct hft_oo_persisted_state *)out_state veriObjC(nolatency) {
    if (!out_state || !self->runloop) {
        return false;
    }
    return [self->book buildPersistedState:out_state
                                  lastTick:[self->ledger lastEventTick]
                              ackedBatches:[self->ledger ackedBatches]];
}

- (bool)computeSnapshot:(struct hft_book_snapshot_v1 *)out_snap veriObjC(nolatency) {
    if (!out_snap || !self->runloop) {
        return false;
    }
    return [self->book computeSnapshot:out_snap
                              lastTick:[self->ledger lastEventTick]
                          ackedBatches:[self->ledger ackedBatches]];
}

- (bool)serializeStateVobj:(void *)out_buf
                       cap:(size_t)out_cap
                   written:(size_t *)out_written veriObjC(nolatency) {
    if (!out_buf || !out_written) {
        return false;
    }
    struct hft_oo_persisted_state st;
    if (![self capturePersistedState:&st]) {
        return false;
    }
    *out_written = veriobjc_to_bytes(
        &st, (uint32_t)sizeof(st), HFT_OO_SCHEMA_VERSION,
        HFT_OO_BOOK_SNAPSHOT_TAG, out_buf, out_cap);
    return *out_written > 0u;
}

- (bool)markCheckpointSteady:(void *)out_state_vobj
                         cap:(size_t)out_cap
                     written:(size_t *)out_written
                         seq:(uint64_t *)out_checkpoint_seq veriObjC(nolatency) {
    if (!out_state_vobj) {
        return false;
    }
    struct hft_oo_persisted_state st;
    if (![self capturePersistedState:&st]) {
        return false;
    }
    return [self->ledger markCheckpointPayload:&st
                                  payloadBytes:(uint32_t)sizeof(st)
                                       typeTag:HFT_OO_BOOK_SNAPSHOT_TAG
                                            at:sys0_virtual_clock_read(self->vclock)
                                        outBuf:out_state_vobj
                                           cap:out_cap
                                       written:out_written
                                           seq:out_checkpoint_seq];
}

- (bool)exportJournalVobj:(void *)out_buf
                      cap:(size_t)out_cap
                  written:(size_t *)out_written veriObjC(nolatency) {
    if (!self->runloop) {
        return false;
    }
    return [self->ledger exportJournalVobj:out_buf cap:out_cap written:out_written];
}

- (bool)drainColdAuditOnce:(uint32_t *)out_drained veriObjC(cold, effect_io, effect_blocking) {
    if (!self->runloop) {
        return false;
    }
    return [self->audit drainColdOnce:out_drained];
}

@end

// --- Cold Boot Arena Helper & Pipeline Factory -----------------------------

veriObjC(cold, effect_io)
static inline bool hft_oo_bind_pinned_arena(
    void *backing,
    size_t bytes,
    varena_cap *out_cap,
    struct veriobjc_stack *out_arena
) {
    if (!backing || !out_cap || !out_arena) {
        return false;
    }
    *out_cap = sys0_boot_reserve_arena(backing, bytes, SYS0_ARENA_FLAG_PINNED);
    return sys0_arena_cap_bind_stack(*out_cap, out_arena);
}

struct hft_oo_pipeline_parts {
    HftFeedPipeline         *pipeline;
    HftOrderBook            *book;
    HftLedger               *ledger;
    HftAuditChannel         *audit;
    HftPollableRunloop      *runloop;
    HftQuoteTimerPollable   *timer_poll;
    HftMarketDataRxPollable *rx_poll;
    HftBatchAckPollable     *ack_poll;
};

veriObjC(cold, effect_io)
static inline HftFeedPipeline *hft_oo_wire_pipeline_(
    struct hft_oo_pipeline_parts parts,
    struct sys0_virtual_clock *vclock_ptr,
    varena_cap boot_arena_cap,
    struct veriobjc_stack *steady_arena,
    uint64_t initial_ticks
) {
    if (!parts.pipeline ||
        ![parts.pipeline bootWithClock:vclock_ptr
                              arenaCap:boot_arena_cap
                           steadyArena:steady_arena
                          initialTicks:initial_ticks
                                  book:parts.book
                                ledger:parts.ledger
                                 audit:parts.audit
                               runloop:parts.runloop
                             timerPoll:parts.timer_poll
                                rxPoll:parts.rx_poll
                               ackPoll:parts.ack_poll]) {
        return (HftFeedPipeline *)NULL;
    }
    return parts.pipeline;
}

#define hft_oo_create_pipeline(steady_arena_ptr, boot_arena_cap, vclock_ptr, initial_ticks) \
    hft_oo_wire_pipeline_( \
        (struct hft_oo_pipeline_parts){ \
            .pipeline   = veriobjc_alloc_sealed(HftFeedPipeline, (steady_arena_ptr)), \
            .book       = veriobjc_alloc_sealed(HftOrderBook, (steady_arena_ptr)), \
            .ledger     = veriobjc_alloc_sealed(HftLedger, (steady_arena_ptr)), \
            .audit      = veriobjc_alloc_sealed(HftAuditChannel, (steady_arena_ptr)), \
            .runloop    = veriobjc_alloc_sealed(HftPollableRunloop, (steady_arena_ptr)), \
            .timer_poll = veriobjc_alloc_sealed(HftQuoteTimerPollable, (steady_arena_ptr)), \
            .rx_poll    = veriobjc_alloc_sealed(HftMarketDataRxPollable, (steady_arena_ptr)), \
            .ack_poll   = veriobjc_alloc_sealed(HftBatchAckPollable, (steady_arena_ptr)) \
        }, \
        (vclock_ptr), (boot_arena_cap), (steady_arena_ptr), (initial_ticks))

// ===========================================================================
// `HftReplayer` — Dedicated `@final` Journal Replay Class
// ===========================================================================
// Owns an `HftOrderBook` instance, `last_tick`, and `acked_batches`, interprets
// journal records outside `HftOrderBook`, and builds `hft_oo_persisted_state`
// ONCE at the final journal sequence (`rec->seq == final_seq`) rather than on
// every intermediate record.

__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface HftReplayer {
@private
    HftOrderBook                  *book;
    struct veriobjc_stack         *replay_arena;
    uint8_t                       *arena_mark;
    struct hft_oo_persisted_state *working_state;
    uint64_t                       last_tick;
    uint64_t                       final_seq;
    uint32_t                       state_build_count;
    uint16_t                       acked_batches;
    bool                           hydrate_from_working_state;
    bool                           has_final_seq;
}
- (bool)initWithBook:(HftOrderBook *)book_obj
               arena:(struct veriobjc_stack *)arena
        initialTicks:(uint64_t)initial_ticks veriObjC(cold);
- (bool)resetAtTick:(uint64_t)initial_ticks veriObjC(cold);
- (bool)prepareFullJournal:(const void *)journal_buf
                       len:(size_t)journal_len
              initialTicks:(uint64_t)initial_ticks
                  outState:(struct hft_oo_persisted_state *)out_state veriObjC(cold);
- (bool)prepareCheckpointJournal:(const void *)journal_buf
                             len:(size_t)journal_len
                    workingState:(struct hft_oo_persisted_state *)io_working_state veriObjC(cold);
- (bool)stepJournalRecord:(const struct veriobjc_journal_record_v1 *)rec veriObjC(cold);
- (bool)applyRecord:(const struct veriobjc_journal_record_v1 *)rec veriObjC(cold);
- (bool)buildFinalState:(struct hft_oo_persisted_state *)out_state veriObjC(cold);
- (uint64_t)lastTick veriObjC(pure, nolatency);
- (uint16_t)ackedBatches veriObjC(pure, nolatency);
- (uint32_t)stateBuildCount veriObjC(pure, nolatency);
- (HftOrderBook *)book veriObjC(pure, nolatency);
@end

@implementation HftReplayer

veriObjC(cold)
static inline bool hft_replayer_bind_journal_bounds_(
    HftReplayer *self,
    const void *journal_buf,
    size_t journal_len
) {
    uint32_t rec_count = 0u;
    const struct veriobjc_journal_record_v1 *recs =
        (const struct veriobjc_journal_record_v1 *)veriobjc_from_bytes(
            journal_buf, journal_len, VERIOBJC_JOURNAL_V1_TAG,
            (uint32_t)sizeof(struct veriobjc_journal_record_v1), &rec_count);
    self->final_seq     = 0ULL;
    self->has_final_seq = false;
    if (recs && rec_count > 0u) {
        for (uint32_t k = rec_count; k > 0u; --k) {
            if (recs[k - 1u].source_kind != VJOURNAL_SRC_CHECKPOINT) {
                self->final_seq     = recs[k - 1u].seq;
                self->has_final_seq = true;
                break;
            }
        }
    }
    return true;
}

- (bool)initWithBook:(HftOrderBook *)book_obj
               arena:(struct veriobjc_stack *)arena
        initialTicks:(uint64_t)initial_ticks veriObjC(cold) {
    if (!book_obj || !arena) {
        return false;
    }
    self->book         = book_obj;
    self->replay_arena = arena;
    self->arena_mark   = arena->top;
    return [self resetAtTick:initial_ticks];
}

- (bool)resetAtTick:(uint64_t)initial_ticks veriObjC(cold) {
    if (!self->book || !self->replay_arena || !self->arena_mark) {
        return false;
    }
    veriobjc_stack_reset(self->replay_arena, self->arena_mark);
    if (![self->book initWithArena:self->replay_arena
                         startTick:(vticks){ .raw = initial_ticks }]) {
        return false;
    }
    self->working_state              = (struct hft_oo_persisted_state *)NULL;
    self->last_tick                  = initial_ticks;
    self->final_seq                  = 0ULL;
    self->state_build_count          = 0u;
    self->acked_batches              = 0u;
    self->hydrate_from_working_state = false;
    self->has_final_seq              = false;
    return true;
}

- (bool)prepareFullJournal:(const void *)journal_buf
                       len:(size_t)journal_len
              initialTicks:(uint64_t)initial_ticks
                  outState:(struct hft_oo_persisted_state *)out_state veriObjC(cold) {
    if (!out_state || ![self resetAtTick:initial_ticks]) {
        return false;
    }
    __builtin_memset(out_state, 0, sizeof(*out_state));
    out_state->summary.last_tick = initial_ticks;
    self->working_state = out_state;
    return hft_replayer_bind_journal_bounds_(self, journal_buf, journal_len);
}

- (bool)prepareCheckpointJournal:(const void *)journal_buf
                             len:(size_t)journal_len
                    workingState:(struct hft_oo_persisted_state *)io_working_state veriObjC(cold) {
    if (!io_working_state || ![self resetAtTick:0ULL]) {
        return false;
    }
    __builtin_memset(io_working_state, 0, sizeof(*io_working_state));
    self->working_state              = io_working_state;
    self->hydrate_from_working_state = true;
    return hft_replayer_bind_journal_bounds_(self, journal_buf, journal_len);
}

- (bool)stepJournalRecord:(const struct veriobjc_journal_record_v1 *)rec veriObjC(cold) {
    if (!rec || !self->book) {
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
        if (vresult_is_ok([self->book expireOrderId:jrec.order_id])) {
            self->last_tick = rec->tick_raw;
        }
        return true;
    }
    if (rec->source_id == HFT_JSRC_BATCH_ACK) {
        if (rec->payload_len != sizeof(struct hft_batch_ack_jrec)) {
            return false;
        }
        struct hft_batch_ack_jrec jrec;
        __builtin_memcpy(&jrec, rec->payload, sizeof(jrec));
        self->acked_batches = (uint16_t)(self->acked_batches + (uint16_t)jrec.ack_count);
        self->last_tick     = rec->tick_raw;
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
            HftBookApplyResult app =
                [self->book applyDecodedEvent:ev at:(vticks){ .raw = rec->tick_raw }];
            self->last_tick = rec->tick_raw;
            if (vresult_is_ok(app)) {
                (void)vresult_unwrap_checked(app);
            }
            return true;
        }
        return false;
    }
    return false;
}

- (bool)applyRecord:(const struct veriobjc_journal_record_v1 *)rec veriObjC(cold) {
    if (!rec || !self->book) {
        return false;
    }
    if (self->hydrate_from_working_state) {
        if (!self->working_state) {
            return false;
        }
        self->last_tick     = self->working_state->summary.last_tick;
        self->acked_batches = self->working_state->summary.acked_batches;
        if (![self->book restoreFromPersistedState:self->working_state
                                            atTick:(vticks){ .raw = self->last_tick }]) {
            return false;
        }
        self->hydrate_from_working_state = false;
    }
    if (![self stepJournalRecord:rec]) {
        return false;
    }
    // Materialize `working_state` ONCE at the final record rather than after every record.
    if (self->working_state && (!self->has_final_seq || rec->seq == self->final_seq)) {
        return [self buildFinalState:self->working_state];
    }
    return true;
}

- (bool)buildFinalState:(struct hft_oo_persisted_state *)out_state veriObjC(cold) {
    if (!out_state || !self->book) {
        return false;
    }
    self->state_build_count++;
    return [self->book buildPersistedState:out_state
                                  lastTick:self->last_tick
                              ackedBatches:self->acked_batches];
}

- (uint64_t)lastTick veriObjC(pure, nolatency) {
    return self->last_tick;
}

- (uint16_t)ackedBatches veriObjC(pure, nolatency) {
    return self->acked_batches;
}

- (uint32_t)stateBuildCount veriObjC(pure, nolatency) {
    return self->state_build_count;
}

- (HftOrderBook *)book veriObjC(pure, nolatency) {
    return self->book;
}

@end

// Single thin C adapter required by Stable `<host/journal_replay.h>` (`rt_journal_replay_step_fn`).
// Typed 1-field box avoids casting `void *` directly to `@final` `HftReplayer *` (`VOBJC-DYN-018`).
struct hft_oo_replayer_cb_box {
    HftReplayer *replayer;
};

veriObjC(cold)
static inline bool hft_oo_replayer_step_adapter(
    const struct veriobjc_journal_record_v1 *rec,
    void *ctx
) {
    const struct hft_oo_replayer_cb_box *box = (const struct hft_oo_replayer_cb_box *)ctx;
    return (box && box->replayer) ? [box->replayer applyRecord:rec] : false;
}
