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
#include <vstd/partition.h>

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
#define HFT_OO_JOURNAL_RECORD_CAP      4096u
#define HFT_OO_AUDIT_CHANNEL_CAP       16u
#define HFT_OO_BOOT_ARENA_BYTES        (512u * 1024u)
#define HFT_OO_JOURNAL_TAPE_CAP        (320u * 1024u)

#define HFT_WIRE_CANCEL_BYTES          16u
#define HFT_WIRE_MOD_TRADE_BYTES       24u
#define HFT_WIRE_ADD_BYTES             32u
#define HFT_WIRE_MIN_BYTES             HFT_WIRE_CANCEL_BYTES
#define HFT_WIRE_MAX_BYTES             HFT_OO_DMA_FRAME_BYTES
#define HFT_OO_SEEDED_FEED_MSG_COUNT   1200u
#define HFT_OO_SEEDED_FEED_SEED        0x7F80DEC0DE202612ULL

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
#define HFT_DECODE_ERR_TRUNCATED       6u
#define HFT_DECODE_ERR_OVERSIZED       7u

#define HFT_BOOK_ERR_INVALID_ARG       1u
#define HFT_BOOK_ERR_CAPACITY_FULL     2u
#define HFT_BOOK_ERR_ARENA_EXHAUST     3u
#define HFT_BOOK_ERR_TIMER_REFUSED     4u
#define HFT_BOOK_ERR_NOT_FOUND         5u
#define HFT_BOOK_ERR_DUPLICATE_ID      6u

#define HFT_LEDGER_ERR_INVALID_ARG     1u
#define HFT_LEDGER_ERR_JOURNAL_FULL    2u

#define HFT_AUDIT_ERR_CHANNEL_FULL     1u

#define HFT_POLL_ERR_INVALID_STATE      1u
#define HFT_POLL_ERR_JOURNAL_FULL       2u
#define HFT_STEP_ERR_CLOCK_REGRESSION   3u
#define HFT_STEP_ERR_BUDGET_EXCEEDED    4u
#define HFT_STEP_ERR_RX_RING_FULL       5u
#define HFT_POLL_ERR_AUDIT_FULL         6u
#define HFT_POLL_ERR_BOOK_ERROR         7u
#define HFT_STEP_ERR_WIRE_FRAME_INVALID 8u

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
    HFT_REJECT_UNKNOWN_TRADE  = 5u,
    HFT_REJECT_DUPLICATE_ID   = 6u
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
    uint32_t                    duplicate_id_adds;
    uint32_t                    unknown_modify_count;
    uint32_t                    unknown_cancel_count;
    uint32_t                    unknown_trade_count;
    uint32_t                    _reserved_pad;
    struct hft_oo_order_slot    slots[HFT_OO_MAX_ORDERS];
};
HFT_OO_STATIC_ASSERT(sizeof(struct hft_oo_persisted_state) == 1608u,
                     "hft_oo_persisted_state must be 1608 bytes with zero implicit padding");

// --- Kit Container Specializations (7a + 7e) -------------------------------

vblocklist_def(HftOoOrderBlocklist, struct hft_book_order, HFT_OO_BLOCK_CAP, HFT_OO_MAX_BLOCKS);
vdma_ring_def(HftOoInboundDmaRing, HFT_OO_DMA_FRAME_BYTES, HFT_OO_DMA_RING_CAP);
vdma_ring_def(HftOoOutboundDmaRing, HFT_OO_DMA_FRAME_BYTES, HFT_OO_DMA_RING_CAP);
vtimer_wheel_def(HftOoQuoteTimerWheel, 6, 2, HFT_OO_MAX_ORDERS);
vjournal_def(HftOoTrafficJournal, HFT_OO_JOURNAL_RECORD_CAP);
vbatch_exchange_def(HftOoAuditBatchEx, struct hft_audit_req, struct hft_audit_ack, HFT_OO_AUDIT_CHANNEL_CAP);

// --- Variable-Length Little-Endian Byte Wire Codec & Parser (`Task 7f.8`) --
//
// Wire Envelope Layout (little-endian, fits 32B DMA ring & Journal v1 payload):
//   [0]      uint8_t  frame_len      (16 = CANCEL, 24 = MODIFY/TRADE, 32 = ADD)
//   [1]      uint8_t  msg_kind       (1 = ADD_BID, 2 = ADD_ASK, 3 = MODIFY_QTY, 4 = CANCEL, 5 = TRADE)
//   [2..3]   uint16_t instrument_id  (LE)
//   [4..7]   uint32_t wire_seq       (LE)
//   [8..15]  uint64_t order_id       (LE)
//   [16..19] uint32_t price_ticks    (LE, present when frame_len >= 24)
//   [20..23] uint32_t qty_lots       (LE, present when frame_len >= 24)
//   [24..31] uint64_t ttl_ticks      (LE, present when frame_len == 32)

struct veriObjC(flat) hft_wire_packet {
    uint8_t  bytes[HFT_OO_DMA_FRAME_BYTES];
    uint32_t byte_len;
    uint32_t _pad;
};
HFT_OO_STATIC_ASSERT(sizeof(struct hft_wire_packet) == 40u,
                     "hft_wire_packet must be 40 bytes with zero implicit padding");

veriObjC(pure, nolatency)
static inline void hft_wire_write_le16_(uint8_t *dst, uint16_t v) {
    dst[0] = (uint8_t)(v & 0xFFu);
    dst[1] = (uint8_t)((v >> 8u) & 0xFFu);
}

veriObjC(pure, nolatency)
static inline void hft_wire_write_le32_(uint8_t *dst, uint32_t v) {
    dst[0] = (uint8_t)(v & 0xFFu);
    dst[1] = (uint8_t)((v >> 8u) & 0xFFu);
    dst[2] = (uint8_t)((v >> 16u) & 0xFFu);
    dst[3] = (uint8_t)((v >> 24u) & 0xFFu);
}

veriObjC(pure, nolatency)
static inline void hft_wire_write_le64_(uint8_t *dst, uint64_t v) {
    for (uint32_t i = 0u; i < 8u; ++i) {
        dst[i] = (uint8_t)((v >> (i * 8u)) & 0xFFULL);
    }
}

veriObjC(pure, nolatency)
static inline uint16_t hft_wire_read_le16_(const uint8_t *src) {
    return (uint16_t)((uint16_t)src[0] | ((uint16_t)src[1] << 8u));
}

veriObjC(pure, nolatency)
static inline uint32_t hft_wire_read_le32_(const uint8_t *src) {
    return (uint32_t)src[0] |
           ((uint32_t)src[1] << 8u) |
           ((uint32_t)src[2] << 16u) |
           ((uint32_t)src[3] << 24u);
}

veriObjC(pure, nolatency)
static inline uint64_t hft_wire_read_le64_(const uint8_t *src) {
    uint64_t acc = 0ULL;
    for (uint32_t i = 0u; i < 8u; ++i) {
        acc |= ((uint64_t)src[i] << (i * 8u));
    }
    return acc;
}

veriObjC(pure, nolatency)
static inline uint32_t hft_wire_expected_len_for_kind_(uint16_t msg_kind) {
    if (msg_kind == HFT_MSG_ADD_BID || msg_kind == HFT_MSG_ADD_ASK) {
        return HFT_WIRE_ADD_BYTES;
    }
    if (msg_kind == HFT_MSG_MODIFY_QTY || msg_kind == HFT_MSG_TRADE) {
        return HFT_WIRE_MOD_TRADE_BYTES;
    }
    if (msg_kind == HFT_MSG_CANCEL) {
        return HFT_WIRE_CANCEL_BYTES;
    }
    return 0u;
}

veriObjC(pure, nolatency)
static inline bool hft_oo_encode_wire_frame(
    const struct hft_wire_frame *f,
    struct hft_wire_packet *out_pkt
) {
    if (!f || !out_pkt || f->msg_kind > 0xFFu) {
        return false;
    }
    uint32_t exp_len = hft_wire_expected_len_for_kind_(f->msg_kind);
    if (exp_len == 0u) {
        return false;
    }
    __builtin_memset(out_pkt, 0, sizeof(*out_pkt));
    out_pkt->bytes[0] = (uint8_t)exp_len;
    out_pkt->bytes[1] = (uint8_t)f->msg_kind;
    hft_wire_write_le16_(&out_pkt->bytes[2], f->instrument_id);
    hft_wire_write_le32_(&out_pkt->bytes[4], f->wire_seq);
    hft_wire_write_le64_(&out_pkt->bytes[8], f->order_id);
    if (exp_len >= HFT_WIRE_MOD_TRADE_BYTES) {
        hft_wire_write_le32_(&out_pkt->bytes[16], f->price_ticks);
        hft_wire_write_le32_(&out_pkt->bytes[20], f->qty_lots);
    }
    if (exp_len == HFT_WIRE_ADD_BYTES) {
        hft_wire_write_le64_(&out_pkt->bytes[24], f->ttl_ticks);
    }
    out_pkt->byte_len = exp_len;
    return true;
}

veriObjC(pure, nolatency)
static inline HftDecodeResult hft_oo_decode_err_(uint32_t err_code) {
    HftDecodedEvent zero_ev;
    __builtin_memset(&zero_ev, 0, sizeof(zero_ev));
    return (HftDecodeResult){ .is_ok = false, .value = zero_ev, .err = err_code };
}

veriObjC(pure, nolatency)
static inline HftDecodeResult hft_oo_parse_wire_bytes(const uint8_t *buf, size_t avail_len) {
    if (!buf || avail_len < HFT_WIRE_MIN_BYTES) {
        return hft_oo_decode_err_(HFT_DECODE_ERR_TRUNCATED);
    }
    if (avail_len > HFT_WIRE_MAX_BYTES) {
        return hft_oo_decode_err_(HFT_DECODE_ERR_OVERSIZED);
    }
    uint32_t frame_len = (uint32_t)buf[0];
    uint16_t msg_kind  = (uint16_t)buf[1];
    if (frame_len > HFT_WIRE_MAX_BYTES) {
        return hft_oo_decode_err_(HFT_DECODE_ERR_OVERSIZED);
    }
    if (frame_len < HFT_WIRE_MIN_BYTES || (size_t)frame_len > avail_len) {
        return hft_oo_decode_err_(HFT_DECODE_ERR_TRUNCATED);
    }
    if (avail_len > (size_t)frame_len) {
        return hft_oo_decode_err_(HFT_DECODE_ERR_OVERSIZED);
    }
    uint32_t exp_len = hft_wire_expected_len_for_kind_(msg_kind);
    if (exp_len == 0u) {
        return hft_oo_decode_err_(HFT_DECODE_ERR_UNKNOWN_KIND);
    }
    if (frame_len < exp_len) {
        return hft_oo_decode_err_(HFT_DECODE_ERR_TRUNCATED);
    }
    if (frame_len > exp_len) {
        return hft_oo_decode_err_(HFT_DECODE_ERR_OVERSIZED);
    }

    (void)hft_wire_read_le16_(&buf[2]);
    (void)hft_wire_read_le32_(&buf[4]);
    uint64_t order_id = hft_wire_read_le64_(&buf[8]);
    if (order_id == 0ULL) {
        return hft_oo_decode_err_(HFT_DECODE_ERR_NULL_OR_ZERO_ID);
    }

    if (msg_kind == HFT_MSG_ADD_BID || msg_kind == HFT_MSG_ADD_ASK) {
        uint32_t price_ticks = hft_wire_read_le32_(&buf[16]);
        uint32_t qty_lots    = hft_wire_read_le32_(&buf[20]);
        uint64_t ttl_ticks   = hft_wire_read_le64_(&buf[24]);
        if (price_ticks == 0u || qty_lots == 0u) {
            return hft_oo_decode_err_(HFT_DECODE_ERR_INVALID_ADD);
        }
        struct hft_ev_add_payload p = { order_id, ttl_ticks, price_ticks, qty_lots };
        hft_event_tag_t tag = (msg_kind == HFT_MSG_ADD_BID) ? HFT_EV_ADD_BID : HFT_EV_ADD_ASK;
        return vresult_ok(HftDecodeResult, vvariant_make(HftDecodedEvent, tag, add, p));
    }
    if (msg_kind == HFT_MSG_MODIFY_QTY) {
        uint32_t price_ticks = hft_wire_read_le32_(&buf[16]);
        uint32_t qty_lots    = hft_wire_read_le32_(&buf[20]);
        if (qty_lots == 0u) {
            return hft_oo_decode_err_(HFT_DECODE_ERR_INVALID_MODIFY);
        }
        struct hft_ev_mod_payload p = { order_id, price_ticks, qty_lots };
        return vresult_ok(HftDecodeResult, vvariant_make(HftDecodedEvent, HFT_EV_MODIFY_QTY, mod, p));
    }
    if (msg_kind == HFT_MSG_CANCEL) {
        struct hft_ev_cancel_payload p = { order_id };
        return vresult_ok(HftDecodeResult, vvariant_make(HftDecodedEvent, HFT_EV_CANCEL, cancel, p));
    }
    uint32_t price_ticks = hft_wire_read_le32_(&buf[16]);
    uint32_t qty_lots    = hft_wire_read_le32_(&buf[20]);
    if (price_ticks == 0u || qty_lots == 0u) {
        return hft_oo_decode_err_(HFT_DECODE_ERR_INVALID_TRADE);
    }
    struct hft_ev_trade_payload p = { order_id, price_ticks, qty_lots };
    return vresult_ok(HftDecodeResult, vvariant_make(HftDecodedEvent, HFT_EV_TRADE, trade, p));
}

veriObjC(pure, nolatency)
static inline HftDecodeResult hft_oo_decode_wire_frame(const struct hft_wire_frame *f) {
    if (!f) {
        return hft_oo_decode_err_(HFT_DECODE_ERR_NULL_OR_ZERO_ID);
    }
    struct hft_wire_packet pkt;
    if (!hft_oo_encode_wire_frame(f, &pkt)) {
        return hft_oo_decode_err_(HFT_DECODE_ERR_UNKNOWN_KIND);
    }
    return hft_oo_parse_wire_bytes(pkt.bytes, pkt.byte_len);
}

// Deterministic seeded >=1,000-message wire-packet generator (`Task 7f.8`):
// Produces little-endian variable-length wire packets covering:
//   - Pinned anchor resting orders (`10000..10007`, TTL=0) so >=8 orders stay live at all times;
//   - Initial 72-order book-filling burst (`0..71`) hitting all 64 book slots + 8 capacity rejections
//     + short-TTL orders (`10008..10063`) that expire via `HftQuoteTimerPollable`;
//   - Duplicate active order-ID adds (`10000..10003`), unknown cancels/modifies/trades (`700000+`),
//     revolving quote adds/modifies/cancels (`20000+`), and partial trades against anchor orders.
veriObjC(pure, nolatency)
static inline bool hft_oo_generate_seeded_wire_packet(
    uint64_t seed,
    uint32_t msg_idx,
    struct hft_wire_packet *out_pkt,
    uint64_t *out_tick_delta
) {
    if (!out_pkt || !out_tick_delta) {
        return false;
    }
    uint64_t r = vdet_rng_at(seed, (uint64_t)msg_idx);
    uint32_t seq = msg_idx + 1u;
    struct hft_wire_frame wf;

    if (msg_idx < 8u) {
        // 8 permanent high-qty anchor orders (4 bids, 4 asks, TTL=0) never cancelled or exhausted
        bool is_bid = (msg_idx < 4u);
        uint32_t px = is_bid ? (9990u + msg_idx * 2u) : (10010u + (msg_idx - 4u) * 2u);
        wf = is_bid
            ? hft_frame_bid(10000ULL + (uint64_t)msg_idx, px, 5000u, 0ULL, seq)
            : hft_frame_ask(10000ULL + (uint64_t)msg_idx, px, 5000u, 0ULL, seq);
        *out_tick_delta = 1ULL;
        return hft_oo_encode_wire_frame(&wf, out_pkt);
    }

    if (msg_idx < 74u) {
        // Fill remaining 56 book slots (`8..63`) and overflow by 10 (`64..73` -> 10 capacity rejections);
        // arm short 20..27-tick TTLs on slots `8..31` (24 orders) so advancing ticks at `msg_idx == 74`
        // expires >= 20 orders and frees book slots for the remaining ~1,126 messages.
        bool is_bid = ((msg_idx & 1u) == 0u);
        uint32_t px = is_bid ? (9950u + (msg_idx & 31u)) : (10020u + (msg_idx & 31u));
        uint64_t ttl = (msg_idx < 32u) ? (20ULL + (uint64_t)(msg_idx & 7u)) : 0ULL;
        uint32_t qty = 20u + (uint32_t)(r & 31ULL);
        wf = is_bid
            ? hft_frame_bid(10000ULL + (uint64_t)msg_idx, px, qty, ttl, seq)
            : hft_frame_ask(10000ULL + (uint64_t)msg_idx, px, qty, ttl, seq);
        *out_tick_delta = 0ULL;
        return hft_oo_encode_wire_frame(&wf, out_pkt);
    }

    *out_tick_delta = (msg_idx == 74u) ? 35ULL : (((msg_idx & 7u) == 0u) ? 4ULL : 1ULL);

    // 1. Duplicate active order IDs on permanent anchor orders `10000..10007`
    if ((msg_idx % 23u) == 0u) {
        uint64_t dup_id = 10000ULL + (r & 7ULL);
        wf = hft_frame_bid(dup_id, 9992u, 25u, 0ULL, seq);
        return hft_oo_encode_wire_frame(&wf, out_pkt);
    }
    // 2. Unknown order cancels
    if ((msg_idx % 17u) == 1u) {
        wf = hft_frame_cancel(900000ULL + (uint64_t)msg_idx, seq);
        return hft_oo_encode_wire_frame(&wf, out_pkt);
    }
    // 3. Unknown order modifies
    if ((msg_idx % 29u) == 2u) {
        wf = hft_frame_modify(800000ULL + (uint64_t)msg_idx, 10004u, 30u, seq);
        return hft_oo_encode_wire_frame(&wf, out_pkt);
    }
    // 4. Unknown order trades
    if ((msg_idx % 31u) == 3u) {
        wf = hft_frame_trade(700000ULL + (uint64_t)msg_idx, 10004u, 10u, seq);
        return hft_oo_encode_wire_frame(&wf, out_pkt);
    }

    // 5. Normal mixed market-data traffic across revolving slots + anchor trades/modifies
    uint32_t op = (uint32_t)(r % 5ULL);
    uint64_t rev_slot = 20000ULL + (uint64_t)((msg_idx / 5u) % 24u);
    if (op == 0u) {
        bool is_bid = ((r >> 8u) & 1ULL) == 0ULL;
        uint32_t px = is_bid ? (9980u + (uint32_t)(r & 15ULL)) : (10012u + (uint32_t)(r & 15ULL));
        uint64_t ttl = (((r >> 12u) & 3ULL) == 0ULL) ? 18ULL : 0ULL;
        wf = is_bid
            ? hft_frame_bid(rev_slot, px, 15u + (uint32_t)((r >> 16u) & 31ULL), ttl, seq)
            : hft_frame_ask(rev_slot, px, 15u + (uint32_t)((r >> 16u) & 31ULL), ttl, seq);
    } else if (op == 1u) {
        uint64_t anchor = 10000ULL + ((r >> 8u) & 7ULL);
        uint32_t px = (anchor < 10004ULL) ? (9990u + (uint32_t)((anchor - 10000ULL) * 2ULL))
                                          : (10010u + (uint32_t)((anchor - 10004ULL) * 2ULL));
        wf = hft_frame_modify(anchor, px, 4500u + (uint32_t)(r & 255ULL), seq);
    } else if (op == 2u) {
        uint64_t anchor = 10000ULL + ((r >> 10u) & 7ULL);
        uint32_t px = (anchor < 10004ULL) ? (9990u + (uint32_t)((anchor - 10000ULL) * 2ULL))
                                          : (10010u + (uint32_t)((anchor - 10004ULL) * 2ULL));
        wf = hft_frame_trade(anchor, px, 1u + (uint32_t)(r & 3ULL), seq);
    } else if (op == 3u) {
        // Cancel one of the initial non-anchor slots (`10032..10055`) or revolving slot
        uint64_t cid = (msg_idx < 220u)
            ? (10032ULL + (uint64_t)((msg_idx - 72u) % 24u))
            : rev_slot;
        wf = hft_frame_cancel(cid, seq);
    } else {
        wf = hft_frame_modify(rev_slot, 10001u, 12u + (uint32_t)(r & 15ULL), seq);
    }
    return hft_oo_encode_wire_frame(&wf, out_pkt);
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
