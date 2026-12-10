#pragma once
// hft_oo_types.h — Flat wire/book/journal structs, domain constants, and result types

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
#include <vstd/clock_sealed.h>
#include <vstd/runloop.h>
#include <vstd/runloop_sealed.h>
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
#define HFT_POLL_ERR_AUDIT_FULL        6u
#define HFT_POLL_ERR_BOOK_ERROR        7u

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

veriObjC(pure, nolatency)
static inline struct hft_wire_frame hft_frame_bid(
    uint64_t order_id,
    uint32_t price_ticks,
    uint32_t qty_lots,
    uint64_t ttl_ticks,
    uint32_t wire_seq
) {
    return (struct hft_wire_frame){
        .order_id      = order_id,
        .ttl_ticks     = ttl_ticks,
        .price_ticks   = price_ticks,
        .qty_lots      = qty_lots,
        .msg_kind      = HFT_MSG_ADD_BID,
        .instrument_id = 1u,
        .wire_seq      = wire_seq
    };
}

veriObjC(pure, nolatency)
static inline struct hft_wire_frame hft_frame_ask(
    uint64_t order_id,
    uint32_t price_ticks,
    uint32_t qty_lots,
    uint64_t ttl_ticks,
    uint32_t wire_seq
) {
    return (struct hft_wire_frame){
        .order_id      = order_id,
        .ttl_ticks     = ttl_ticks,
        .price_ticks   = price_ticks,
        .qty_lots      = qty_lots,
        .msg_kind      = HFT_MSG_ADD_ASK,
        .instrument_id = 1u,
        .wire_seq      = wire_seq
    };
}

veriObjC(pure, nolatency)
static inline struct hft_wire_frame hft_frame_modify(
    uint64_t order_id,
    uint32_t price_ticks,
    uint32_t qty_lots,
    uint32_t wire_seq
) {
    return (struct hft_wire_frame){
        .order_id      = order_id,
        .ttl_ticks     = 0ULL,
        .price_ticks   = price_ticks,
        .qty_lots      = qty_lots,
        .msg_kind      = HFT_MSG_MODIFY_QTY,
        .instrument_id = 1u,
        .wire_seq      = wire_seq
    };
}

veriObjC(pure, nolatency)
static inline struct hft_wire_frame hft_frame_trade(
    uint64_t order_id,
    uint32_t price_ticks,
    uint32_t qty_lots,
    uint32_t wire_seq
) {
    return (struct hft_wire_frame){
        .order_id      = order_id,
        .ttl_ticks     = 0ULL,
        .price_ticks   = price_ticks,
        .qty_lots      = qty_lots,
        .msg_kind      = HFT_MSG_TRADE,
        .instrument_id = 1u,
        .wire_seq      = wire_seq
    };
}

veriObjC(pure, nolatency)
static inline struct hft_wire_frame hft_frame_cancel(
    uint64_t order_id,
    uint32_t wire_seq
) {
    return (struct hft_wire_frame){
        .order_id      = order_id,
        .ttl_ticks     = 0ULL,
        .price_ticks   = 0u,
        .qty_lots      = 0u,
        .msg_kind      = HFT_MSG_CANCEL,
        .instrument_id = 1u,
        .wire_seq      = wire_seq
    };
}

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

struct veriObjC(flat) hft_ev_trade_payload {
    uint64_t order_id;
    uint32_t price_ticks;
    uint32_t qty_lots;
};

vvariant_def(HftDecodedEvent, hft_event_tag_t, {
    struct hft_ev_add_payload    add;
    struct hft_ev_mod_payload    mod;
    struct hft_ev_cancel_payload cancel;
    struct hft_ev_trade_payload  trade;
});

typedef enum
#ifdef __cplusplus
    : uint32_t
#endif
{
    HFT_APPLY_APPLIED  = 0u,
    HFT_APPLY_REJECTED = 1u
} hft_apply_status_t;

typedef enum
#ifdef __cplusplus
    : uint32_t
#endif
{
    HFT_REJECT_NONE           = 0u,
    HFT_REJECT_CAPACITY_FULL  = 1u,
    HFT_REJECT_TIMER_REFUSED  = 2u,
    HFT_REJECT_UNKNOWN_MODIFY = 3u,
    HFT_REJECT_UNKNOWN_CANCEL = 4u,
    HFT_REJECT_UNKNOWN_TRADE  = 5u
} hft_reject_reason_t;

struct veriObjC(flat) hft_book_apply_outcome {
    uint64_t            traded_order_id;
    uint32_t            traded_price_ticks;
    uint32_t            fill_lots;
    hft_apply_status_t  status;
    hft_reject_reason_t rejection;
    uint32_t            book_changed;
    uint32_t            _pad;
};
HFT_OO_STATIC_ASSERT(sizeof(struct hft_book_apply_outcome) == 32u,
                     "hft_book_apply_outcome must be 32 bytes with zero implicit padding");

vresult_def(HftDecodeResult, HftDecodedEvent, uint32_t);
vresult_def(HftBookOpResult, uint32_t, uint32_t);
typedef HftBookOpResult HftBookAddResult;
vresult_def(HftBookApplyResult, struct hft_book_apply_outcome, uint32_t);
vresult_def(HftLedgerResult, uint32_t, uint32_t);
vresult_def(HftAuditResult, uint32_t, uint32_t);
typedef vrunloop_poll_result_t        HftPollResult;
typedef vrunloop_sealed_step_result_t HftStepResult;

veriObjC(pure, nolatency)
static inline bool hft_step_ok(HftStepResult res) {
    return vresult_is_ok(res);
}

veriObjC(pure, nolatency)
static inline HftPollResult hft_poll_err_journal_full(uint32_t partial_work) {
    return (HftPollResult){
        .is_ok = false,
        .value = partial_work,
        .err   = HFT_POLL_ERR_JOURNAL_FULL
    };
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
    uint32_t                    capacity_rejected_adds;
    uint32_t                    timer_refused_adds;
    uint32_t                    unknown_modify_count;
    uint32_t                    unknown_cancel_count;
    uint32_t                    unknown_trade_count;
    struct hft_oo_order_slot    slots[HFT_OO_MAX_ORDERS];
};
HFT_OO_STATIC_ASSERT(sizeof(struct hft_oo_persisted_state) == 1600u,
                     "hft_oo_persisted_state must be 1600 bytes with zero implicit padding");

// --- Kit Container Specializations (7a + 7e) -------------------------------

vblocklist_def(HftOoOrderBlocklist, struct hft_book_order, HFT_OO_BLOCK_CAP, HFT_OO_MAX_BLOCKS);
vdma_ring_def(HftOoInboundDmaRing, HFT_OO_DMA_FRAME_BYTES, HFT_OO_DMA_RING_CAP);
vdma_ring_def(HftOoOutboundDmaRing, HFT_OO_DMA_FRAME_BYTES, HFT_OO_DMA_RING_CAP);
vtimer_wheel_def(HftOoQuoteTimerWheel, 6, 2, HFT_OO_MAX_ORDERS);
vjournal_def(HftOoTrafficJournal, HFT_OO_JOURNAL_RECORD_CAP);
vbatch_exchange_def(HftOoAuditBatchEx, struct hft_audit_req, struct hft_audit_ack, HFT_OO_AUDIT_CHANNEL_CAP);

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
        struct hft_ev_trade_payload p = { f->order_id, f->price_ticks, f->qty_lots };
        return vresult_ok(HftDecodeResult, vvariant_make(HftDecodedEvent, HFT_EV_TRADE, trade, p));
    }
    return hft_oo_decode_err_(HFT_DECODE_ERR_UNKNOWN_KIND);
}

// --- Checkpoint Request/Output Parameter Structs ---------------------------

struct hft_ledger_checkpoint_req {
    const void *payload;
    uint32_t    payload_bytes;
    uint16_t    type_tag;
    vticks      at_tick;
};

struct hft_ledger_checkpoint_out {
    void     *buf;
    size_t    cap;
    size_t   *written;
    uint64_t *seq;
};

struct veriObjC(flat) hft_oo_cold_wait_config {
    uint32_t sleep_ns;
    uint32_t reserved_pad;
    uint64_t wait_calls;
};
HFT_OO_STATIC_ASSERT(sizeof(struct hft_oo_cold_wait_config) == 16u,
                     "hft_oo_cold_wait_config must be 16 bytes with zero implicit padding");

// --- Cold Boot Arena Helper ------------------------------------------------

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
