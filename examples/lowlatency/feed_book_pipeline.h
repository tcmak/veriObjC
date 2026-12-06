#pragma once
// ---------------------------------------------------------------------------
// feed_book_pipeline.h — Block 7b Reference HFT Feed-Handler & Order Book
// Provenance: OS-seam low-latency feed-handler architecture + Task 5.2
//   `order_book_snapshot` + Savine (Wiley 2019) Ch. 10/13 mark/checkpoint
//   discipline. 100% VeriObjC-native over shipped 7a + 7e headers; zero
//   compiler edits, zero external dependencies, zero dynamic allocations.
// ---------------------------------------------------------------------------

#include "veriobjc_runtime.h"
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
extern "C" {
#endif

#ifdef __cplusplus
#define HFT_STATIC_ASSERT(cond, msg) static_assert((cond), msg)
#else
#define HFT_STATIC_ASSERT(cond, msg) _Static_assert((cond), msg)
#endif

// --- Constants & Wire Tags -------------------------------------------------

#define HFT_BOOK_SNAPSHOT_V1_TAG  0x4842u  /* "HB" — HFT Book Persisted State */
#define HFT_SNAPSHOT_MAX_ORDERS   8u
#define HFT_TIMER_NONE            0xFFFFFFFFu

#define HFT_MSG_ADD_BID           1u
#define HFT_MSG_ADD_ASK           2u
#define HFT_MSG_MODIFY_QTY        3u
#define HFT_MSG_CANCEL            4u
#define HFT_MSG_TRADE             5u

#define HFT_SIDE_BID              1u
#define HFT_SIDE_ASK              2u

// Journal source IDs (distinguishing event streams inside HftTrafficJournal)
#define HFT_JSRC_WIRE_RX          1u
#define HFT_JSRC_TIMER_EXPIRE     2u
#define HFT_JSRC_BATCH_ACK        3u
#define HFT_JSRC_TOB_DMA_TX       4u
#define HFT_JSRC_CHECKPOINT       5u

// --- Padding-Free Wire, Book & Persisted State Structs ---------------------

struct __attribute__((annotate("objc_flat"))) hft_wire_frame {
    uint64_t order_id;
    uint64_t ttl_ticks;
    uint32_t price_ticks;
    uint32_t qty_lots;
    uint16_t msg_kind;
    uint16_t instrument_id;
    uint32_t wire_seq;
};
HFT_STATIC_ASSERT(sizeof(struct hft_wire_frame) == 32u,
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

struct __attribute__((annotate("objc_flat"))) hft_ev_add_payload {
    uint64_t order_id;
    uint64_t ttl_ticks;
    uint32_t price_ticks;
    uint32_t qty_lots;
};

struct __attribute__((annotate("objc_flat"))) hft_ev_mod_payload {
    uint64_t order_id;
    uint32_t price_ticks;
    uint32_t qty_lots;
};

struct __attribute__((annotate("objc_flat"))) hft_ev_cancel_payload {
    uint64_t order_id;
};

vvariant_def(HftDecodedEvent, hft_event_tag_t, {
    struct hft_ev_add_payload    add;
    struct hft_ev_mod_payload    mod;
    struct hft_ev_cancel_payload cancel;
});

vresult_def(HftDecodeResult, HftDecodedEvent, uint32_t);

struct __attribute__((annotate("objc_flat"))) hft_book_order {
    uint64_t order_id;
    uint32_t price_ticks;
    uint32_t qty_lots;
    uint16_t side;
    uint16_t active;
    uint32_t timer_slot;
    uint64_t _pad;
};
HFT_STATIC_ASSERT(sizeof(struct hft_book_order) == 32u,
                  "hft_book_order must be 32 bytes with zero implicit padding");

struct __attribute__((annotate("objc_flat"))) hft_tob_tick {
    uint64_t emit_ticks;
    uint32_t best_bid_ticks;
    uint32_t best_ask_ticks;
    uint32_t best_bid_lots;
    uint32_t best_ask_lots;
};
HFT_STATIC_ASSERT(sizeof(struct hft_tob_tick) == 24u,
                  "hft_tob_tick must be 24 bytes (<= 32B journal payload cap)");

struct __attribute__((annotate("objc_flat"))) hft_audit_req {
    uint64_t order_id;
    uint32_t price_ticks;
    uint32_t fill_lots;
};
HFT_STATIC_ASSERT(sizeof(struct hft_audit_req) == 16u,
                  "hft_audit_req must have zero implicit padding");

struct __attribute__((annotate("objc_flat"))) hft_audit_ack {
    uint64_t order_id;
    uint32_t status_ok;
    uint32_t fill_lots;
};
HFT_STATIC_ASSERT(sizeof(struct hft_audit_ack) == 16u,
                  "hft_audit_ack must have zero implicit padding");

struct __attribute__((annotate("objc_flat"))) hft_timer_expire_jrec {
    uint64_t order_id;
};
HFT_STATIC_ASSERT(sizeof(struct hft_timer_expire_jrec) == 8u,
                  "hft_timer_expire_jrec must be 8 bytes");

struct __attribute__((annotate("objc_flat"))) hft_batch_ack_jrec {
    uint32_t ack_count;
    uint32_t _pad;
};
HFT_STATIC_ASSERT(sizeof(struct hft_batch_ack_jrec) == 8u,
                  "hft_batch_ack_jrec must be 8 bytes");

struct __attribute__((annotate("objc_flat"))) hft_book_snapshot_v1 {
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
HFT_STATIC_ASSERT(sizeof(struct hft_book_snapshot_v1) == 40u,
                  "hft_book_snapshot_v1 must be 40 bytes with zero implicit padding");

struct __attribute__((annotate("objc_flat"))) hft_compact_order_v1 {
    uint32_t order_id_lo;
    uint32_t price_ticks;
    uint32_t qty_lots;
    uint16_t side;
    uint16_t active;
};
HFT_STATIC_ASSERT(sizeof(struct hft_compact_order_v1) == 16u,
                  "hft_compact_order_v1 must be 16 bytes with zero implicit padding");

struct __attribute__((annotate("objc_flat"))) hft_persisted_state_v1 {
    struct hft_book_snapshot_v1 summary;
    struct hft_compact_order_v1 slots[HFT_SNAPSHOT_MAX_ORDERS];
};
HFT_STATIC_ASSERT(sizeof(struct hft_persisted_state_v1) == 168u,
                  "hft_persisted_state_v1 must be 168 bytes (192B with VOBJ v1 header)");

// --- Kit Container Specializations (7a + 7e) -------------------------------

vblocklist_def(HftOrderBlocklist, struct hft_book_order, 8, 8);
vdma_ring_def(HftInboundDmaRing, 32, 16);
vdma_ring_def(HftOutboundDmaRing, 32, 16);
vtimer_wheel_def(HftQuoteTimerWheel, 6, 2, 64);
vjournal_def(HftTrafficJournal, 128);
vbatch_exchange_def(HftAuditBatchEx, struct hft_audit_req, struct hft_audit_ack, 16);
vrunloop_def(HftRunloop, 4, 16);

// --- Deterministic Virtual Clock Helper ------------------------------------

static inline vticks hft_vclock_read_cb_(void *ctx) {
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

__attribute__((annotate("objc_pure"), annotate("objc_nolatency")))
static inline HftDecodeResult hft_decode_wire_frame(const struct hft_wire_frame *f) {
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

// --- Pipeline Context ------------------------------------------------------

struct hft_pipeline_ctx {
    // Boot-time calibrated & capability-sealed resources (7a.1 + 7a.2)
    uint64_t                  vclock_ticks;
    struct sys0_virtual_clock *vclock;
    struct sys0_clock_cal     clock_cal;
    vcore_set                 core_cap;
    varena_cap                arena_cap;
    vmap_cap                  map_cap;
    struct veriobjc_stack     steady_arena;

    // Steady-path state & kit primitives (7a.3-7a.5 + 7e.1, 7e.3, 7e.4)
    HftOrderBlocklist         orders;
    HftInboundDmaRing         rx_ring;
    HftOutboundDmaRing        tx_ring;
    HftQuoteTimerWheel        timers;
    HftTrafficJournal         journal;
    HftAuditBatchEx           audit_batch;
    HftRunloop                runloop;

    uint64_t                  last_event_tick;
    uint64_t                  traded_notional;
    uint64_t                  cold_persisted_lots;
    uint16_t                  expired_count;
    uint16_t                  acked_batches;
    uint32_t                  timer_to_order_idx[64];
};

// --- Steady-Path Top-of-Book & Snapshot Computation ------------------------

__attribute__((annotate("objc_nolatency")))
static inline void hft_pipeline_compute_snapshot(
    const struct hft_pipeline_ctx *pipe,
    struct hft_book_snapshot_v1 *out_snap
) {
    if (!pipe || !out_snap) {
        return;
    }
    __builtin_memset(out_snap, 0, sizeof(*out_snap));
    out_snap->last_tick       = pipe->last_event_tick;
    out_snap->traded_notional = pipe->traded_notional;
    out_snap->expired_count   = pipe->expired_count;
    out_snap->acked_batches   = pipe->acked_batches;

    uint32_t best_bid = 0u;
    uint32_t best_bid_qty = 0u;
    uint32_t best_ask = 0u;
    uint32_t best_ask_qty = 0u;
    uint32_t active_n = 0u;

    uint32_t total = vblocklist_len(&pipe->orders);
    for (uint32_t i = 0u; i < total; ++i) {
        const struct hft_book_order *ord =
            (const struct hft_book_order *)vblocklist_at(&pipe->orders, i);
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

__attribute__((annotate("objc_nolatency")))
static inline void hft_pipeline_build_persisted_state_(
    const struct hft_pipeline_ctx *pipe,
    struct hft_persisted_state_v1 *out_state
) {
    __builtin_memset(out_state, 0, sizeof(*out_state));
    hft_pipeline_compute_snapshot(pipe, &out_state->summary);

    uint32_t total = vblocklist_len(&pipe->orders);
    uint32_t limit = (total < HFT_SNAPSHOT_MAX_ORDERS) ? total : HFT_SNAPSHOT_MAX_ORDERS;
    for (uint32_t i = 0u; i < limit; ++i) {
        const struct hft_book_order *ord =
            (const struct hft_book_order *)vblocklist_at(&pipe->orders, i);
        if (ord) {
            out_state->slots[i].order_id_lo = (uint32_t)ord->order_id;
            out_state->slots[i].price_ticks = ord->price_ticks;
            out_state->slots[i].qty_lots    = ord->qty_lots;
            out_state->slots[i].side        = ord->side;
            out_state->slots[i].active      = ord->active;
        }
    }
}

__attribute__((annotate("objc_nolatency")))
static inline struct hft_book_order *hft_find_active_order_(
    struct hft_pipeline_ctx *pipe,
    uint64_t order_id
) {
    uint32_t total = vblocklist_len(&pipe->orders);
    for (uint32_t i = 0u; i < total; ++i) {
        struct hft_book_order *ord = (struct hft_book_order *)vblocklist_at(&pipe->orders, i);
        if (ord && ord->active != 0u && ord->order_id == order_id) {
            return ord;
        }
    }
    return (struct hft_book_order *)NULL;
}

// --- Three Registered `@nolatency` Runloop Pollables -----------------------

// Pollable 0: Expire due quote TTLs on the hierarchical timing wheel
__attribute__((annotate("objc_nolatency")))
static inline uint32_t hft_poll_quote_timers(void *ctx, vticks now, uint32_t budget) {
    struct hft_pipeline_ctx *pipe = (struct hft_pipeline_ctx *)ctx;
    uint32_t expired_ids[16];
    uint32_t cap = (budget <= 16u) ? budget : 16u;
    uint32_t fired = 0u;
    if (vrunloop_poll_timers(&pipe->timers, now, expired_ids, cap, &fired) != VRUNLOOP_OK) {
        return 0u;
    }
    for (uint32_t i = 0u; i < fired; ++i) {
        uint32_t tslot = expired_ids[i];
        if (tslot < 64u) {
            uint32_t oidx = pipe->timer_to_order_idx[tslot];
            struct hft_book_order *ord =
                (struct hft_book_order *)vblocklist_at(&pipe->orders, oidx);
            if (ord && ord->active != 0u) {
                ord->active = 0u;
                ord->timer_slot = HFT_TIMER_NONE;
                pipe->expired_count++;
                pipe->last_event_tick = now.raw;
                struct hft_timer_expire_jrec jrec = { .order_id = ord->order_id };
                (void)vjournal_append_raw(
                    &pipe->journal, now, VJOURNAL_SRC_SPSC,
                    HFT_JSRC_TIMER_EXPIRE, &jrec, sizeof(jrec));
            }
        }
    }
    return fired;
}

// Pollable 1: Drain wire DMA ring, decode ITCH events (`vresult` + `vmatch`),
//             mutate `vblocklist` order book, emit TOB tick, and post cold batch
__attribute__((annotate("objc_nolatency")))
static inline uint32_t hft_poll_market_data_rx(void *ctx, vticks now, uint32_t budget) {
    struct hft_pipeline_ctx *pipe = (struct hft_pipeline_ctx *)ctx;
    struct hft_wire_frame rx_frames[8];
    uint32_t rx_lens[8];
    uint32_t max_rx = (budget <= 8u) ? budget : 8u;
    uint32_t drained = 0u;

    if (vrunloop_drain_dma_ring(
            &pipe->rx_ring, rx_frames, sizeof(struct hft_wire_frame),
            max_rx, rx_lens, &drained) != VRUNLOOP_OK || drained == 0u) {
        return 0u;
    }

    bool book_changed = false;
    for (uint32_t i = 0u; i < drained; ++i) {
        if (rx_lens[i] != sizeof(struct hft_wire_frame)) {
            continue;
        }
        HftDecodeResult dec = hft_decode_wire_frame(&rx_frames[i]);
        if (vresult_is_ok(dec)) {
            HftDecodedEvent ev = vresult_unwrap_checked(dec);

            // Journal validated inbound wire event before mutating book state
            (void)vjournal_append_raw(
                &pipe->journal, now, VJOURNAL_SRC_DMA_RING,
                HFT_JSRC_WIRE_RX, &rx_frames[i], sizeof(struct hft_wire_frame));
            pipe->last_event_tick = now.raw;
            book_changed = true;

            vmatch(ev) {
                case HFT_EV_ADD_BID:
                case HFT_EV_ADD_ASK: {
                    uint16_t side = (ev.tag == HFT_EV_ADD_BID) ? HFT_SIDE_BID : HFT_SIDE_ASK;
                    uint32_t new_idx = vblocklist_len(&pipe->orders);
                    uint32_t tslot = HFT_TIMER_NONE;
                    if (ev.payload.add.ttl_ticks > 0ULL && new_idx < 64u) {
                        vdeadline dl = vdeadline_after(now, (vticks){ .raw = ev.payload.add.ttl_ticks });
                        if (vtimer_wheel_schedule(&pipe->timers, new_idx, dl) == VTIMER_OK) {
                            tslot = new_idx;
                            pipe->timer_to_order_idx[new_idx] = new_idx;
                        }
                    }
                    struct hft_book_order *slot = vblocklist_push_slot(&pipe->orders);
                    if (slot) {
                        slot->order_id    = ev.payload.add.order_id;
                        slot->price_ticks = ev.payload.add.price_ticks;
                        slot->qty_lots    = ev.payload.add.qty_lots;
                        slot->side        = side;
                        slot->active      = 1u;
                        slot->timer_slot  = tslot;
                        slot->_pad        = 0ULL;
                    }
                    break;
                }
                case HFT_EV_MODIFY_QTY: {
                    struct hft_book_order *ord = hft_find_active_order_(pipe, ev.payload.mod.order_id);
                    if (ord) {
                        ord->qty_lots = ev.payload.mod.qty_lots;
                        if (ev.payload.mod.price_ticks != 0u) {
                            ord->price_ticks = ev.payload.mod.price_ticks;
                        }
                    }
                    break;
                }
                case HFT_EV_CANCEL: {
                    struct hft_book_order *ord = hft_find_active_order_(pipe, ev.payload.cancel.order_id);
                    if (ord) {
                        if (ord->timer_slot != HFT_TIMER_NONE) {
                            (void)vtimer_wheel_cancel(&pipe->timers, ord->timer_slot);
                            ord->timer_slot = HFT_TIMER_NONE;
                        }
                        ord->active = 0u;
                    }
                    break;
                }
                case HFT_EV_TRADE: {
                    struct hft_book_order *ord = hft_find_active_order_(pipe, ev.payload.mod.order_id);
                    if (ord) {
                        uint32_t fill = (ev.payload.mod.qty_lots < ord->qty_lots)
                                            ? ev.payload.mod.qty_lots
                                            : ord->qty_lots;
                        ord->qty_lots -= fill;
                        if (ord->qty_lots == 0u) {
                            if (ord->timer_slot != HFT_TIMER_NONE) {
                                (void)vtimer_wheel_cancel(&pipe->timers, ord->timer_slot);
                                ord->timer_slot = HFT_TIMER_NONE;
                            }
                            ord->active = 0u;
                        }
                        pipe->traded_notional += (uint64_t)ev.payload.mod.price_ticks * (uint64_t)fill;
                        struct hft_audit_req req = {
                            .order_id    = ord->order_id,
                            .price_ticks = ev.payload.mod.price_ticks,
                            .fill_lots   = fill
                        };
                        (void)vbatch_submit_steady(&pipe->audit_batch, req);
                    }
                    break;
                }
            }
        }
    }

    if (book_changed) {
        // Drain one outbound slot if full so steady loopback tests never stall
        if ((pipe->tx_ring.head - pipe->tx_ring.tail) >= pipe->tx_ring.ring_cap) {
            uint8_t discard[32];
            uint32_t dlen = 0u;
            (void)vdma_ring_poll(&pipe->tx_ring, discard, sizeof(discard), &dlen);
        }
        struct hft_book_snapshot_v1 snap;
        hft_pipeline_compute_snapshot(pipe, &snap);
        struct hft_tob_tick tob = {
            .emit_ticks     = now.raw,
            .best_bid_ticks = snap.best_bid_ticks,
            .best_ask_ticks = snap.best_ask_ticks,
            .best_bid_lots  = snap.best_bid_lots,
            .best_ask_lots  = snap.best_ask_lots
        };
        (void)vjournal_submit_dma(
            &pipe->journal, now, HFT_JSRC_TOB_DMA_TX,
            &pipe->tx_ring, &tob, sizeof(tob));
    }

    return drained;
}

// Pollable 2: Collect cold-worker completion acknowledgements (non-blocking)
__attribute__((annotate("objc_nolatency")))
static inline uint32_t hft_poll_batch_acks(void *ctx, vticks now, uint32_t budget) {
    struct hft_pipeline_ctx *pipe = (struct hft_pipeline_ctx *)ctx;
    struct hft_audit_ack acks[8];
    uint32_t cap = (budget <= 8u) ? budget : 8u;
    uint32_t drained = 0u;
    if (vbatch_poll_completions_steady(&pipe->audit_batch, acks, cap, &drained) != VBATCH_OK) {
        return 0u;
    }
    if (drained > 0u) {
        pipe->acked_batches = (uint16_t)(pipe->acked_batches + (uint16_t)drained);
        pipe->last_event_tick = now.raw;
        struct hft_batch_ack_jrec jrec = { .ack_count = drained, ._pad = 0u };
        (void)vjournal_append_raw(
            &pipe->journal, now, VJOURNAL_SRC_SPSC,
            HFT_JSRC_BATCH_ACK, &jrec, sizeof(jrec));
    }
    return drained;
}

// --- Boot, Steady Step, Checkpoint & Cold Drain Entry Points ---------------

__attribute__((annotate("objc_cold"), annotate("objc_effect_io")))
static inline bool hft_pipeline_boot_init(
    struct hft_pipeline_ctx *pipe,
    struct sys0_virtual_clock *vclock,
    void *arena_backing,
    size_t arena_bytes,
    uint64_t initial_ticks
) {
    if (!pipe || !vclock || !arena_backing || arena_bytes < 4096u) {
        return false;
    }
    __builtin_memset(pipe, 0, sizeof(*pipe));
    pipe->vclock_ticks    = initial_ticks;
    pipe->last_event_tick = initial_ticks;
    vclock->read_fn       = hft_vclock_read_cb_;
    vclock->ctx           = &pipe->vclock_ticks;
    pipe->vclock          = vclock;

    vticks start_vt = { .raw = initial_ticks };
    if (!sys0_clock_cal_init(&pipe->clock_cal, 1000000000ULL, start_vt)) {
        return false;
    }

    pipe->core_cap  = sys0_boot_reserve_cores(0x3ULL, 0u);
    pipe->arena_cap = sys0_boot_reserve_arena(arena_backing, arena_bytes, SYS0_ARENA_FLAG_PINNED);
    pipe->map_cap   = sys0_boot_map_from_arena(
        pipe->arena_cap, SYS0_MAP_FLAG_READ | SYS0_MAP_FLAG_WRITE | SYS0_MAP_FLAG_PINNED);

    if (!sys0_core_set_is_valid(pipe->core_cap) ||
        !sys0_map_cap_is_valid(pipe->map_cap) ||
        !sys0_arena_cap_bind_stack(pipe->arena_cap, &pipe->steady_arena)) {
        return false;
    }

    if (vblocklist_init(&pipe->orders, &pipe->steady_arena) != VBLOCKLIST_OK) {
        return false;
    }
    vdma_ring_init(&pipe->rx_ring);
    vdma_ring_init(&pipe->tx_ring);
    vtimer_wheel_init(&pipe->timers, start_vt);
    vjournal_init(&pipe->journal, start_vt);
    if (vbatch_exchange_init(&pipe->audit_batch) != VBATCH_OK) {
        return false;
    }
    vrunloop_init(&pipe->runloop, start_vt);

    for (uint32_t i = 0u; i < 64u; ++i) {
        pipe->timer_to_order_idx[i] = HFT_TIMER_NONE;
    }

    if (vrunloop_register(&pipe->runloop, hft_poll_quote_timers, pipe, 16u, NULL) != VRUNLOOP_OK ||
        vrunloop_register(&pipe->runloop, hft_poll_market_data_rx, pipe, 8u, NULL) != VRUNLOOP_OK ||
        vrunloop_register(&pipe->runloop, hft_poll_batch_acks, pipe, 8u, NULL) != VRUNLOOP_OK) {
        return false;
    }
    return true;
}

__attribute__((annotate("objc_nolatency")))
static inline bool hft_pipeline_enqueue_wire(
    struct hft_pipeline_ctx *pipe,
    struct hft_wire_frame frame
) {
    if (!pipe) {
        return false;
    }
    return vdma_ring_submit(&pipe->rx_ring, &frame, sizeof(frame));
}

__attribute__((annotate("objc_nolatency")))
static inline bool hft_pipeline_step_steady(struct hft_pipeline_ctx *pipe) {
    if (!pipe || !pipe->vclock) {
        return false;
    }
    vticks now = sys0_virtual_clock_read(pipe->vclock);
    struct vrunloop_step_result trace;
    return vrunloop_step(&pipe->runloop, now, &trace) == VRUNLOOP_OK;
}

__attribute__((annotate("objc_nolatency")))
static inline size_t hft_pipeline_serialize_state_vobj(
    const struct hft_pipeline_ctx *pipe,
    void *out_buf,
    size_t out_cap
) {
    if (!pipe || !out_buf) {
        return 0u;
    }
    struct hft_persisted_state_v1 st;
    hft_pipeline_build_persisted_state_(pipe, &st);
    return veriobjc_to_bytes(
        &st, (uint32_t)sizeof(st), 1u, HFT_BOOK_SNAPSHOT_V1_TAG, out_buf, out_cap);
}

__attribute__((annotate("objc_nolatency")))
static inline bool hft_pipeline_mark_checkpoint_steady(
    struct hft_pipeline_ctx *pipe,
    void *out_state_vobj,
    size_t out_cap,
    size_t *out_written,
    uint64_t *out_checkpoint_seq
) {
    if (!pipe || !pipe->vclock || !out_state_vobj) {
        return false;
    }
    vticks now = sys0_virtual_clock_read(pipe->vclock);
    struct hft_persisted_state_v1 st;
    hft_pipeline_build_persisted_state_(pipe, &st);

    struct veriobjc_journal_checkpoint_v1 desc;
    if (vjournal_mark_checkpoint(
            &pipe->journal, now, HFT_JSRC_CHECKPOINT,
            &st, sizeof(st), 1u, HFT_BOOK_SNAPSHOT_V1_TAG,
            out_state_vobj, out_cap, out_written, &desc) != VJOURNAL_OK) {
        return false;
    }
    if (out_checkpoint_seq) {
        *out_checkpoint_seq = desc.journal_seq;
    }
    return true;
}

__attribute__((annotate("objc_nolatency")))
static inline size_t hft_pipeline_export_journal_vobj(
    const struct hft_pipeline_ctx *pipe,
    void *out_buf,
    size_t out_cap
) {
    if (!pipe || !out_buf) {
        return 0u;
    }
    size_t written = 0u;
    if (vjournal_to_bytes(&pipe->journal, out_buf, out_cap, &written) != VJOURNAL_OK) {
        return 0u;
    }
    return written;
}

static inline bool hft_cold_audit_handler_(const void *req_raw, void *resp_raw, void *ctx) {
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

__attribute__((annotate("objc_cold"), annotate("objc_effect_io"), annotate("objc_effect_blocking")))
static inline bool hft_pipeline_cold_drain_once(
    struct hft_pipeline_ctx *pipe,
    uint32_t *out_drained
) {
    if (!pipe) {
        return false;
    }
    return vbatch_cold_drain_batch(
               &pipe->audit_batch, 16u, hft_cold_audit_handler_,
               &pipe->cold_persisted_lots, NULL, NULL, out_drained) == VBATCH_OK;
}

// --- Deterministic Offline Replay State Machine (7a.5 + 7e.3) --------------
// Operates directly on `struct hft_persisted_state_v1` so both
// `rt_journal_replay_and_verify_vobj` and `rt_journal_replay_from_checkpoint_vobj`
// verify its in-memory payload bytes directly against VOBJ v1 frames.

static inline void hft_replay_recompute_summary_(struct hft_persisted_state_v1 *st) {
    uint32_t best_bid = 0u;
    uint32_t best_bid_qty = 0u;
    uint32_t best_ask = 0u;
    uint32_t best_ask_qty = 0u;
    uint32_t active_n = 0u;

    for (uint32_t i = 0u; i < HFT_SNAPSHOT_MAX_ORDERS; ++i) {
        const struct hft_compact_order_v1 *ord = &st->slots[i];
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

    st->summary.best_bid_ticks     = best_bid;
    st->summary.best_bid_lots      = best_bid_qty;
    st->summary.best_ask_ticks     = best_ask;
    st->summary.best_ask_lots      = best_ask_qty;
    st->summary.active_order_count = active_n;
}

static inline void hft_replay_state_init(struct hft_persisted_state_v1 *st, uint64_t initial_ticks) {
    if (!st) {
        return;
    }
    __builtin_memset(st, 0, sizeof(*st));
    st->summary.last_tick = initial_ticks;
}

static inline struct hft_compact_order_v1 *hft_replay_find_active_(
    struct hft_persisted_state_v1 *st,
    uint32_t order_id_lo
) {
    for (uint32_t i = 0u; i < HFT_SNAPSHOT_MAX_ORDERS; ++i) {
        if (st->slots[i].active != 0u && st->slots[i].order_id_lo == order_id_lo) {
            return &st->slots[i];
        }
    }
    return (struct hft_compact_order_v1 *)NULL;
}

static inline bool hft_replay_apply_journal_record(
    const struct veriobjc_journal_record_v1 *rec,
    void *ctx
) {
    struct hft_persisted_state_v1 *st = (struct hft_persisted_state_v1 *)ctx;
    if (!st || !rec) {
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
        struct hft_compact_order_v1 *ord = hft_replay_find_active_(st, (uint32_t)jrec.order_id);
        if (ord) {
            ord->active = 0u;
            st->summary.expired_count++;
            st->summary.last_tick = rec->tick_raw;
            hft_replay_recompute_summary_(st);
        }
        return true;
    }
    if (rec->source_id == HFT_JSRC_BATCH_ACK) {
        if (rec->payload_len != sizeof(struct hft_batch_ack_jrec)) {
            return false;
        }
        struct hft_batch_ack_jrec jrec;
        __builtin_memcpy(&jrec, rec->payload, sizeof(jrec));
        st->summary.acked_batches =
            (uint16_t)(st->summary.acked_batches + (uint16_t)jrec.ack_count);
        st->summary.last_tick = rec->tick_raw;
        return true;
    }
    if (rec->source_id == HFT_JSRC_WIRE_RX) {
        if (rec->payload_len != sizeof(struct hft_wire_frame)) {
            return false;
        }
        struct hft_wire_frame wf;
        __builtin_memcpy(&wf, rec->payload, sizeof(wf));
        HftDecodeResult dec = hft_decode_wire_frame(&wf);
        if (!vresult_is_ok(dec)) {
            return false;
        } else {
            HftDecodedEvent ev = vresult_unwrap_checked(dec);
            st->summary.last_tick = rec->tick_raw;

            vmatch(ev) {
                case HFT_EV_ADD_BID:
                case HFT_EV_ADD_ASK: {
                    uint32_t free_idx = HFT_SNAPSHOT_MAX_ORDERS;
                    for (uint32_t i = 0u; i < HFT_SNAPSHOT_MAX_ORDERS; ++i) {
                        if (st->slots[i].order_id_lo == 0u) {
                            free_idx = i;
                            break;
                        }
                    }
                    if (free_idx >= HFT_SNAPSHOT_MAX_ORDERS) {
                        return false;
                    }
                    struct hft_compact_order_v1 *slot = &st->slots[free_idx];
                    slot->order_id_lo = (uint32_t)ev.payload.add.order_id;
                    slot->price_ticks = ev.payload.add.price_ticks;
                    slot->qty_lots    = ev.payload.add.qty_lots;
                    slot->side = (ev.tag == HFT_EV_ADD_BID) ? HFT_SIDE_BID : HFT_SIDE_ASK;
                    slot->active      = 1u;
                    break;
                }
                case HFT_EV_MODIFY_QTY: {
                    struct hft_compact_order_v1 *ord =
                        hft_replay_find_active_(st, (uint32_t)ev.payload.mod.order_id);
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
                        hft_replay_find_active_(st, (uint32_t)ev.payload.cancel.order_id);
                    if (ord) {
                        ord->active = 0u;
                    }
                    break;
                }
                case HFT_EV_TRADE: {
                    struct hft_compact_order_v1 *ord =
                        hft_replay_find_active_(st, (uint32_t)ev.payload.mod.order_id);
                    if (ord) {
                        uint32_t fill = (ev.payload.mod.qty_lots < ord->qty_lots)
                                            ? ev.payload.mod.qty_lots
                                            : ord->qty_lots;
                        ord->qty_lots -= fill;
                        if (ord->qty_lots == 0u) {
                            ord->active = 0u;
                        }
                        st->summary.traded_notional +=
                            (uint64_t)ev.payload.mod.price_ticks * (uint64_t)fill;
                    }
                    break;
                }
            }
            hft_replay_recompute_summary_(st);
            return true;
        }
    }
    return false;
}

#ifdef __cplusplus
}
#endif
