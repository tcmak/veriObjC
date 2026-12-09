veriObjC — object-style refactoring plan
Dec 9, 2026 · @tcmak

This plan follows veriObjC — object-style examples plan, which produced the object-style slice and is finished. The overall order of work is in veriObjC — master plan.
Why this plan
Object style is now the house idiom, and the flagship slice works. Three reviews on 8 and 9 December found what is left:

In the flagship slice: the order book does too much, journal-first holds for only one of three event sources, and the code sits in one large header.
In the other examples: a few structs are objects in disguise, and a few classes have no state.

The eleven steps below hold every item from those reviews. Work them in order; dependencies are noted in each step. Tick tasks as they land.

Every finding came from reading fetched summaries of main, not from a build or a test run. Where a step fixes behaviour, its first task is a failing test that proves the problem exists.

Steps	Scope
1 to 7	The flagship slice (pipeline_oo.m, feed_book_pipeline_oo.h)
8 to 11	The other examples and the README

1. Give replay its own class and hide the book’s helpers
HftOrderBook has 22 public methods and three jobs: book rules, journal interpretation and persistence. Journal format knowledge belongs outside the book.

[x] Add an HftReplayer class that owns a book plus the replayed last tick and ack count. It reads each journal record and calls applyDecodedEvent:at: or expireOrderId: on the book.
[x] Remove applyJournalRecord:ioLastTick:ioAckedBatches: and syncReplayClockTo: from HftOrderBook.
[x] Replace struct hft_oo_book_replay_ctx and the void *ctx step function with the replayer. Keep one thin adapter function only if the shim API requires a function pointer.
[x] Build the persisted state once at the end of replay, not after every record.
[x] Hide findActiveOrderId:, findReclaimableSlotOutIndex: and deactivateOrderSlot: from the public interface. If the dialect has no private methods, log that as a friction entry and use static functions inside the @implementation.
[x] Mark slotCountUsed, readOrderSlotAt:outOrder:, restoreRawOrderSlot:… and the pipeline getters orderBook, eventLedger and currentClockTicks as compat-only, and add them to the deletion checklist for feed_book_pipeline_compat_v1.h (tasks 7f.8 and 7f.9).

Done when: the book’s public interface has no method that takes a journal record or returns a pointer to a slot, the golden journal still replays bit-exact, and a compile-fail test shows outside code cannot reach a live slot.
2. Make journal-first true for every event source
Wire frames are journalled before the book changes. Timer expiry and batch acks are not: the book or channel changes first, with no room check.

[x] Write the failing test first: fill the journal, let a timer fire, then replay. Live and replayed state must match.
[x] Change pollExpiredAt:… into a query that returns the due order ids and changes nothing.
[x] In HftQuoteTimerPollable, check hasRoomForRecords: first, then for each id record the expiry and call expireOrderId:.
[x] Delete the inline deactivate-and-count code, so live and replay share expireOrderId:.
[x] Give HftBatchAckPollable the same order: check room, then consume and record.
[x] Write the rule into the header comment: check room, journal, then mutate, for all three sources.

Done when: the journal-full test passes for expiry and for acks, and expireOrderId: is the only code that expires an order.
3. Finish the boot parameter object
Construction has three layers: a macro, a parts struct, and an eleven-argument boot method.

[x] Change bootWithClock:… to take struct hft_oo_pipeline_parts plus the clock, arena capability and start tick.
[x] Add a one-line comment at hft_oo_create_pipeline that names LG-011 as the reason it is a macro.
[ ] When task 7f.6 closes LG-011, turn the macro into a cold function.

Done when: no method in the example takes more than five arguments, and the macro carries its reason.
4. Split the header by class
Nine @implementation blocks sit in one header of roughly 1,800 lines, against the README’s own rule. Do this after steps 1 to 3 so the moves are small.

[x] Move the flat structs, constants and result types into one types header (`examples/lowlatency/hft_oo_types.h`).
[x] Give each class an .h with its @interface (`examples/lowlatency/Hft*.h`) and an .m with its @implementation (`examples/lowlatency/classes/Hft*.m`, included by unity TU `examples/lowlatency/classes/hft_oo_unity.m` per Decision A1 while `compiler/` stays untouched).
[ ] Compile the example as more than one translation unit in the smoke test *(Deferred to Task 7f.6b per Decision A1: 2-TU `@sealed`/`@final` reproducer pinned in `tests/integration/reproducers/lg016_multi_tu_sealed/` and logged as `LG-016` in `docs/veriobjc-lowlatency-frictions.md`)*.
[x] Update the bare-metal link list and the README file list (and correct the multi-TU layout rule in `examples/README.md`).

Done when: no header under examples/lowlatency/ contains @implementation, and a two-unit build links with no duplicate symbols.
5. One sealed clock, used in three places
The clock read is the last indirect call in the hot loop, and its ctx points into the pipeline’s private field. Two other examples hand-roll the same callback.

[x] Add a sealed `VClock` base (`Experimental` `<vstd/clock_sealed.h>` per Decision A4) with a `now` method marked `veriObjC(nolatency)`, a final `VVirtualClock` that owns the ticks and has a cold `advanceBy:`, a final `VHardwareClock`, and `vtimer_spin_until_clock` (paired with Red/Green plugin tests `test_banned_sealed_clock_blocking_now.m` and `test_valid_sealed_clock_dispatch.m`).
[x] Use it in the pipeline. Remove the `vclock_ticks` ivar, `hft_oo_vclock_read_cb_`, and the `sys0_virtual_clock_advance` function defined in the example header.
[x] Use it in `timer_wheel_deadlines.m` in place of `example_poll_tick` via `vtimer_spin_until_clock` (leaving Stable `<vstd/timer.h>` `vtimer_spin_until` untouched per Decision A4).
[x] Use it in `clock_domain_calibration.m` in place of `example_tick_reader`.
[x] Update the indirect-call counts in `docs/phase-7f4-object-vs-callback-comparison.md`.

Done when: llvm-objdump -d shows no indirect call in the hot step, and no example defines a tick callback that takes void *ctx.
6. Clean up the driver
[x] Replace the three buffer-and-length pairs in `verify_oo_full_and_checkpoint_replay_` with a span type (`HftConstByteSpan` / `struct hft_oo_replay_tapes`).
[x] Extract the replay setup, which is written out four times, into one helper (`HFT_OO_SETUP_REPLAY_HARNESS` + `init_oo_replay_harness_`, reusing one `HftReplayer` across full + checkpoint replay).
[x] Give every failure its own named code (`enum hft_oo_driver_rc`). Codes 1, 7, 20 and 27 each stand for two failures today.
[ ] Delete `verify_compat_v1_full_and_checkpoint_replay_` together with the compat header *(Deferred to Tasks `7f.8`/`7f.9` per Decision A2 so committed `fixtures/journal_v1/accept/hft_pipeline_v1*` goldens remain bit-exact verified)*.

Done when: each return code maps to exactly one check, and no function in pipeline_oo.m takes more than five parameters.
7. Smaller fixes in the slice
[x] Return a changed flag (`book_changed`) from `applyDecodedEvent:at:`, so an unknown modify, cancel or trade does not emit a top-of-book tick. Add a test (`Step7UnknownModifyCancelTradeEmitZeroTobTicks`).
[x] Remove `lastTick:` and `ackedBatches:` from `computeSnapshot:` (and `buildPersistedState:`). The book fills the book fields; the pipeline and replayer add the ledger fields.
[x] Move the drop-oldest rule for the transmit ring out of `HftLedger` into `HftMarketDataRxPollable` (`hft_rx_drop_oldest_tx_if_full_`) and count the drops (`droppedTobTickCount`).
[x] Make the NULL guards consistent: all public methods check pointer parameters and wired collaborator witnesses uniformly until `LG-013` is solved (documented in `feed_book_pipeline_oo.h`).
[x] Put the journal-full result mapping in one helper (`hft_poll_err_journal_full` in `hft_oo_types.h`). It is written out four times.
[x] Make `appendJournalSource:…` private to `HftLedger` (`hft_ledger_append_source_` inside `@implementation HftLedger`, verified by compile-fail check in `run_examples_smoke_test.sh`).
[x] Decide what restore does with timers: documented on `restoreFromPersistedState:atTick:` and in `feed_book_pipeline_oo.h` that checkpoint restore is **offline replay-only** (timers intentionally stay disarmed because replay consumes recorded `HFT_JSRC_TIMER_EXPIRE` entries).

Done when: each item has a test or a line in the header comment that records the decision.
8. Move the two pipeline satellites onto HftFeedPipeline
Depends on steps 1 and 2, and on task 7f.6.

[ ] Convert `pipeline_batch_drain.m` from `struct hft_pipeline_ctx` to `HftFeedPipeline` *(Deferred to Task `7f.6` per Decision A3 stop condition and logged as `LG-017` in `docs/veriobjc-lowlatency-frictions.md`: requires custom `hft_shim_cold_yield_or_wait` + `cold_persisted_lots` methods beyond `hft_oo_create_pipeline`)*.
[x] Convert `pipeline_checkpoint_replay.m` onto `HftFeedPipeline` (`hft_oo_create_pipeline` + `VVirtualClock`), reusing one `HftReplayer` across all four replays (and renaming `HftShim{Hosted,BareMetal}Probe` to `.m` in commit `c0187af`).
[x] Keep both in the bare-metal link (`tests/integration/check_bare_metal_freestanding.sh` `STEADY_OBJC_EXAMPLES` + `COMPOSED_ELF`).
[x] Decide the fate of `pipeline.m` and `feed_book_pipeline.h`: kept and explicitly labelled at the top of both files as the **Frozen Callback Baseline** scheduled for removal in Tasks `7f.8`/`7f.9` once the goldens are regenerated.

Done when: nothing except the labelled baseline includes feed_book_pipeline.h, and both converted examples pass the smoke test.
9. Lift the object runloop into the kit, then convert the runloop example
[x] Turn `HftPollableRunloop` into a kit macro, `vrunloop_sealed_def(Name, BaseClass, N)` (`Experimental` `<vstd/runloop_sealed.h>`, leaving `Stable` `<vstd/runloop.h>` untouched per Decision A4, paired with Red/Green plugin tests `test_banned_sealed_runloop_blocking_poll.m` and `test_valid_sealed_runloop_dispatch.m`).
[x] Use the macro in the flagship (`HftPollableRunloop.h` / `classes/HftPollableRunloop.m`) in place of the hand-written class.
[x] Convert `runloop_step_pollables.m` to three `@sealed` pollables (`FeedCmdPollable`, `WireRxPollable`, `HeartbeatTimerPollable`). Each owns its own source and counter; zero shared `engine_ctx` and zero `void *ctx`.
[x] Keep the callback form of `vrunloop_register` covered in `TestVstdRunloop.cpp` only.

Done when: exactly one implementation of the object step loop exists, and runloop_step_pollables.m has no void *ctx.
10. Fill the hollow classes
These are classes with no state, which is the reverse smell.

[x] `LatencyProbe` in `clock_domain_calibration.m`: moved `struct sys0_clock_cal` out of `g_cal` into `@private` ivar `cal`, set in `@cold` `-initWithFrequencyHz:epoch:`.
[x] `SteadyCapConsumer` in `capability_boot_to_steady.m`: captured `vcore_set`, `varena_cap`, and `vmap_cap` as `@private` ivars in `@cold` `-initWithCores:arena:map:`, so steady `-runBatch` takes zero capability parameters and performs the work directly.
[x] `FixTagValidator` in `fix_protocol_dfa_router.m`: replaced stateless class + unused `@public session_id` with plain `@pure @nolatency` functions (`is_valid_instrument_symbol`, `is_valid_fix_header`, `validate_incoming_fix_frame`).
[x] *(Added from Step 11 30-example audit)* Protected `@private` state on remaining standalone classes (`AudioSynthesizer` in `audio_pipeline.m`, `ExecutionRouter` in `linear_channel_router.m`, `TickStreamProcessor` in `non_escaping_block_pipeline.m`, `InstrumentVault` in `constrained_generic_vault.m`, `SignalTap`/`FirFilterBank` in `simd_range_filter.m`, and `TernaryGLUBlock` in `ternary_glu_block.m`) so 100% of classes in `examples/` either protect `@private` ivars or participate in a `@sealed` hierarchy.

Done when: every class in examples/ either has at least one private ivar it protects or is a subclass in a sealed hierarchy.
11. Write the struct-or-class test into the README
[x] Add the test to `examples/README.md`. A struct becomes a class when it has an init function plus two or more functions that must keep its fields consistent, or when it is passed as `void *ctx`, or when several callbacks share it. Otherwise it is data and stays a struct (and conversely, every class protects `@private` state or participates in a `@sealed` hierarchy).
[x] List the examples that stay structs on purpose: `blocklist_orderbook.m`, `arena_trace_sweep.m`, both determinism examples (`partitioned_parallel_determinism.m`, `lowlatency/parallel_partitioned_determinism.m`), `false_sharing_bench.m`, `journal_checkpoint_replay.m`, `static_dag_soa_pipeline.m`, `multiframe_packet_parser.m`, and the single-primitive kit demos (all `46` positive examples classified on one list or the other in `examples/README.md`).
[x] Take `journal_ring_replay.m` off the conversion list in `docs/phase-7f4-object-vs-callback-comparison.md`. In `timer_wheel_deadlines.m`, only the tick callback changed (`PollStepClock : VClock` + `vtimer_spin_until_clock`, Step 5).
[x] Apply the test to all remaining examples (`audio_pipeline.m`, `linear_channel_router.m`, `non_escaping_block_pipeline.m`, `constrained_generic_vault.m`, `simd_range_filter.m`, `ternary_glu_block.m` added and fixed under Step 10; zero remaining object-in-disguise structs or hollow classes across all `46` positive examples).

Done when: the README has the test and the leave-alone list, and every example is on one list or the other.
Out of scope
The library kit. vstd types such as vblocklist, vtimer_wheel and vjournal stay macros over structs, apart from the new runloop macro in step 9.
Closing LG-002 and LG-003 for kit callbacks. That is master plan step 5 (tasks 7f.5 and 7c.1).
The thicker reference app. That is task 7f.8; it should be written in this idiom from the start.
