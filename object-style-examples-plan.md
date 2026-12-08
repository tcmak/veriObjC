# veriObjC — object-style examples plan

Dec 7, 2026 · @smak

This is step 4 of **veriObjC — master plan (amended)**, which holds the overall order and the other steps. The master plan is the authority for sequencing; this document holds the detail.

## Why this plan

The veriObjC examples read as C with macros: more structs than objects, behaviour in free functions, and callbacks passed as a function pointer plus `void *ctx`. This plan rewrites one slice of the flagship pipeline in object style to find out whether the object model earns its place.

The slice answers three questions:

1. Does object style read better for behaviour, while data stays in flat structs?
2. Does the hot path still compile to direct calls with no Objective-C runtime?
3. Do sealed classes let the effect checker see callees that function pointers hide (the open friction entries LG-002 and LG-003)?

The working rule to test: structs for data with a fixed layout, classes for things with invariants or variants of behaviour.

Work the steps in order. Step 0 is about an hour and decides how much the rest is worth.

## 0. Check that effect checks follow sealed dispatch (about an hour)

Everything after this step assumes the plugin checks effects across a message send to a sealed class. That is unverified, so test it first.

- [x] Confirm a method can carry `veriObjC(nolatency)` at all, and that the annotation allow-list accepts it on methods.
- [x] Write a negative test: a sealed base with `-poll`, one subclass whose `-poll` calls a blocking function, sent through a base-typed pointer from a `veriObjC(nolatency)` function. It must be rejected (`tests/plugin/negative/test_banned_sealed_dispatch_effects.m`, `examples/banned/valid_objc_sealed_dispatch_blocking_in_nolatency.m`, `VOBJC-MEM-031`).
- [x] Write the positive twin: every subclass `-poll` is clean, and it compiles (`tests/plugin/positive/test_valid_sealed_method_effects.m`, `examples/sealed_pollable_effect_dispatch.m`).
- [x] Add a second negative where only the base method is annotated and a subclass override is not. An unannotated override must not pass silently. *This test forces the inheritance-semantics decision: fail closed says an override must restate the annotation. Write that rule down regardless of the slice's outcome.* (`tests/plugin/negative/test_banned_override_missing_effect_annotation.m`, `examples/banned/valid_objc_override_missing_effect_annotation.m`, `VOBJC-DYN-019`, normative rule recorded in `docs/spec/dialect-v0/README.md` §2 & §4.)
- [x] If any negative is accepted, log it in `docs/veriobjc-lowlatency-frictions.md` and fix the plugin before step 1 (`LG-010`, `resolved-by 7f.4 (Step 0: VOBJC-DYN-019, VOBJC-MEM-031)`).

Done when: both negatives and the positive are in the plugin suite with the expected verdicts.

## 1. Pollable as a sealed hierarchy

The three poll callbacks in `examples/lowlatency/feed_book_pipeline.h` become three objects, and the runloop walks them through base-typed pointers.

- [x] Define a sealed `Pollable` base (`HftPollable`) with a `-poll:budget:` `veriObjC(nolatency)` method, and three `@final` subclasses (`HftQuoteTimerPollable`, `HftMarketDataRxPollable`, `HftBatchAckPollable`) for `hft_poll_quote_timers`, `hft_poll_market_data_rx` and `hft_poll_batch_acks`. Each subclass holds its own state in `@private` ivars in place of `void *ctx`.
- [x] Allocate the three objects (plus `@final` `HftFeedPipeline`, `HftPollableRunloop`, and `HftOrderBook`) at boot with `veriobjc_alloc_sealed` on `boot_arena` inside the owning `@cold` boot frame, bound via `-[HftFeedPipeline bootWithClock:arenaCap:steadyArena:initialTicks:book:runloop:timerPoll:rxPoll:ackPoll:]` (logged as open friction **`LG-011`** in `docs/veriobjc-lowlatency-frictions.md`: `CfgDataflowChecks.cpp` stamps `veriobjc_alloc_sealed` with lexical `CurDepth = 1`, rejecting out-parameter/static storage from a helper `boot_init(pipe)`).
- [x] Add a runloop adapter (`@final` `HftPollableRunloop` `-stepAt:trace:`) that steps a `vspan` over an array of `HftPollable *`. Leave `vrunloop_register` and `vrunloop_poll_fn` untouched: `<vstd/runloop.h>` is in the Stable tier.
- [x] Keep the callback version of the pipeline (`examples/lowlatency/feed_book_pipeline.h`, `examples/lowlatency/pipeline.m`) in the tree for the step 3 comparison.
- [x] Write the new code in separate files (`examples/lowlatency/feed_book_pipeline_oo.h`, `examples/lowlatency/pipeline_oo.m`), so both versions build.

Done when: the object version runs the reference feed and replays the existing golden journal in `fixtures/journal_v1/accept/` bit-exact (`ObjectStylePollableHierarchyMatchesGoldenFixturesBitExact` in `TestLowLatencyPipeline.cpp` verifies `MEMCMP_EQUAL` across `hft_pipeline_v1.bin`, `hft_pipeline_v1_ckpt.bin`, and `hft_pipeline_v1_state.bin`).

## 2. OrderBook as a final class that owns its capacity rule

The book's capacity rule has no owner today: by reading, a full book drops an add silently after the event is journaled, and replay holds fewer orders than the live book may. A class gives that rule one place to live.

- [x] Define a `@final` `OrderBook` class (`HftOrderBook`, `veriObjC(sealed, final)`) that hides the `vblocklist` in `@private` ivars and exposes `add`, `modify`, `cancel`, `trade`, `expireTimerSlot`, and snapshot/state methods.
- [x] Make `add` (`-addOrderId:side:priceTicks:qtyLots:ttlTicks:now:timers:`) return a `vresult` (`HftBookAddResult`), so a full book is an error the caller must handle (`examples/banned/valid_objc_orderbook_unchecked_add_vresult.m`).
- [x] Decide and record the ordering: **check capacity before the journal append** (`HftMarketDataRxPollable` checks journal space first and runs `-[HftOrderBook addOrderId:...]` before `vjournal_append_raw`; rejected full-book adds increment `rejected_adds`/`rejected_wire_adds` without emitting a phantom `WIRE_RX` mutation, keeping live state and replayed journal bit-identical).
- [x] Give the live book, the persisted snapshot and the replay state one shared capacity constant (`HFT_OO_MAX_ORDERS = 64 = 8 * 8` across `HftOoOrderBlocklist`, `HftOrderBook`, `struct hft_oo_persisted_state`, and `hft_oo_replay_apply_journal_record`), **and** make the legacy 8-slot V1 compatibility snapshot (`buildCompatV1PersistedState:`) fail closed (`return false`) instead of truncating when `slots > 8`.
- [x] Add the test that is missing today: nine concurrently live orders (9th order setting new best bid `10099`), then full + mid-checkpoint replay (`ObjectStyleOrderBookNineOrdersFullBookRejectionAndJournalErrorChecks` in `TestLowLatencyPipeline.cpp` and `verify_nine_concurrent_orders_oo_` in `pipeline_oo.m`). The live path reports all 9 orders and replay matches bit-exact, plus 64-order full-book + 65th-order rejection live-vs-replay parity.
- [x] Check the return of every `vjournal_append_raw` and `vjournal_submit_dma` call (propagated via `HftPollResult` / `HFT_POLL_ERR_JOURNAL_FULL`, verified under 128-record journal saturation; zero `(void)vjournal_*` casts).

Done when: the nine-order test passes, and no caller outside OrderBook touches the blocklist.

## 3. Compare the object version against the callback version

The comparison is what turns the rewrite into evidence. Run every check on both versions and record the results side by side.

- [x] `--effects-report` at `-O2 -Werror`: zero survivors on the steady path across all 56 steady/init Objective-C methods (`59` total methods across 9 classes; `@io`/`@blocking` strictly confined to `@cold`), with the poll calls (`[*p_slot poll:now budget:budget]`) statically checked by `VOBJC-MEM-031` / `VOBJC-DYN-019`.
- [x] `llvm-objdump -d` on the hot step: zero indirect pollable calls (`-[HftFeedPipeline hotStep:]`, `-[HftPollableRunloop stepAt:trace:]`, and all 3 `HftPollable` subclasses inline across the 16-bit `type_tag` switch `movzwl -0x8(%r11), %eax`, eliminating `callq *-0x10(%r15)`; `@final` `HftOrderBook` sends emit direct PC-relative `callq`s; only `vclock->read_fn` `callq *%rcx` remains).
- [x] `nm`: zero `objc_msgSend`, `objc_msg_lookup`, `__objc_exec_class`, class metadata, block runtime, or `malloc`/`free` symbols in `.o` and linked executables.
- [x] Link the object version (`examples/lowlatency/pipeline_oo.m` via `pipeline_platform_shims.h`) into the bare-metal freestanding gate (`check_bare_metal_freestanding.sh` + `test_bare_metal_steady_composed.m` — `0` undefined symbols, `0` `%xmm` ops, link-level honesty note recorded).
- [x] Count, for each version (post-sweep): lines (`1,033` callback vs `2,021` primary OO + `251` isolated temporary `feed_book_pipeline_compat_v1.h`), steady application functions taking an explicit pipeline/book/runloop context pointer (`12 → 0`), pointers into pipeline fields held by pollables (`14 → 0`), order-book implementations (`2 → 1` shared live + replay `HftOrderBook`), and `void *` parameters (`6 → 3` type-erased `void *ctx` callbacks, `0` in pollables).
- [x] Read both versions cold and note where the object version is clearer (`@private` invariant ownership, single `HftOrderBook` driving both live and replay, `0` borrowed field pointers in pollables, `HftLedger` journal-first choke point, `hft_oo_create_pipeline` 1-call boot, hot-loop tag-switch inlining) and where it is worse (`@interface`/`@implementation` signature + trailing annotation duplication, `LG-011` caller-frame compound-literal boot factory, `LG-013` two-phase init witness guard).
- [x] Log every point where the language got in the way as a new entry in the friction log (`LG-010` resolved in Step 0; `LG-011` boot-arena vs lexical depth and `LG-012` `ObjCIvarRefExpr` escape sink logged open for `Task 7f.6`; `LG-013` construction-time `@wired` invariant and `LG-014` `veriObjC(abstract)` base method enforcement logged open for `7c` / Phase 8).

Done when: a short results table for the two versions is committed next to the Phase 7b gate evidence ([`docs/phase-7f4-object-vs-callback-comparison.md`](./docs/phase-7f4-object-vs-callback-comparison.md), linked from [`docs/phase-7b-gate-evidence.md`](./docs/phase-7b-gate-evidence.md) §5).

## 4. Decide and record the outcome

The slice ends in a decision either way, written down where the next reader will find it.

If the object version holds up (**confirmed — object style holds up under the struct-vs-class split**):

- [x] Write the struct-versus-class rule into `examples/README.md` as the house idiom.
- [x] Decide whether sealed pollables close `LG-002` and `LG-003` on their own, or whether `7c.1` (effect-carrying function types) is still needed for the remaining callbacks: **`7f.5` and `7c.1` are still needed** because C-callable headers (`<sys0/time.h>` `sys0_tick_source_fn`, `<vstd/runloop.h>` `vrunloop_poll_fn`, `<vstd/batch.h>` `vbatch_handler_fn`/`vbatch_cold_wait_fn`, `<host/journal_replay.h>` `rt_journal_replay_step_fn`) retain C function-pointer boundaries; `LG-002` and `LG-003` remain open for `7f.5` + `7c.1`.
- [x] List the other examples worth converting, in order ([`docs/phase-7f4-object-vs-callback-comparison.md`](./docs/phase-7f4-object-vs-callback-comparison.md) §3.3), and convert the first standalone example ([`examples/batch_cold_drain.m`](./examples/batch_cold_drain.m) $\rightarrow$ `@final` `AuditLogBatchCoordinator`).

If it fights the language:

- [ ] *(N/A — object version held up; friction points `LG-010`, `LG-011`, `LG-012` logged with minimal cases and routed into `7f.6`.)*
- [ ] *(N/A — see house idiom in `examples/README.md`.)*

Either way:

- [x] Add "one object-style workload" to the Stable entry criteria in `docs/stability.md` (§4), so the object model gets dogfooded the way the library kit was.

Done when: the decision and its evidence are linked from `plan.md` ([`docs/phase-7f4-object-vs-callback-comparison.md`](./docs/phase-7f4-object-vs-callback-comparison.md)).

## Out of scope and open questions

These are deliberately left out so the slice stays small.

- **Annotation spelling.** Unifying `@cold`, `veriobjc_cold` and `objc_cold`, and the `[[veriobjc::cold]]` spike, are step 3 of the master plan, taken before 7c.1.
- **Converting the library kit.** vstd stays macros over structs; only the example changes.
- **Phase 8 and Phase 9.** Neither depends on this slice.

Open questions the slice should answer along the way:

- Can a `@final` object be embedded by value in another object or struct, or must every object be a separate stack allocation? *Not academic: it decides whether the order book pays a pointer hop per level, which is a 7e.2 cache-footprint matter.*
  - **Answered in Steps 1–2:** `vinterface_by_value(Cls)` (`VOBJC-MEM-025` in `ContainerChecks.cpp`) requires `@flat @final @sealed` (recursively pointer-free ivars). Because `HftOrderBook` embeds `HftOoOrderBlocklist` (which holds `struct veriobjc_stack *backing` and `blocks[8]` segment pointers), `HftOrderBook` itself is allocated once at `@cold` boot via `veriobjc_alloc_sealed(HftOrderBook, &pipe->steady_arena)` (`1` pointer on `hft_oo_pipeline_ctx`), **while every `struct hft_book_order` inside `HftOoOrderBlocklist` stays a flat 32-byte value struct packed 8-per-256B block with zero per-order object header or pointer hop**.
- What does a polymorphic object cost in bytes, and does that matter for the order book's cache footprint?
  - **Answered in Steps 1–2:** `sizeof(struct veriobjc_sealed_header)` in `<rt/dispatch.h>` is **8 bytes** (`uint16_t type_tag`, `uint16_t reserved_flags`, `uint32_t payload_bytes`) placed immediately before `self`. Across 3 boot-allocated `HftPollable` subclasses + 1 `HftOrderBook`, total header overhead is **32 bytes** on `steady_arena` (`0` bytes per resting order).
- Do the capacity and overflow findings in step 2 hold when the code is run? They come from reading the source, not from a test.
  - **Answered in Steps 1–2:** Yes — confirmed mechanically in `ObjectStyleOrderBookNineOrdersFullBookRejectionAndJournalErrorChecks`: (1) at 9 live orders, the 8-slot V1 frame cannot represent the 9th order (`buildCompatV1PersistedState:` now fails closed instead of truncating, while shared `HFT_OO_MAX_ORDERS = 64` replays all 9 orders and the 9th order's `10099` best bid bit-exact); (2) at 64 live orders, a 65th add returns `!vresult_is_ok(res)` and is rejected before `vjournal_append_raw`, keeping live state and replay in 100% agreement; and (3) saturating the 128-record `vjournal` now fails `hft_oo_pipeline_step_steady` closed instead of silently discarding via `(void)`.