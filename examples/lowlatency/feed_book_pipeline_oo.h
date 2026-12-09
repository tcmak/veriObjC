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
