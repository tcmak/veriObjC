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
// Canonical Three-Source Journal-First & Pre-Batch Back-Pressure Invariants:
//   Every steady event source (`HftQuoteTimerPollable`, `HftMarketDataRxPollable`,
//   and `HftBatchAckPollable`) enforces pre-batch back-pressure and journal-first:
//     1. Pre-check downstream room BEFORE consuming input (`hasRoomForRecords:`
//        and, in RX, `hasRoomForRequests:` for worst-case 1 fill/frame). A full
//        journal or full audit channel before the batch returns `JOURNAL_FULL`
//        or `AUDIT_FULL` with zero frames/acks consumed so the next step retries;
//        either failure mid-batch is an invariant error.
//     2. Append the journal record(s) (`recordTimerExpiry:at:`, `recordWireFrame:at:`,
//        `recordBatchAcks:at:`).
//     3. Mutate live state (`expireOrderId:`, `applyDecodedEvent:at:`,
//        `pollSteadyCompletions:maxItems:outDrained:`).
//   Wire-reachable domain rejections (`CAPACITY_FULL`, `TIMER_REFUSED`,
//   `NOT_FOUND` on modify/cancel/trade) return `ok` with `HFT_APPLY_REJECTED`
//   and increment per-reason counters persisted in `hft_oo_persisted_state`;
//   non-wire-reachable failures (`INVALID_ARG`, `ARENA_EXHAUST`, inactive
//   `TIMER_EXPIRE`) return `Result.err` and halt both live polling and replay.
//
// Precondition & Replay-Restore Contracts (Step 7):
//   - All public methods validate pointer arguments and collaborator wiring
//     fail-closed (uniform NULL guards across all classes until `LG-013` adds a
//     compile-time `@wired` object invariant).
//   - `-[HftOrderBook computeSnapshot:]` and `-[HftOrderBook buildPersistedState:]`
//     populate book-owned fields only; `HftFeedPipeline` and `HftReplayer` stamp
//     ledger-owned `last_tick` and `acked_batches`.
//   - `-[HftMarketDataRxPollable emitTopOfBookAt:]` owns the `tx_ring` drop-oldest
//     policy (`droppedTobTickCount`) and emits `TOB_DMA_TX` only when
//     `applyDecodedEvent:at:` reports `book_changed != 0`.
//   - `-[HftOrderBook restoreFromPersistedState:atTick:]` is **offline replay-only**:
//     restored orders intentionally keep `timer_slot = HFT_TIMER_NONE` disarmed
//     because checkpoint replay consumes recorded `HFT_JSRC_TIMER_EXPIRE` entries.
// ---------------------------------------------------------------------------

#include "hft_oo_types.h"
#include "HftOrderBook.h"
#include "HftLedger.h"
#include "HftAuditChannel.h"
#include "HftPollable.h"
#include "HftQuoteTimerPollable.h"
#include "HftMarketDataRxPollable.h"
#include "HftBatchAckPollable.h"
#include "HftPollableRunloop.h"
#include "HftFeedPipeline.h"
#include "HftReplayer.h"

// Shared deterministic 1,200-message byte-framed `v1.5` feed session (`Task 7f.8`).
// Drives `HftFeedPipeline` exclusively through variable-length little-endian wire
// packets (`16B` CANCEL, `24B` MODIFY/TRADE, `32B` ADD), marks a mid-run checkpoint
// after 600 messages (`msg_idx == 599`), drains cold audit batches periodically,
// and exports the `VOBJ v1` checkpoint, final state, and `Journal v1` tapes.
veriObjC(cold, effect_io, effect_blocking)
static inline bool hft_oo_run_seeded_v15_feed(
    HftFeedPipeline *pipeline,
    VVirtualClock *vclk,
    uint8_t *out_ckpt,
    size_t ckpt_cap,
    size_t *out_ckpt_len,
    uint64_t *out_ckpt_seq,
    struct hft_book_snapshot_v1 *out_ckpt_snap,
    uint8_t *out_final,
    size_t final_cap,
    size_t *out_final_len,
    uint8_t *out_jnl,
    size_t jnl_cap,
    size_t *out_jnl_len
) {
    if (!pipeline || !vclk || !out_ckpt || !out_ckpt_len || !out_ckpt_seq ||
        !out_final || !out_final_len || !out_jnl || !out_jnl_len) {
        return false;
    }
    for (uint32_t msg_idx = 0u; msg_idx < HFT_OO_SEEDED_FEED_MSG_COUNT; ++msg_idx) {
        struct hft_wire_packet pkt;
        uint64_t tick_delta = 0ULL;
        if (!hft_oo_generate_seeded_wire_packet(
                HFT_OO_SEEDED_FEED_SEED, msg_idx, &pkt, &tick_delta)) {
            return false;
        }
        if (tick_delta > 0ULL) {
            [vclk advanceBy:tick_delta];
        }
        if (!hft_step_ok([pipeline hotStepBytes:pkt.bytes len:pkt.byte_len])) {
            return false;
        }
        if ((msg_idx & 3u) == 3u) {
            uint32_t cold_n = 0u;
            if (![pipeline drainColdAuditOnce:&cold_n]) {
                return false;
            }
        }
        if (msg_idx == (HFT_OO_SEEDED_FEED_MSG_COUNT / 2u) - 1u) {
            uint32_t cold_mid = 0u;
            if (![pipeline drainColdAuditOnce:&cold_mid]) {
                return false;
            }
            if (cold_mid > 0u) {
                [vclk advanceBy:1ULL];
                if (!hft_step_ok([pipeline stepSteady])) {
                    return false;
                }
            }
            if (out_ckpt_snap && ![pipeline computeSnapshot:out_ckpt_snap]) {
                return false;
            }
            if (![pipeline markCheckpointSteady:out_ckpt
                                            cap:ckpt_cap
                                        written:out_ckpt_len
                                            seq:out_ckpt_seq]) {
                return false;
            }
        }
    }

    uint32_t cold_tail = 0u;
    if (![pipeline drainColdAuditOnce:&cold_tail]) {
        return false;
    }
    if (cold_tail > 0u) {
        [vclk advanceBy:1ULL];
        if (!hft_step_ok([pipeline stepSteady])) {
            return false;
        }
    }
    return [pipeline serializeStateVobj:out_final cap:final_cap written:out_final_len] &&
           [pipeline exportJournalVobj:out_jnl cap:jnl_cap written:out_jnl_len];
}
