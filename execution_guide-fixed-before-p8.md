# veriObjC — master plan (amended)

Dec 7, 2026 · @smak · amended after a second review pass the same day

This is the single plan to follow for veriObjC after the 6 December review. Work the steps top to bottom: steps 1–2 are mechanical, steps 3–4 are decisions that shape the soundness wave, and the remaining steps rebuild the evidence before Phase 8 starts. Sizes are rough guesses for agent-assisted work. vosh and vpm stay deferred throughout.

Two detailed plans sit outside this page:

- **veriObjC — object-style examples plan** (step 4).
- The 7c.1 + 7c.2 execution guide, written only after step 3 records the spelling decision.

Nothing here edits completed plan.md tasks. Per task hygiene, this plan mirrors into plan.md as **Block 7f (post-review hardening)**; corrections to claims made by completed tasks (the Phase 7a audit note, the dashboard) land as new numbered items too.

## Amendments applied by the review

Four amendments to the 6 December draft, all ordering, no findings changed:

1. **One re-baseline, not two.** The v1 re-record moves out of step 6 into a new step 9, after the reference app is final. Recording before step 7 changes the app would be stale on arrival.
2. **Steps 5 and 8 run back-to-back** as one soundness wave: same code area, same test machinery, same theme.
3. **Tasks 9.1.1 and 9.1.2 are pulled forward** in front of the step 8 fixes. The metamorphic gate is the mechanical verifier for exactly the order-dependence step 8 found, so the fixes should be proven by it rather than by hand-run comparisons.
4. **Step 3 explicitly gates the 7c.1 guide.** The 7c memo promoted 7c.1; effect-carrying function types will debut in whatever spelling wins, so the decision must be recorded first.

## Execution order

```mermaid
flowchart TD
  s1["7f.1 Mechanical fixes"] --> s2["7f.2 memcpy/memset + ABI bump"]
  s2 --> s3["7f.3 One spelling, gates the 7c.1 guide"]
  s3 --> s4["7f.4 Object-style slice"]
  s1 --> p9a["9.1.1 and 9.1.2 metamorphic gate, brought forward"]
  p9a --> s5["7f.5 Indirect-call fail-closed"]
  s4 --> s5
  s5 --> s8["7f.6 Probe shapes and opaque report"]
  s8 --> s6["7f.7 Benchmark harness hardening"]
  s6 --> s7["7f.8 Thicker reference app"]
  s7 --> rb["7f.9 Final v1 re-baseline"]
  rb --> p9b["9.1.3 totality fuzzing, 9.3.3 TSAN"]
  p9b --> ph8["Phase 8 starts at 8.0.1"]
```

## Block 7f numbering map

| Item | Step here | Content | Size |
| --- | --- | --- | --- |
| 7f.1 | 1 | Mechanical fixes plus review cosmetics | half a day |
| 7f.2 | 2 | memcpy/memset for freestanding links | half a day |
| 7f.3 | 3 | One annotation spelling (gates the 7c.1 guide) | 1–2 days |
| 7f.4 | 4 | Object-style slice of the flagship | several days |
| 7f.5 | 5 | Close the indirect-call hole, fail closed now | several days |
| 7f.6 | 8 | Unrun probe shapes into the corpus | 1–2 days |
| 7f.7 | 6 | Benchmark harness hardening, no re-record here | 2–3 days |
| 7f.8 | 7 | A thicker reference app | several days |
| 7f.9 | new | Final v1 re-baseline, hands off to 7b.5 post-Phase-8 | half a day |
| 9.1.1, 9.1.2 | 9 (part) | Metamorphic and valid-mutant gates, brought forward | 1–2 days |
| 9.1.3, 9.3.3 | 9 (part) | Totality fuzzing, ThreadSanitizer | 1–2 days |

Phase 8 starts at 8.0.1 only after 7f.5 and 7f.6 are closed and LG-002 and LG-003 have their closing tests.

## 7f.1 · Quick mechanical fixes (half a day)

Small defects that need no design decision. The two confirmed-by-source items are marked.

- [x] **Cohesion script.** Five pipelines in `tests/integration/check_vstd_cohesion.sh` end in `grep -q` under `set -o pipefail`. Replace each with `grep … >/dev/null` or a here-string, as `check_bare_metal_freestanding.sh` already does. *Confirmed in source, 7 Dec: the layer-violation check reads `echo "$trace_out" | grep -E "^.+ " | grep -qE "$forbidden_regex"`. The mechanism is the nasty one: `grep -q` exits at the first match, the upstream grep takes SIGPIPE, pipefail turns 141 into a failed pipeline, and the surrounding `if` reads it as no match. A layer violation at the top of a large trace is silently skipped.*
- [x] **Cohesion self-test.** The injected float lands at the end of the file, where the race cannot occur. Add a second injection at the top of the largest runtime header.
- [x] **Plan dashboard.** The dashboard in plan.md lists 7d.2, 7d.5, 7e.1 and 7e.2 as next although all four are ticked, omits Block 7b, and 7e.6 is ticked although its text says skipped. Bring it in line, or generate it from the checkboxes.
- [x] **Survivor self-diff.** `TestLowLatencyPipeline.cpp` calls `rt_survivor_diff_audit(&base_snap, &base_snap, …)`, a hand-written struct diffed against itself. Diff live `--effects-report` output against a committed baseline, or drop `RT_SURVIVOR_DIFF_OK` from the gate evidence.
- [x] **CI double-run.** The bare-metal gate runs twice in CI, once by glob and once as an explicit step. Keep one.
- [x] **Stage vocabulary pin.** Pin SEMA/AST/CFG/SMT in the dialect spec README; the execution guide's AST|CFG|IR|SMT is wrong.
- [x] **SMT descriptor check.** Confirm `extra_plugin_args: ["--smt-verify"]` in the SMT descriptor of `checks.json` (unverified, fetch truncated).
- [x] **Task 5.4 markdown.** Add the missing closing `**`.

Done when: the cohesion gate fails on a float injected at the top of a large header, and the survivor diff fails on an injected new survivor.

## 7f.2 · memcpy and memset for freestanding links (half a day)

The runtime archive exports only `veriobjc_rt_abi_version` (*confirmed in source, 7 Dec*), so nothing defines the memory routines the compiler may emit calls to. Two low-latency examples already show `memcpy` and `memset` as undefined, and neither is in the bare-metal link.

- [x] Define `memcpy`, `memset`, `memmove` and `memcmp` in `libveriobjc_rt.a`, compiled with `-fno-builtin` so the compiler cannot turn a loop back into a call to itself. Scope `-fno-builtin` to the mem*.c translation units, not the whole archive, so builtins stay available everywhere else.
- [x] Add the four names to `rt/abi/libveriobjc_rt_v1.symbols` and bump `veriobjc_rt_abi_version`, as the file's own rule requires. Note in the commit: this is the first live exercise of the 7d.4 freeze process.
- [x] Remove the four-name exemption from the per-object audit in `check_bare_metal_freestanding.sh`, or keep it only for objects that are then linked.
- [x] Add `pipeline_batch_drain.m` and `pipeline_checkpoint_replay.m` to the bare-metal link set.
- [x] Correct the Phase 7a audit note that calls these symbols compiler intrinsics (new numbered amendment item, not an edit).
- [x] memcpy stays undefined on overlap; memmove handles it. State this in a comment.

### Hosted guards in the two pipeline examples

`pipeline_batch_drain.m` and `pipeline_checkpoint_replay.m` include `<host/batch_worker.h>` / `<host/journal_replay.h>`, which pull hosted `<sched.h>`, `<time.h>` and `<stdio.h>` snprintf. Decision recorded (7 Dec, wave 1 question): guard, but at the shim boundary only.

- [x] First task, the failing test: compile both examples with the exact bare-metal gate flags and show the hosted includes break. Verify whether the gate passes `-ffreestanding` to these translation units; if not, use an explicit build macro defined only by the bare-metal build instead of relying on `__STDC_HOSTED__`.
- [x] One program, two shim sets: the steady and cold vbatch/vjournal paths call only shims (clock read, yield, print, byte sink). Hosted build takes shims from `host/` (sched, time, snprintf); bare-metal build takes them from `sys0/`/`hw/` or trivial stubs. The guard lives in one place at the shim boundary, never inside effect-checked logic.
- [x] Restructure includes so the steady path never includes `host/` at all; `host/` is the hosted-wrapper layer and lower layers must not import it, same rule the cohesion gate enforces.
- [x] Both branches compile in CI: the bare-metal gate compiles the freestanding branch, the normal build compiles the hosted branch. Negative self-test: a hosted include outside the guard must fail the bare-metal gate.
- [x] Assert journal bytes are identical between the two branches. Console output may differ (bare metal has no stdio); the journal is the contract. If the freestanding path changes journaled bytes, the golden journal fixtures are invalid and must be regenerated explicitly.
- [x] State in the gate evidence that the 7f.2 result is link-level: the bare-metal ELF is linked with zero undefined symbols but not executed; goldens still come from the hosted build. Executing on hardware is a possible hw/ follow-up, out of 7f.2 scope.

Done when: both pipeline examples link into the static bare-metal ELF with zero undefined symbols, the audit trifecta runs on the new objects, and the hosted guards pass the negative self-test.

## 7f.3 · One annotation spelling (1–2 days)

The same annotation is written three ways today, and a fourth is under consideration. Decide once, **before 7c.1 fixes how effects attach to types**.

| Spelling | Where it appears | Status |
| --- | --- | --- |
| `@cold` | README and design docs | Conceptual surface syntax; not accepted by the compiler |
| `veriobjc_cold` | Examples and tests | The macro users write |
| `objc_cold` | Plugin, friction log, some examples | The attribute string underneath |
| `[[veriobjc::cold]]` | Nowhere yet | Candidate; needs the spike below |

### Inventory and freeze

- [x] List every annotation with all its spellings, generated from the check catalog where possible.
- [x] Mark annotation spellings Experimental until the decision is made; they sit in the Stable tier today. Caveat: `stability.json` grades per-symbol, so spellings need a new dialect-surface section there, not a shoehorn into the symbol table.

### Spike `[[veriobjc::cold]]` (about an hour)

- [x] Register one C23 spelling in the plugin and try it on a function, a method, an `@interface`, an ivar, a function-pointer typedef and a statement. Record where Clang rejects it.
- [x] Check stock Clang with `-Werror`: an unknown-attribute warning would break the valid-Objective-C corpus gate.
- [x] Check typo detection: Clang drops unknown attributes before the AST, so `[[veriobjc::nolatancy]]` needs `-Werror=unknown-attributes` or equivalent. This is the sharpest trap in the spike.
- [x] Compare the combined form, `[[veriobjc::cold, veriobjc::effect_io]]`, against the macro form for length and readability on real examples. Caveat: tokens macro-expand, strings do not; commas split arguments, so conjuncts become multiple attributes.

### Candidate spellings reviewed 7 Dec (A+ / D / E)

Spike evidence constrains the space: plugin attributes cannot reach C23 type position (7c.1 needs a macro wrapping `[[clang::annotate_type(...)]]` regardless), `@implementation` prefix placement silently drops plugin attributes, only the `annotate(...)` expansion survives stock Clang `-Werror` with zero flags, and macros turn typos into hard parse errors.

- **Option A+ `veriObjC(...)`, recommended.** Same expansion path as the spike's Option A (macros to `annotate(...)`), so it invalidates no spike evidence; 38 chars vs 53 on the hot worker. Unifies the missing `sealed`/`final`/`consumed`/`flat` macros as `veriObjC(sealed)` etc., consolidates the `veriobjc_pre`/`vcontract_pre` duplicate aliases, and is the only candidate that serves 7c.1's type position cleanly. Caveats: mixed-case macro differs from `veriobjc_*` by capitalization only, so the one-family rule must be explicit; trailing placement on ObjC methods.
- **Option D `$(...)`: rejected, no spike.** Nonstandard lexer feature, target-dependent default (probe `-fdollars-in-identifiers` per target before ever revisiting; Darwin likely kills it), collides with make/shell in docs, buys 6 characters.
- **Option E lexer rewrite to `@cold`: most readable, structurally rejected, no spike.** Raw `.m` files using `@cold` are syntax errors under stock Clang, breaking ban-corpus Direction 1 and the "stock Objective-C plus a library" claim. The token-rewriting pre-pass, ObjC keyword whitelist, and `#line`-preserving hoisting add a second hand-built silent-drop surface, the exact failure class the spike exists to exclude. The doc-syntax goal is already served by the legend in decision row 2.

Spike verdict: adopt A+ as the canonical code spelling; keep `@cold` in prose via the legend; fold `sealed`/`final`/`consumed`/`flat` into `veriObjC(...)`; keep flat `veriobjc_*` macros as deprecated aliases during the sweep, then retire them.

### A+ confirmation spike (small, before the sweep)

- [x] Variadic expansion of N tokens to N concatenated `annotate(...)` attributes; verify two `AnnotateAttr`s on the AST for `veriObjC(cold, effect_io, effect_blocking)`, with the plugin and under stock Clang `-Werror`.
- [x] Trailing placement on methods in both `@interface` and `@implementation`; confirm attachment in both and record trailing-only as the method rule.
- [x] Prefix placement on an `@implementation` method: confirm the GNU-attribute form fails loud rather than silently; make it a checked fact.
- [x] String contracts: pick one form (`veriObjC(pre("…"), post("…"))` nested functional tokens inside `veriObjC(...)`), kill both legacy aliases (`veriobjc_pre`/`post` and `vcontract_pre`/`post`).
- [x] 7c.1 proving ground: `veriObjC(fn_effect(...))` wrapping `[[clang::annotate_type(...)]]` on a function-pointer typedef (private `_VERIOBJC_*` plumbing only), which no plugin spelling can do.
- [x] clangd probe on all of the above; ban-corpus Direction 1 unchanged.

### Decide and apply

- [x] Choose one spelling for code: adopt `Option A+: veriObjC(...)` (with nested `pre("...")`/`post("...")`, unified `veriObjC(fn_effect(...))`, and `vconstexpr`/`vtrait` declaration keywords routing through `veriObjC(...)`). Record the decision and the spike results ([`docs/annotation-spelling-inventory-and-spike.md`](./docs/annotation-spelling-inventory-and-spike.md)).
- [x] Add two rows to the decision table so the whole bundle dies at once: keep `@`-notation in prose via an explicit conceptual legend, and fold `sealed`/`final`/`consumed`/`flat` into `veriObjC(...)`.
- [x] Make docs and code agree: added conceptual-syntax + trailing ObjC method-placement legends to `README.md`, `docs/spec/dialect-v0/README.md`, and `examples/README.md`.
- [x] Sweep examples, tests, diagnostics text and the friction log to the chosen spelling. Log the decision as the `LG-009` addendum in [`docs/veriobjc-lowlatency-frictions.md`](./docs/veriobjc-lowlatency-frictions.md).
- [x] Add a gate that fails on any non-canonical spelling outside the runtime headers (`VOBJC-META-013` in `docs/spec/dialect-v0/checks.json`, rejecting both non-canonical `objc_*`/`annotate(...)` spellings outside `rt/` and direct `_VERIOBJC_*` private plumbing everywhere).

Done when: one spelling appears in code and docs, and a gate keeps it that way. **This step gates the 7c.1 guide: no guide is written until the decision is recorded.**

## 7f.4 · Object-style slice of the flagship (several days)

The examples read as C with macros. This step rewrites one slice of the flagship with classes to find out whether the object model earns its place. The tasks live in **veriObjC — object-style examples plan** (separate document).

- [x] Step 0 there: check that effect checks follow sealed dispatch (`VOBJC-DYN-019` override restatement + `VOBJC-MEM-031` closed-world `@sealed` message-send effect verification, `LG-010`). Do this even if the rest waits; step 7f.5 needs the answer.
- [x] Step 1 there: Pollable as a sealed hierarchy (`HftPollable` + 3 `veriObjC(sealed, final)` subclasses + `@final` `HftPollableRunloop` & `HftFeedPipeline` in `examples/lowlatency/feed_book_pipeline_oo.h` & `pipeline_oo.m`; bit-exact replay of `fixtures/journal_v1/accept/hft_pipeline_v1{,_ckpt,_state}.bin`).
- [x] Step 2 there: OrderBook as a `@final` class (`HftOrderBook`) that owns its capacity rule (`@private` `vblocklist`, `vresult` on `add`, pre-journal capacity check, checked `vjournal_*` returns, shared `HFT_OO_MAX_ORDERS = 64` + fail-closed V1 compat snapshot, 9-order + 65th-order full-book + journal-saturation tests).
- [x] Step 3 there: compare the object version against the callback version (`--effects-report`, `llvm-objdump -d`, `nm`, bare-metal freestanding link in `check_bare_metal_freestanding.sh`, line/context-pointer/`void *` counts, cold-read critique, and `LG-011`/`LG-012` friction entries in [`docs/phase-7f4-object-vs-callback-comparison.md`](./docs/phase-7f4-object-vs-callback-comparison.md), linked from [`docs/phase-7b-gate-evidence.md`](./docs/phase-7b-gate-evidence.md) §5).
- [x] Step 4 there: decide and record the outcome (struct-vs-class house idiom in `examples/README.md`, `7f.5`/`7c.1` still required for remaining C function-pointer callbacks `LG-002`/`LG-003`, ranked conversion list + `examples/batch_cold_drain.m` converted to `@final` `AuditLogBatchCoordinator`, and `"one object-style workload"` added to `Stable` entry criteria in `docs/stability.md` §4).

Done when: the object-style plan's step 4 decision is linked from plan.md.

## 7f.5 · Close the indirect-call hole (several days)

Any call with no direct callee gets no effect check and no escape check. The runloop, batch, replay and clock hooks are all function-pointer callbacks, so the zero-survivor result on the flagship's hot path covers direct calls only. The friction log has this open as LG-002 and LG-003.

### Fail closed now

Independent of 7f.4. Start it in parallel if capacity allows.

- [x] Effect check: reject a call through an unannotated function-pointer type inside `veriobjc_nolatency` or `veriobjc_pure` code (`VOBJC-META-014`, landed in `7c.1`). The zero-DSP check already treats opaque callees this way.
- [x] Escape check: reject a scope-rooted reference passed to an indirect call (`VOBJC-MEM-034` in `compiler/src/CfgDataflowChecks.cpp`), as is already done for bodyless externs.
- [x] Add a negative test and a valid twin for each (`test_banned_fn_effect_unqualified_indirect_call.m` / `test_valid_fn_effect_subtyping.m`, `test_banned_escape_via_indirect_call.m` / `test_valid_indirect_call_non_stack_args.m`, plus `valid_objc_unqualified_indirect_call_in_nolatency.m` & `valid_objc_escape_via_indirect_call.m`).
- [x] Annotate the flagship's own callbacks; `hft_vclock_read_cb_` annotated `veriObjC(pure, nolatency)` and `hft_cold_audit_handler_` / `hft_oo_cold_audit_handler_` / replay step adapters annotated cleanly (`7c.1`).

### Choose the lasting fix

- [x] Using the 7f.4 result, decide per callback family: complementary `@sealed` classes (`VClock`, `HftPollable` / `<vstd/clock_sealed.h>`, `<vstd/runloop_sealed.h>`) for object-style modules + `7c.1` `veriObjC(fn_effect(...))` function-pointer types for C/dual-mode callback headers (`docs/phase-7f4-object-vs-callback-comparison.md` §4).
- [x] Close LG-002 and LG-003 in `docs/veriobjc-lowlatency-frictions.md` with the tests that prove it.

### Reconcile the Stable tier

- [x] `runloop.h`, `batch.h` and the other callback-bearing headers are Stable, and the entry rule in `docs/stability.md` reads "with zero open soundness defects". Closed `LG-001`..`LG-004` first via `7c.1` + `7c.2` + `7f.5` (`VOBJC-MEM-034`) so zero `Stable` headers required demotion (`docs/stability.md` §6).
- [x] State in `docs/stability.md` whether an open friction-log entry blocks graduation (`docs/stability.md` §4 Friction-Log Graduation & Demotion Rule: soundness-class `LG-*` entries strictly block graduation; fail-closed ergonomic/optimization entries do not).

Done when: an effectful callee reached through a function pointer is rejected in steady code, and no Stable header has an open soundness entry against it.

## Brought forward · 9.1.1 and 9.1.2 (1–2 days)

Run these in front of 7f.6. They are the mechanical verifier for the order-dependence that 7f.6 found by reading.

- [x] **9.1.1, valid-mutant gate.** Behaviour-preserving rewrites must not change a verdict (`scripts/check_valid_mutants.py`, CTest `valid_mutants_tests`).
- [x] **9.1.2, metamorphic gate.** Reorderings must not change a verdict (`scripts/check_metamorphic_differential.py`, CTest `metamorphic_differential_tests`; surfaced and closed `9.1.2a`–`9.1.2c` ahead of `7c.1`/`7f.6`).

Done when: both gates run in CI.

## 7f.6 · Unrun probe shapes into the corpus (1–2 days)

Three shapes came out of reading the plugin source and were never run. Each needs a negative test and a valid twin; fix the plugin wherever a negative is accepted. Run back-to-back with 7f.5: same code area, same test machinery.

- [x] **Recursive helpers.** The helper summary returns empty on a recursion cut and the empty result is cached. Test two mutually recursive helpers where one stores its parameter in a global, called in both orders, with an unrelated earlier caller. The verdict must not depend on order. *This is the scariest shape in the plan: a verdict that depends on call order is nondeterminism in the verifier itself.* *(Closed via monotone SCC fixpoint `getCallableParamSummary`: `test_banned_escape_recursive_helpers.m`, `valid_objc_escape_recursive_helpers.m`, `test_valid_probe_shapes_7f6.m`.)*
- [x] **Array-element alias.** The move analysis has no model for `arr[i]`. Test: store a pointer in an array slot, move the original, then use it through the slot. *(Closed in `CfgDataflowChecks.cpp`: `test_banned_use_after_move_array_slot.m`, `valid_objc_use_after_move_array_slot.m`.)*
- [x] **Constructor exception.** The cast ban allows `veriobjc_sealed_alloc`, and its size check passes when the size argument is not `sizeof(T)`. Test a literal size, a `sizeof` of the wrong class, and a mismatched tag. *(Closed fail-closed in `AstBanChecks.cpp`: `test_banned_sealed_alloc_bad_size_or_tag.m`, `valid_objc_sealed_alloc_bad_size_or_tag.m`.)*
- [x] **Indirect-call escape.** Pass a scoped reference to a function pointer that stores it in a global. 7f.5 should make this fail. *(Closed by `VOBJC-MEM-034` in `7f.5` + extended to un-scoped `veriobjc_stack_alloc` refs in `7f.6`: `test_banned_escape_via_indirect_call.m`, `valid_objc_escape_via_indirect_call.m`.)*
- [x] **Guard clauses (LG-005).** The lexical IfStmt check in `ProvenOkVars` rejects idiomatic guard clauses. Add the shape and the CFG-dominance fix candidate to the list. *(Closed via `clang::CFG` set-intersection dominance `verifyVResultDominanceCFG` in `ContainerChecks.cpp`, plus `LG-011`/`LG-012`/`LG-018`.)*
- [x] **Visible debt.** Consider an `--opaque-report` that lists every construct an analysis skipped, gated at zero in steady code. This converts "zero survivors" into the honest claim "zero unanalyzed constructs on this path", which is the metric the Stable tier should claim. *(Implemented `--opaque-report` in `PluginMain.cpp`, `AstBanChecks.cpp`, and `veriobjc-cc`, gated at `Opaque: 0 (fully-analyzed)` across flagship steady methods in `run_examples_smoke_test.sh`.)*

Done when: every shape above is in the plugin suite with the verdict it should have, and each fix was proven by the 9.1.1/9.1.2 gates.

## 7f.6b · Header-closed multi-TU `@sealed` / `@final` lowering (`LG-016`, 13 Dec amendment)

- [x] **Same-`FileID` `@sealed` family check (`VOBJC-META-017`).** Every `@interface` whose transitive superclass chain reaches a `@sealed` root must appear in the same `FileID` as the root's `@interface` (rejecting out-of-header `.h` subclasses, TU-local `.m` subclasses of header-defined `@sealed` bases, and chained out-of-header `@sealed` subclasses). Methodless `vgeneric` markers (`VVectorItem`) are exempted solely by **compiler-derived** zero-method detection across the hierarchy (adding any method pulls the hierarchy under the same-`FileID` rule automatically).
- [x] **Multi-TU LLVM IR lowering & flagship split.** Consolidate `HftPollable` `@interface`s into `HftPollable.h`, add `VStepClock` to `<vstd/clock_sealed.h>`, delete `examples/lowlatency/classes/hft_oo_unity.m`, promote `@sealed`/`@final` `_i_*`/`_c_*` bodies to `ExternalLinkage`, synthesize `LinkOnceODRLinkage` `__veriobjc_dispatch_<Base>__<sel>` from the AST hierarchy, flip `lg016_multi_tu_sealed` green, and compile all 10 `classes/Hft*.m` files as separate `.o` TUs.

## 7f.7 · Benchmark harness hardening (2–3 days)

Several gates in the Phase 7b evidence cannot fail as written, and the Stable promotions lean on that evidence. **No re-record happens in this step**; the single re-baseline is 7f.9.

- [x] **False sharing.** `examples/lowlatency/false_sharing_bench.m` walks its four lanes in one loop on one thread, so it cannot show false sharing; padded and unpadded p50 are 38,756 and 38,766 cycles. Run the lanes on separate pinned threads started together, for long enough to overlap, or rename it a layout check. *(Upgraded `false_sharing_bench.m` onto 4 concurrent threads synchronized via `rt_bench_run_contended_lanes` atomic spin-barrier epochs.)*
- [x] **Sample counts.** Sixteen trials make p99 and p99.9 both the slowest run, and every fixture row has the two equal. Collect at least 1,000 samples for p99 and 10,000 for p99.9, or drop the columns that cannot be computed. *(Enforced `RT_BENCH_MIN_SAMPLES_P99 = 1000` and `RT_BENCH_MIN_SAMPLES_P999 = 10000` fail-closed in `rt_bench_compute_cpu_stats` & `rt_bench_validate_cpu_record`, omitting `p999=` when `< 10,000` samples.)*
- [x] **Budgets.** A 50,000,000-cycle ceiling guards a p50 of about 38,756. Derive each budget from the measurement plus a stated noise band. *(Implemented `rt_latency_derive_cpu_budget` + `rt_latency_gate_check_cpu` rejecting ungrounded ceilings with `RT_LATENCY_GATE_UNGROUNDED_BUDGET`.)*
- [x] **CI metric.** Shared runners are too noisy for tight cycle budgets. Gate CI on something deterministic: derive instruction counts from `llvm-objdump -d` of the hot loop, fully deterministic, and keep cycle numbers as recorded-only from a named quiet machine. *(Implemented `scripts/check_hotloop_insn_budget.py` + `fixtures/hotloop_insn_budget_v1.json` + CTest `hotloop_insn_budget_tests`.)*
- [x] **Provenance.** Record CPU model, machine or VM, core isolation, sample count and date in `fixtures/bench_7b3_lowlatency_v1.txt`. Drop filler fields such as `dsp_mode` for CPU benchmarks. *(Implemented `rt_bench_cpu_provenance` & `rt_bench_cpu_record` validation/formatting without `dsp_mode`/`dollar_cents`, ready for single re-record in `7f.9`.)*
- [x] **Reproducer.** Commit the program and command that produce the `lowlatency_7b_hft_pipeline_8step_v1` row; no file read in the review contains it. *(Committed `examples/lowlatency/hft_pipeline_bench.m` with build & `--samples-10k --print-record` invocation.)*
- [x] **Self-tests.** Each gate gets a negative self-test that injects a regression and sees the gate fail. *(Verified in `TestBenchHarness.cpp`, `TestLatencyBudgetGate.cpp`, inside the 3 benchmark binaries, and via `check_hotloop_insn_budget.py --self-test`.)*

Done when: every gate above can fail, demonstrated by its injected-regression test.

## 7f.8 · A thicker reference app (several days)

The flagship is the dogfooding evidence for the Stable tier, and it is thinner than "HFT feed handler" suggests: its feed is six struct literals, and nothing parses bytes. This step makes the 7b v1 evidence effectively v1.5.

- [x] **Parse bytes.** Replace the fixed-struct decoder input with a byte buffer: length and type fields, endianness, bounds checks. Add negative tests for truncated, oversized and unknown-type frames.
- [x] **A real feed.** Generate a deterministic, seeded feed of thousands of messages, including cancels of unknown orders, duplicate ids and bursts that fill the book.
- [x] **Capacity behaviour.** Covered by step 2 of the object-style plan; confirm the nine-order test runs against the larger feed too.
- [x] **Re-run the evidence.** Regenerate the golden journal fixtures and the Phase 7b gate evidence on the thicker app. Keep the old goldens in the tree until the new ones pass bit-exact.
- [x] **Revisit the promotions.** Check each header promoted on the 7b evidence against the new results.

Done when: the reference run decodes bytes, processes at least 1,000 messages, and replays bit-exact. *(13 Dec decision: upgrade `pipeline_oo.m`/`Hft*`, retire `feed_book_pipeline_compat_v1.h` in its own commit with a CI grep guard once new goldens pass bit-exact, freeze `pipeline.m` as the C-callback-surface canary, and freeze `docs/phase-7f4-object-vs-callback-comparison.md` as `v1-vs-v1`.)*

## 7f.9 · Final v1 re-baseline (half a day)

The single re-record. One recording, after the app and the compiler are final, feeding both the Phase 8 comparison and the 7b.5 v2 hand-off. *(13 Dec decision: ship `scripts/record_bench_v1.sh`; container/VM runs write `fixtures/bench_7b3_lowlatency_v1_vm_provisional.txt` with `recorded-only` cycles and `core_isolation=none`, reserving `fixtures/bench_7b3_lowlatency_v1.txt` for an isolated bare-metal run; only deterministic `llvm-objdump -d` instruction counts may be cited until bare-metal supersedes the provisional file.)*

- [x] Re-record `bench_7b3_lowlatency_v1` under the 7f.7 harness rules on the named quiet machine *(recorded provisional VM/container `10,000`-sample `fixtures/bench_7b3_lowlatency_v1_vm_provisional.txt` via `scripts/record_bench_v1.sh` per 13 Dec `Decision A3`)*.
- [x] Verify the fixtures satisfy every 7f.7 gate and its self-test.
- [x] Link the recording from plan.md as the pre-Phase-8 baseline.

Done when: 7b.5 v2 post-Phase-8 has an honest baseline to compare against.

## Remaining Phase 9 parts, then Phase 8

- [x] **9.1.3, totality fuzzing.** Every input ends in accept or diagnose, never a crash or hang.
- [x] **9.3.3, ThreadSanitizer.** Run it on the existing pthread tests for `batch.h` and `partition.h`.
- [ ] Start Phase 8 at 8.0.1 only after 7f.5 and 7f.6 are closed *(paused for maintainer review after `7f.9` + documentation sweep)*.

Done when: the gates run in CI, and Phase 8 starts with LG-002 and LG-003 closed.

## How far to trust the findings

The findings behind 7f.1–7f.8 come from reading 19 files and pages on 6 December; nothing was built or run. Treat each as a claim to reproduce first. A second review pass on 7 December read the live repo and confirmed the two items marked above.

- **Confirmed by running:** only the pipefail with `grep -q` behaviour, reproduced locally on the idiom, not on the repo's script.
- **Confirmed by reading the live repo, 7 Dec:** the cohesion script's `grep -q`-under-pipefail idiom in the layer-violation check; the symbols file exporting only `veriobjc_rt_abi_version`.
- **Read from source, quoted lines:** the benchmark constants, the survivor self-diff, the callback registrations.
- **Inferred from reading:** the ninth-order behaviour, the recursive-helper cache, the array-alias gap, the constructor size check.
- **Not looked at:** the internals of the new vstd and sys0 headers, veriobjc-cc, the SMT verifier, the Phase 8 design, the commit history.

The first task in each step is therefore to write the failing test that shows the problem.

