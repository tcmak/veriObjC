# veriObjC — object-style refactoring plan (7f.4 sweep)

Dec 8, 2026 · @smak · merged from two independent reviews (Fowler-style pass + Fable's pass) of `examples/lowlatency/feed_book_pipeline_oo.h` (1,573 lines) and `pipeline_oo.m`

This is the refactoring task for step 1–2 of **veriObjC — object-style examples plan** (master plan step 7f.4). It merges two reviews. Unless marked otherwise, every finding below was **verified by reading the source**, not inferred; nothing was compiled or run, so each defect still gets its failing test first, per house discipline. Smell and refactoring names follow Fowler, *Refactoring* (2nd edition).

**Headline.** The slice proves its thesis at the seams (typed sealed dispatch, hot-path `void *ctx` eliminated, capacity rule owned by the book), but the draft is half-converted: `HftOrderBook` is a proper object while the replay path is a second, drift-prone implementation in free functions, and the pollables talk to another object's fields through raw pointers. Two fixes clear most of the list: **one order book instead of two**, and **pollables that talk to objects instead of fields**.

**Sequencing rule.** Part A (behaviour defects) lands before Part B (structural refactorings) where they couple; each Part A item is a Red/Green bug fix; each Part B item must keep the golden journal replay bit-exact and the probe green. Tasks 9.1.1/9.1.2 (metamorphic gate) will mechanize that check later; until then the existing goldens are the verifier.

## Part A · Behaviour defects (Red/Green, fix first)

### A1. Capacity is never reclaimed

Cancelled and expired slots keep their blocklist index forever, so the live book fills permanently after 64 adds (`HFT_OO_MAX_ORDERS`), while the replay path counts distinct `order_id_lo` values instead: the two capacity semantics already differ, and a long feed diverges live from journal-derived state.

- [x] Failing test: 65 add/cancel cycles on distinct ids; the 65th live add succeeds (slot reuse) and full + checkpoint replay agree (`SweepA1SlotReclamationAcross65AddCancelCycles`, Red `a2872d5`).
- [x] Fix inside `HftOrderBook` (reclaims lowest inactive `ord->active == 0u` slot, cancelling any stale timer entry before reuse; replay uses `HftOrderBook` directly via `B1`).

### A2. Order ids are truncated to 32 bits in the new format

`buildPersistedState` writes only `order_id_lo`, and the replay matcher compares on the low 32 bits (`(uint32_t)ev.payload.mod.order_id`), although `HftOoOrderBlocklist`'s live book matches on the full 64-bit id. Two active orders whose ids agree modulo 2^32 collide in replay but not live. The truncation is inherited from the V1 frame but the new `HFT_OO_BOOK_SNAPSHOT_TAG` format did not have to inherit it.

- [x] Failing test: two concurrent orders with ids `X + 2^32` and `X + 2*2^32` (`0x10000002A` vs `0x20000002A`); checkpoint + post-checkpoint cancel preserves the full 64-bit IDs identically across live and replay (`SweepA2Full64BitOrderIdsSurviveSnapshotAndCheckpointReplay`, Red `a2872d5`).
- [x] Fix: store full 64-bit `uint64_t order_id` in `struct hft_oo_order_slot` inside `hft_oo_persisted_state`; V1 32-bit `order_id_lo` remains isolated in `feed_book_pipeline_compat_v1.h`.

### A3. Event ordering is inconsistent, and the ADD path can diverge

ADD mutates the book first and journals after (guarded by a capacity pre-check); modify, cancel and trade journal first and mutate after. If the journal append or the trailing TOB submission fails after an ADD mutation, live state holds an order the journal never recorded, and replay diverges. The invariant to enforce and test: **live state is always a deterministic function of the journal**.

- [x] Failing test: (1) capacity-rejected 65th ADD must be journaled so replay re-derives `rejectedAddCount == 1`; and (2) driving a 2-event batch into journal saturation (`stepSteady == false`) still leaves live book state 100% bit-exact with replaying the journal (`SweepA3CanonicalJournalFirstOrderingNeverDivergesOnFailedAppend`, Red `a2872d5`).
- [x] Fix: canonical **journal-input-first** ordering documented and enforced at the `HftLedger` boundary (`hasRoomForRecords:drained + 1u` batch reservation + `recordWireFrame:at:` before `applyDecodedEvent:at:` for every event).

### A4. TTL can be lost silently

If `vtimer_wheel_schedule` refuses, `addOrderId` still reports success and the order never expires.

- [x] Failing test: `ttl_ticks = 100000` overflowing `HftOoQuoteTimerWheel`'s 4096-tick horizon fails `add` (`active_order_count == 0`, `rejectedAddCount == 1`, replay agrees) instead of inserting a timerless order (`SweepA4TimerWheelRefusalFailsAddNeverTimerless`, Red `a2872d5`).
- [x] Fix inside `HftOrderBook -addOrder:side:at:` (`HFT_BOOK_ERR_TIMER_REFUSED` returned before committing slot; replay syncs wheel clock via `-syncReplayClockTo:`).

### A5. The base pollable fails open

A subclass that forgets to override `poll:budget:` inherits the base version, which reports success with zero work: a silently missing poller on a live feed. This violates the house fail-closed default.

- [x] Failing test: an un-overridden subclass polled through a base pointer must produce an error, never success (`UnoverriddenBasePollableFailsClosed` in `TestLowLatencyPipeline.cpp`, Red `f5d6074`).
- [x] Fix: base `poll:budget:` returns `HFT_POLL_ERR_INVALID_STATE`, and the compile-time `veriObjC(abstract)` enforcement ask is logged as **`LG-014`** in `docs/veriobjc-lowlatency-frictions.md`.

### A6. Unknown-order modifies and cancels are invisible

`(void)[self->book modifyOrderId:...]` and the cancel twin discard the bool. Rejected adds get `rejected_wire_adds`; unknown-order modifications get nothing, on the live path or in any counter.

- [x] Failing test: a modify and a cancel for unknown IDs increment `unknownModifyCount` / `unknownCancelCount` and replay agrees bit-exact (`SweepA6UnknownOrderModifyAndCancelTrackedAndReplayMatches`, Red `a2872d5`).
- [x] Fix: `unknown_modify_count` and `unknown_cancel_count` tracked in `HftOrderBook` and persisted in `hft_oo_persisted_state`.

### A7. `tryDirectAddOrderId:` is an unused back door

It mutates the book with no journal record, and nothing in the driver calls it: dead code that also breaks the replay invariant if ever used.

- [x] Failing test: none needed; deleted `tryDirectAddOrderId:side:priceTicks:qtyLots:ttlTicks:` from `HftFeedPipeline` (`HftOoPipelineProbe.m` now drives all pipeline full-book rejections exclusively through the journaled wire path and checks direct `vresult` error return on `HftOrderBook` after replay verification).

## Part B · Structural refactorings (Fowler catalog)

### B1. Move Function: one order book, not two

`hft_oo_replay_apply_to_slots_` and its helpers are 220 lines of free functions re-implementing add, modify, cancel, trade and expire over compact slots; `HftOrderBook` is not involved. The copies have drifted (A1, A2). The "replay test" currently proves two implementations agree on one tape, not that the book replays.

- [x] Give `HftOrderBook` one `applyDecodedEvent:at:` method taking a decoded event (plus `restoreFromPersistedState:atTick:`); replay boots a fresh `HftOrderBook`, feeds it the journal through the existing shim step callback, and compares `buildPersistedState` bytes against the live book.
- [x] Delete the second implementation (`hft_oo_replay_recompute_slots_`, `hft_oo_replay_find_active_slot_`, `hft_oo_replay_apply_to_slots_`). Even V1 golden replay in `feed_book_pipeline_compat_v1.h` now drives `HftOrderBook`.
- [x] Re-run the whole golden suite; noted the stronger replay-evidence meaning for the regenerated gate evidence.

### B2. Extract Class: the pollables are closures over the pipeline's fields

Boot wires each pollable with addresses of the pipeline's own `journal`, timer wheel, rings and counters; the receive pollable alone holds eight such pointers, and `last_event_tick` is written from outside through a raw `uint64_t *`. The `void *ctx` went away and came back as typed pointers: same topology, now partly hidden behind `@private`.

- [x] Extract `@final` `HftLedger` owning `HftOoTrafficJournal`, `last_event_tick`, and `acked_batches`, with methods `recordWireFrame:at:`, `recordTimerExpiry:at:`, `recordBatchAcks:at:`, and `submitTobTick:toRing:at:`.
- [x] All journal-append + tick-update sites collapse into `HftLedger`; A3's ordering invariant gets one home.
- [x] `rx_ring`/`tx_ring` move into `HftMarketDataRxPollable`, `HftOoQuoteTimerWheel` moves into `HftOrderBook` (`B3`), and `HftOoAuditBatchEx` moves into `@final` `HftAuditChannel` (`0` pointers into pipeline fields across all 3 pollables).

### B3. Move Field: the book owns the timer wheel

`timers:` is passed into every add, cancel and trade, and `timer_to_order_idx` is an identity map by construction (`tslot = new_idx` always), pure redundant state.

- [x] `HftOrderBook` owns `HftOoQuoteTimerWheel`; `timer_to_order_idx` is deleted; `pollExpiredAt:outOrderIds:maxExpired:` drives expiry inside `HftOrderBook` for `HftQuoteTimerPollable`.
- [x] Ready for A4 (schedule refusal handling) and A1 (wheel cancel on slot reuse).

### B4. Introduce Parameter Object: the event clump

`(order_id, side, price_ticks, qty_lots, ttl_ticks)` travels as a group and `addOrderId:side:priceTicks:qtyLots:ttlTicks:now:timers:` takes seven arguments, although the decoder already produces `hft_ev_add_payload`.

- [x] Book mutation methods take the flat payload structs (`hft_ev_add_payload`, `hft_ev_mod_payload`, `hft_ev_cancel_payload`); `addOrder:side:at:` drops from 7 arguments to 3.

### B5. Extract Method: the find-order loop

The scan (`vblocklist_len` loop matching `active && order_id`) is copied verbatim into `modifyOrderId`, `cancelOrderId` and `tradeOrderId`. The callback version had `hft_find_active_order_` extracted and used four times; the object version regressed to three inline copies.

- [x] Extracted `-findActiveOrderId:` on `HftOrderBook`, shared by `modifyOrder:`, `cancelOrder:`, `tradeOrder:`, and `expireOrderId:`.

### B6. Replace Constructor with Factory: boot is a 9-parameter wiring diagram

`bootWithClock:…:` takes nine arguments, requires the caller to pre-create six objects, and that setup appears twice in the driver. This shape is partly the LG-011 workaround (owning `@cold` frame allocates, boot binds), so the factory must respect it.

- [x] One cold factory (`hft_oo_create_pipeline` + `hft_oo_wire_pipeline_`) in the driver's stead: allocates the eight `@sealed` objects on the passed arena in the caller's `@cold` frame and returns a ready `HftFeedPipeline *` (or `NULL`). The pipeline's `bootWithClock:…` stays the single wiring point; the 10-site duplication across `pipeline_oo.m` and `HftOoPipelineProbe.m` disappears.
- [x] Record the LG-011 ergonomic cost in the friction-log entry (`docs/veriobjc-lowlatency-frictions.md`), not in prose apologies.

### B7. Split the Compat-V1 scaffolding into its own file

Every state method has a compat-V1 twin (`buildCompatV1PersistedState`, `serializeCompatV1StateVobj`, `markCompatV1CheckpointSteady`, plus the V1 replay init); only the struct type and tag separate the twins. Fair scaffolding for the old goldens, but it is a fifth of the header.

- [x] Moved to `examples/lowlatency/feed_book_pipeline_compat_v1.h` with an explicit header comment stating it exists solely for `fixtures/journal_v1/accept/hft_pipeline_v1*.bin` and naming its deletion condition (`Task 7f.8` / `7f.9` golden regeneration).

### B8. Standardize the error protocol

One class currently mixes `vresult` (add), `bool` (modify/cancel/expire/build…), a `uint32_t` with 0-as-sentinel (trade) and void-with-silent-return (null snapshot out). The runloop collapses every pollable failure, including `HFT_POLL_ERR_JOURNAL_FULL`, into `VRUNLOOP_ERR_INVALID_ARG`, discarding the error the pollable produced.

- [x] Mutations return `vresult` (`HftBookAddResult`, `HftBookOpResult`, `HftBookApplyResult`, `HftLedgerResult`, `HftAuditResult`, `HftPollResult`, `HftStepResult`); queries return values; output-param methods return `bool`. Documented in `examples/README.md`.
- [x] `stepAt:trace:` (and `HftFeedPipeline -stepSteady` / `-hotStep:`) propagates the pollable's error code (`HFT_POLL_ERR_INVALID_STATE` vs `HFT_POLL_ERR_JOURNAL_FULL` vs `HFT_STEP_ERR_CLOCK_REGRESSION`) instead of overwriting it (`SweepB8StandardizedErrorProtocolPropagatesDistinctPollableErrors`).

### B9. Dead code and polish

- [x] Remove `poll_slot_id`: written in all three inits (0, 1, 2), never read.
- [x] Designated initializers for the 7-field wire-frame literals in `pipeline_oo.m` (and `HftOoPipelineProbe.m`).

### B10. Two-phase init and the guards that never sleep

NULL-check prologues open every hot-path method (`poll:` checks eight of its own ivars; `stepSteady` re-checks what boot set). B2 and B6 shrink the surface, but the underlying gap is the language's: there is no way to say "non-null after boot".

- [x] After B2/B6 landed, committed collaborator ivars atomically at the end of `-initWith...` / `-bootWithClock:...`, deleted the redundant multi-ivar per-call guards that construction now rules out, and kept one cheap witness precondition per public entry point.
- [x] Logged **LG-013** *(note: `LG-012` was already assigned in `docs/veriobjc-lowlatency-frictions.md` to `ObjCIvarRefExpr` `self->ivar` escape sinks)* in `docs/veriobjc-lowlatency-frictions.md`: no construction-time non-null/invariant guarantee, so every method defends at runtime; candidate language feature (`veriObjC(wired)` or Phase 8 class invariant) for the 7c/Phase 8 backlog.

## Part C · Decision inputs for step 4 and 7f.5 (not refactorings)

- **C1. A second runloop.** `HftPollableRunloop` shares types and status codes with `<vstd/runloop.h>` but has its own step loop. If sealed pollables win the step 4 decision, the adapter pattern should become a kit macro rather than per-example code.
- **C2. Unannotated callbacks on the hot path.** `hft_oo_vclock_read_cb_` and `hft_oo_cold_audit_handler_` carry no effect annotation, and `stepSteady` (`veriObjC(nolatency)`) reads the clock through the callback pointer: LG-002 is on the flagship's hot path today. When 7f.5's fail-closed indirect-call check lands, it will trip the flagship unless these are annotated first. The 7f.5 task already exists; it now covers the `hft_oo_` names too.
- **C3. Classes in a header.** All seven `@implementation` blocks sit in the `.h`. Consistent with the header-only house style for examples (vstd does the same); fine, but note it if the flagship grows.
- **C4. Language asks surfaced by the slice** (feed the step 4 decision, whether it wins or loses): construction invariants (**LG-013**, B10), and abstract-method enforcement for sealed hierarchies (**LG-014**, A5).

## Metrics for the step 3 comparison table

| Metric | Callback | Object (now) | Object (target after sweep) |
| --- | --- | --- | --- |
| Header lines | 915 | 1,573 | about 1,300 after B1/B2/B7 (replay twin and compat scaffolding leave) |
| Hot-path `void *ctx` erasure | 8+ | 2 (both at Stable kit boundaries) | 2 (unchanged, mandated by Stable APIs) |
| Order-book implementations | 2 (live free functions + replay free functions) | 2 (class + replay twin) | 1 (the class) |
| Capacity rule | nowhere | one class, never reclaims | one class, reclaims (A1) |
| Pointers into pipeline fields held by pollables | n/a (flat ctx) | 14 across three pollables | 0 after B2 (object references instead) |
| LG-011 workaround cost | none | `bootWithClock:` at 9 params | factory function (B6), still one `@cold` frame |
| Unannotated callbacks in nolatency reach | 1 | 2 | 0 after 7f.5 |

## Suggested work order

1. **A3 first** (decide the canonical event order; it is the invariant everything else embodies), then **A5** (one-line fail-closed fix), **A4**, **A6**, **A7** (deletion), **A2** (format change before B1 freezes it), **A1**.
2. **B1** (apply: unification) absorbs A1's replay side and A2's matcher; **B2** gives A3 its single choke point; **B3** follows with the wheel; **B4**, **B5** fall out of B1's internals.
3. **B6**, **B7**, **B8**, **B9** any time after B1; **B10** and the LG-013 entry last, once the guards actually shrink.
4. Re-run the golden journal replay, the nine-order test, the survivor baseline and the bare-metal gate after each Part B item; the step 3 comparison table is generated from the post-sweep tree only.

---

## Adopted 4-Phase Interleaved Execution Plan & Technical Couplings

Cross-checking the initial `all-A-then-B` order against `feed_book_pipeline_oo.h`, `<host/journal_replay.h>`, and `CfgDataflowChecks.cpp` surfaced **three couplings** and **three compiler/header constraints** that motivate an interleaved seam-first 4-phase order while keeping every Part A item a strict Red/Green fix and every Part B item a behaviour-preserving commit:

### Why Interleave Structural Seams (`B7, B3, B2, B1`) Before `A2, A3, A4, A6, A1`
1. **`A3` (journal-input-first) + `A4` (timer-wheel refusal fails `add`) diverges against free-function replay until `B1 + B3` exist:** Under `A3`, an inbound `ADD` is appended to `vjournal` *before* mutating the book. Under `A4`, if `vtimer_wheel_schedule` refuses (e.g., `ttl_ticks` overflows the wheel horizon), `add` fails after the wire frame is already in the journal. Because the 220-line free-function replay (`hft_oo_replay_apply_to_slots_`) has no `vtimer_wheel`, it would accept that journaled `ADD` while live `HftOrderBook` rejected it—unless `B3` (book owns wheel) and `B1` (replay drives `HftOrderBook`) land first.
2. **Eliminates throwaway double-implementation in doomed replay code:** Landing `B1` before `A2`, `A6`, and `A1` avoids coding 64-bit `order_id` matching (`A2`), unknown modify/cancel counters (`A6`), and slot reclamation (`A1`) twice (once in `HftOrderBook`, once in `hft_oo_replay_apply_to_slots_`) only to delete `hft_oo_replay_apply_to_slots_` in `B1`. Likewise, landing `B2` (`HftLedger`) before `A3` gives `A3`'s journal-first invariant one choke point instead of rewriting raw `journal *` sites across three pollables twice.
3. **Front-loading `A7`, `A5`, and `B9` cleans the test surface:** `A7` (`tryDirectAddOrderId:`) was called in `HftOoPipelineProbe.m` and directly violated `A3`'s invariant (*"live state is always a deterministic function of the journal"*); removing it first clears the unjournaled back door. `B9` (C23 designated initializers for 7-field `hft_wire_frame` literals + dropping dead `poll_slot_id`) removes positional-integer noise before adding six Red/Green tests.

### Compiler & Stable-Header Constraints Verified Up Front
1. **`B6` (Boot Factory) vs. `LG-011` (`VOBJC-MEM-008`):** With `compiler/` untouched, a C factory *function* `HftFeedPipeline *create(struct veriobjc_stack *arena, ...)` that calls `veriobjc_alloc_sealed(..., arena)` and `return`s the pointer is rejected by `CfgDataflowChecks.cpp:746-749` (`CurDepth = 1` escape on `return`). `B6` therefore uses a **caller-frame factory macro** (`HFT_OO_BOOT_PIPELINE(...)`, same shelf as `veriobjc_alloc_sealed` and `VERIOBJC_SCOPED_STACK`) that allocates the objects at the caller's `@cold` scope depth and delegates wiring to one `bootWith...` method.
2. **`B1` vs. Stable `<host/journal_replay.h>` Checkpoint Replay:** `rt_journal_replay_from_checkpoint_vobj` (`journal_replay.h:342,357`) `memcpy`s checkpoint bytes into `working_state_payload` before stepping records and verifies `working_state_payload` in-place afterward. Leaving Stable `<host/journal_replay.h>` untouched, `B1`'s replay step context pairs `HftOrderBook *book` with `struct hft_oo_persisted_state *working_state`, hydrating `book` via `-restoreFromPersistedState:` on checkpoint start, driving `-[HftOrderBook apply:...]` per record, and refreshing `*working_state` via `-buildPersistedState:`.
3. **Friction-Log Numbering:** `LG-012` is already assigned in `docs/veriobjc-lowlatency-frictions.md` (`ObjCIvarRefExpr` `self->ivar` missing from `CfgDataflowChecks.cpp` escape sinks). `B10`'s construction-invariant / `@wired` ask is logged as **`LG-013`**, and `A5`/`C4`'s abstract `@sealed` method ask is logged as **`LG-014`**.

### The 4 Execution Phases

- **Phase 1 — Front-Door Hygiene & Fail-Closed Base (`A7` → `A5` → `B9`):**
  - [x] **`A7`**: Delete unjournaled `tryDirectAddOrderId:` back door from `HftFeedPipeline` (test direct capacity rejection on `HftOrderBook` after replay + journaled pipeline path).
  - [x] **`A5`** *(Red `f5d6074` → Green + `LG-014`)*: Make base `-[HftPollable poll:budget:]` fail closed (`HFT_POLL_ERR_INVALID_STATE`) when a subclass forgets to override `-poll:budget:`; log `LG-014` (`veriObjC(abstract)` ask for `@sealed` hierarchies).
  - [x] **`B9`**: Remove dead `poll_slot_id` ivar/writes across `HftPollable` and its 3 subclasses; convert all 7-field `hft_wire_frame` literals in `pipeline_oo.m` and `HftOoPipelineProbe.m` to C23 designated initializers.

- **Phase 2 — Behaviour-Preserving Structural Seams (`B7` → `B3 + B5 + B4` → `B2` → `B1`):**
  - [x] **`B7`**: Split legacy 8-slot Compat-V1 scaffolding (`hft_persisted_state_v1`, V1 snapshot/checkpoint/replay helpers) into `examples/lowlatency/feed_book_pipeline_compat_v1.h` with explicit deletion condition.
  - [x] **`B3 + B5 + B4`**: Move `HftOoQuoteTimerWheel` inside `HftOrderBook` (`timer_to_order_idx` deleted; expiry driven through `HftOrderBook`), extract `-findActiveOrderId:`, and pass flat payload structs (`hft_ev_add_payload`, `hft_ev_mod_payload`, `hft_ev_cancel_payload`) into book mutations.
  - [x] **`B2`**: Extract `@final` `HftLedger` (and `@final` `HftAuditChannel`) + move `rx_ring`/`tx_ring` into `HftMarketDataRxPollable`; replace all raw field-address pointers in pollables (`14 → 0`) with object references, creating the single journal choke point for `A3`.
  - [x] **`B1`**: Add unified `-[HftOrderBook applyDecodedEvent:at:]` + `-restoreFromPersistedState:atTick:`, rewire full and checkpoint replay to drive a real `HftOrderBook`, and delete the 220-line free-function replay twin.

- **Phase 3 — Coupled Behaviour Fixes, Each Red → Green Once (`A2` → `A3` → `A4` → `A6` → `A1`):**
  - [x] **`A2`** *(Red `a2872d5` → Green)*: Store full 64-bit `order_id` in `struct hft_oo_persisted_state` (documenting V1's 32-bit truncation as compat-only); prove concurrent orders `X + 2^32` and `X + 2*2^32` do not collide in live state, persisted snapshots, or checkpoint replay.
  - [x] **`A3`** *(Red `a2872d5` → Green)*: Enforce canonical **journal-input-first** ordering at `HftLedger` (reserving journal room for `drained` `WIRE_RX` + 1 trailing `TOB_DMA_TX` so failed appends never leave unjournaled book mutations, while capacity-rejected adds journal `WIRE_RX` and re-derive rejection deterministically on replay).
  - [x] **`A4`** *(Red `a2872d5` → Green)*: Refuse `add` inside `HftOrderBook` with `HFT_BOOK_ERR_TIMER_REFUSED` whenever `vtimer_wheel_schedule` fails—never succeed timerless; replay agrees automatically via `B1 + B3`.
  - [x] **`A6`** *(Red `a2872d5` → Green)*: Track observable `unknown_modify_count` and `unknown_cancel_count` in `HftOrderBook` (and persisted state); verify live and replay agree on unknown-ID modifies/cancels.
  - [x] **`A1`** *(Red `a2872d5` → Green)*: Reclaim inactive/cancelled/expired slots inside `HftOrderBook` (cancelling/clearing any prior timer slot on reuse); verify **65 add/cancel cycles** on distinct IDs succeed on the 65th add with bit-exact live-vs-replay parity.

- **Phase 4 — Error Protocol, Boot Factory, Guard Shrinking & Post-Sweep Comparison (`B8` → `B6` → `B10` → Step 3 Table):**
  - [x] **`B8`** *(Red `006adf7` → Green)*: Standardize error protocol (mutations return `vresult`, queries return values, output-param methods return `bool`; `HftPollableRunloop -stepAt:trace:` propagates pollable error codes instead of collapsing to `VRUNLOOP_ERR_INVALID_ARG`; rule documented in `examples/README.md`).
  - [x] **`B6`**: Add caller-frame `@cold` boot factory `hft_oo_create_pipeline(...)` eliminating duplicated 8-object boot boilerplate across `pipeline_oo.m` and `HftOoPipelineProbe.m`; record ergonomic cost in `LG-011`.
  - [x] **`B10`**: Delete redundant inner NULL-check prologues now ruled out by `B2`/`B6`, keeping one cheap precondition per public entry point, and log **`LG-013`** (`@wired` / construction-time non-null invariant).
  - [x] **Post-Sweep Evidence Regeneration**: Re-ran golden replay, 9-order + 65-cycle + `2^32` ID + wheel-refusal + journal-failure + error-protocol tests, survivor baseline, and bare-metal gate, and regenerated [`docs/phase-7f4-object-vs-callback-comparison.md`](./docs/phase-7f4-object-vs-callback-comparison.md) from the post-sweep tree.