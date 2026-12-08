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

- [ ] Define a sealed `Pollable` base with a `-poll` method, and three `@final` subclasses for `hft_poll_quote_timers`, `hft_poll_market_data_rx` and `hft_poll_batch_acks`. Each subclass holds its own state in ivars in place of `void *ctx`.
- [ ] Allocate the three objects at boot with `veriobjc_alloc_sealed`, inside the existing cold boot function.
- [ ] Add a runloop adapter that steps an array of `Pollable *`. Leave `vrunloop_register` and `vrunloop_poll_fn` untouched: `<vstd/runloop.h>` is in the Stable tier.
- [ ] Keep the callback version of the pipeline in the tree for the step 3 comparison.
- [ ] Write the new code in a separate file, for example `feed_book_pipeline_oo.h`, so both versions build.

Done when: the object version runs the reference feed and replays the existing golden journal in `fixtures/journal_v1/accept/` bit-exact.

## 2. OrderBook as a final class that owns its capacity rule

The book's capacity rule has no owner today: by reading, a full book drops an add silently after the event is journaled, and replay holds fewer orders than the live book may. A class gives that rule one place to live.

- [ ] Define a `@final` `OrderBook` class that hides the vblocklist and exposes `add`, `modify`, `cancel` and `trade` methods.
- [ ] Make `add` return a `vresult`, so a full book is an error the caller must handle.
- [ ] Decide and record the ordering: check capacity before the journal append, or journal the rejection as its own record. Either way live state and journal must agree.
- [ ] Give the live book, the persisted snapshot and the replay state one shared capacity constant, or make the snapshot fail instead of truncating.
- [ ] Add the test that is missing today: nine concurrently live orders, then replay. The live path must report the ninth, and replay must match.
- [ ] Check the return of the journal append; it is currently discarded with a `(void)` cast.

Done when: the nine-order test passes, and no caller outside OrderBook touches the blocklist.

## 3. Compare the object version against the callback version

The comparison is what turns the rewrite into evidence. Run every check on both versions and record the results side by side.

- [ ] `--effects-report` at `-O2 -Werror`: zero survivors on the steady path, with the poll calls now inside what the checker can see.
- [ ] `llvm-objdump -d` on the hot step: no indirect calls, and the sends lowered to a tag switch or inlined.
- [ ] `nm`: no `objc_msgSend`, class metadata or block symbols in the object.
- [ ] Link the object version into the bare-metal freestanding gate.
- [ ] Count, for each version: lines, functions taking a context pointer, and `void *` parameters.
- [ ] Read both versions cold and note where the object version is clearer and where it is worse.
- [ ] Log every point where the language got in the way as a new entry in the friction log.

Done when: a short results table for the two versions is committed next to the Phase 7b gate evidence.

## 4. Decide and record the outcome

The slice ends in a decision either way, written down where the next reader will find it.

If the object version holds up:

- [ ] Write the struct-versus-class rule into `examples/README.md` as the house idiom.
- [ ] Decide whether sealed pollables close LG-002 and LG-003 on their own, or whether 7c.1 (effect-carrying function types) is still needed for the remaining callbacks.
- [ ] List the other examples worth converting, in order, and convert them one at a time.

If it fights the language:

- [ ] Record what failed as friction-log entries, each with the smallest example that shows it.
- [ ] Add a plan item that asks the direct question: what the Objective-C half is for, if idiomatic veriObjC is C with macros.

Either way:

- [ ] Add "one object-style workload" to the Stable entry criteria in `docs/stability.md`, so the object model gets dogfooded the way the library kit was.

Done when: the decision and its evidence are linked from plan.md.

## Out of scope and open questions

These are deliberately left out so the slice stays small.

- **Annotation spelling.** Unifying `@cold`, `veriobjc_cold` and `objc_cold`, and the `[[veriobjc::cold]]` spike, are step 3 of the master plan, taken before 7c.1.
- **Converting the library kit.** vstd stays macros over structs; only the example changes.
- **Phase 8 and Phase 9.** Neither depends on this slice.

Open questions the slice should answer along the way:

- Can a `@final` object be embedded by value in another object or struct, or must every object be a separate stack allocation? *Not academic: it decides whether the order book pays a pointer hop per level, which is a 7e.2 cache-footprint matter.*
- What does a polymorphic object cost in bytes, and does that matter for the order book's cache footprint?
- Do the capacity and overflow findings in step 2 hold when the code is run? They come from reading the source, not from a test.