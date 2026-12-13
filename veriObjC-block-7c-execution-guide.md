# veriObjC — Block 7c execution guide (7c.1 + 7c.2)

Dec 11, 2026 · @tcmak

**Authority:** `plan.md` §7c and [`docs/phase-7c-justification-memo.md`](./docs/phase-7c-justification-memo.md) (verdicts `promote` for 7c.1 and 7c.2; 7c.3 and 7c.4 remain deferred with recorded revisit conditions). **Division of labor:** plan.md tracks; this guide specifies how. **Trigger status:** both memo preconditions are now met — the substrate grades are `>= Stable` (7d.2, 7b.4) and the annotation spelling decision is recorded (7f.3, LG-009 closed on `veriObjC(...)`).

## What changed since the memo was written

The guide inherits three facts the memo could not know:

1. **The canonical surface is `veriObjC(...)`.** The 7f.3 spike proved the macro expands to `__attribute__((annotate("objc_...")))` per token (space-concatenated, no outer wrapper) and, for C23 type position, to `[[clang::annotate_type(...)]]` via nested `veriObjC(fn_effect(...))`. Plugin `ParsedAttrInfo` cannot reach type position (no `handleTypeAttribute`); the wrapper macro is the only route. Typos inside `fn_effect(...)` fail hard even under `-w`.
2. **The flagship already eliminated its steady-path tick callbacks** via Experimental `<vstd/clock_sealed.h>` and `<vstd/runloop_sealed.h>` (LG-018, 7f.4-r2.5/r2.9). LG-002/LG-003 survive at the kit level: `vrunloop_poll_fn` (in `<vstd/runloop.h>`), `sys0_tick_source_fn` (`<sys0/time.h>`), `vbatch_handler_fn` / `vbatch_cold_wait_fn` (`<vstd/batch.h>`), and `rt_journal_replay_step_fn` (`<host/journal_replay.h>`).
3. **New checker machinery exists**: VOBJC-MEM-031 (sealed dispatch effects), VOBJC-DYN-019 (override restatement), VOBJC-META-013 (macro allowlist). This guide's checks must compose with them, not duplicate them.

## Part 0 · Preconditions and ordering (check before starting)

- [x] 7f.3 complete: canonical `veriObjC(...)` spelling, `dialect_surface` grades, VOBJC-META-013 gate in CI. *(Done, e356cc56.)*
- [x] **9.1.1 and 9.1.2 (valid-mutant, metamorphic) run in CI before any checker edit in this guide.** Every 7c.1/7c.2 checker fix must be proven by the metamorphic gate, per the standing amendment. If they are not in CI yet, they come first.
- [x] **7f.5 mapping acknowledged** (see §1.7): 7f.5's fail-closed indirect-call effect check is *implemented by* this guide's Task 1.4, not separately. 7f.5's escape check and Stable-tier reconciliation stay outside this guide.
- [x] **7f.7/7f.9 evidence debt noted:** 7c.2's Stable-promotion claim may not quote cycle numbers from the un-hardened harness. Gate evidence cites the 7f.9 re-record or defers the numeric claim.
- [x] Friction log row numbers LG-001, LG-002, LG-003, LG-004 are the closure targets; record each closure in `docs/veriobjc-lowlatency-frictions.md` with the closing test.

### Part 0 addendum (Dec 11): the three declaration-order blockers 9.1.2 surfaced

9.1.2 Half A (top-level C function reversal with forward prototypes, 15/73 red) found three genuine pre-existing compiler bugs. Per the standing rule, they are blockers that must land Red→Green before this guide's checker edits, numbered under 9.1.2 (new plan items, completed records untouched). Verified against the live tree: `hasVeriObjCAnnotation` and `hasExplicitVeriObjCAnnotation` (`VeriObjCVisitor.h`) both walk `D->specific_attrs<AnnotateAttr>()` on a single Decl with no `redecls()` walk.

- [x] **9.1.2a · redecls merge.** Effect/guarantee/annotation lookups on callees must consider **all** redecls, fail closed: effects = union across redecls, guarantees = intersection. Closes the @cold/effect quarantine bypass via unannotated forward prototype (`getDirectCallee()` resolves to the prototype while `hasBody()` sees the definition). An annotation-mismatch-across-redecls diagnostic is optional tightening, not a blocker. *(Red: `3a49f49`, Green: `eb82c65`.)*
- [x] **9.1.2b · whole-TU checking phase.** Move read-only AST/CFG checking to `HandleTranslationUnit`; keep pre-IR AST lowerings at `HandleTopLevelDecl`. Closes order-dependent FFI false positives (9 valid examples hit VOBJC-MEM-008) and the 3 drifted VOBJC-MEM-001 escape negatives. Tests asserting the drifted substrings are realigned to the spec-correct ids (correcting the test to spec, not weakening). Re-run the audit trifecta after: diagnostic emission order may shift. *(Red: `b337ac1`, Green: `3ee0438`.)*
- [x] **9.1.2c · vconstexpr position-independence rule (language decision, locked):** vconstexpr checking is whole-TU and definition-position-independent. (1) Every `vconstexpr` call is fuel-checked in the `HandleTranslationUnit` pass with the full TU visible; a definition below the call site is fine, forward prototypes work. (2) A call to a `vconstexpr` function whose body is absent from the TU (bare extern prototype, missing include) is rejected, fail closed (`VOBJC-META-016`, leaving `VOBJC-META-014`/`015` free for Part 1) — the HW-004 "statically visible callee bodies" principle applied at the META tier. (3) Fuel verdicts depend only on the (callee, constant arguments) pair, never on the call's position relative to the definition. *Rejecting forward-prototype calls outright is explicitly ruled out: it is order-dependent, so the metamorphic reversal would flip valid programs to rejected and 9.1.2 would stay red by the rule itself.* Red tests: (i) fuel-exhausting vconstexpr called through a forward prototype, body below → must be rejected (the current silent hole); (ii) vconstexpr prototype with no body in the TU → rejected; (iii) valid prototype-then-definition twin compiles with the check provably run (pair with (i) in the same shape as the positive control). *(Red: `231d865`, Green: `8a4f1f5`.)*
- [x] Land order: 9.1.2a → 9.1.2b → re-run the 15 red cases after each → 9.1.2c (its evaluator runs in the phase 9.1.2b creates) → 9.1.2 green in CI → only then Part 1.

## Part 1 · 7c.1 Effect-carrying function types

**Goal (memo §2.1):** registering an `@io` or `@cold` callback into `vrunloop_register`, `sys0_virtual_clock`, `vbatch_cold_drain_batch` or the journal replayer fails at compile time, by ordinary type compatibility, with zero runtime representation overhead. This closes LG-002 and LG-003.

### 1.0 Design decisions (lock before coding)

| Decision | Choice | Rationale |
| --- | --- | --- |
| Surface spelling | `veriObjC(fn_effect(e1, e2, …))` in C23 type position; `veriObjC_fn_effect` stays private (`_VERIOBJC_ATTR_*` level) | One user-facing macro family, per the 7f.3 decision; nested functional tokens protect inner commas |
| Qualified vocabulary | **Eight tokens in two polarities** (refined against `rt/include/veriobjc_runtime.h` `_VERIOBJC_TY_*`, 7f.3): *guarantees* `nolatency`, `pure` (upper bounds; `pure ⇒ nolatency`), and *permissions* `cold`, `effect_alloc`, `effect_io`, `effect_blocking`, `effect_fence`, `effect_shared_retain`. `export` is excluded: FFI linkage, not a call effect | A single undifferentiated effect set gets subtyping wrong in both directions (see next row) |
| Representation | **Already live from 7f.3**: `veriObjC(fn_effect(...))` expands to space-concatenated per-token `[[clang::annotate_type("objc_cold")]]`-style attributes on the `AttributedType` chain; the plugin reads individual `AnnotateTypeAttr` nodes, no payload string splitting | Task 1.2 shrinks to classification, not parsing |
| Subtyping rule (split polarity) | Converting a function `F` to a qualified fn-pointer type `T` requires **both** `permissions(F) ⊆ permissions(T)` **and** `guarantees(F) ⊇ guarantees(T)`. An unannotated `F` (unknown effects, no guarantees) is **rejected** | Guarantees flow contravariantly (a `pure` function converts to `fn_effect(nolatency)`), permissions flow covariantly (a `nolatency` handler converts to `fn_effect(cold, effect_io, effect_blocking)` because a permissive type demands nothing). The naive single-set rule rejects the first and unsoundly accepts the second |
| Call rule | Calling through a qualified fn-pointer contributes `permissions(T)` to the caller's effect exposure and consumes `guarantees(T)` against the caller's context constraints; calling through an **unqualified** fn-pointer type inside `nolatency`/`pure` code is rejected outright (this is 7f.5's fail-closed rule) | Memo's "type-safe by construction" plus the conservative fallback |
| New check ids | Propose `VOBJC-META-014` (unqualified indirect call in constrained context), `VOBJC-META-015` (effect-set mismatch at conversion/registration), `VOBJC-MEM-032` reserved for Part 2's cap seal; confirm numbering against the `7d.1` registry before commit | Registry is normative; this guide proposes |

### 1.1 Red: failing tests first

- [x] Negative: a `veriObjC(cold, effect_io)` function converted to a `fn_effect(nolatency)` typedef is rejected (`VOBJC-META-015`).
- [x] Negative: a `veriObjC(nolatency)` function converted to `fn_effect(pure, nolatency)` is rejected (guarantee direction: the function promises less than the type demands).
- [x] Negative: an unannotated function converted to any qualified fn-pointer type is rejected (fail-closed conversion).
- [x] Valid twin: a `veriObjC(pure, nolatency)` function converts to `fn_effect(nolatency)` (guarantee direction, the case a naive single-set rule wrongly rejects).
- [x] Valid twin: a `veriObjC(nolatency)` handler converts to `fn_effect(cold, effect_io, effect_blocking)` (permission direction: a permissive type demands nothing).
- [x] Negative: calling through an unqualified fn-pointer typedef inside `veriObjC(nolatency)` code is rejected (`VOBJC-META-014`).
- [x] Negative: registering a `@blocking` callback through `vbatch_cold_drain_batch`'s `vbatch_cold_wait_fn` from steady context is rejected at the registration site.
- [x] Valid twins for each: correctly qualified typedefs and callbacks compile under `-Werror` on stock Clang (macro path only, no plugin) *and* under `veriobjc-cc` with the plugin.

### 1.2 Type plumbing

- [x] Classification, not parsing: walk the existing per-token `AnnotateTypeAttr` nodes on the `AttributedType` chain (landed in 7f.3) and classify each token into the guarantee mask or the permission mask; unknown or malformed tokens fail hard (typo = compile error, per the 7f.3 finding).
- [x] Helpers: `effectsAndGuaranteesFromPointee(QualType)` returning both masks, or "unqualified".
- [x] Check-id confirmation from the registry: `VOBJC-META-014`, `VOBJC-META-015` (Part 1) and `VOBJC-MEM-032`, `VOBJC-MEM-033` (Part 2) are the exact next unused ids in `checks.json` — no renumbering needed.
- [x] Note for the corpus: `__has_c_attribute` does not see plugin attributes; the header macros must not conditionalize on it (7f.3 spike §2.2). GNU `__has_attribute(objc_cold)` is the only working probe and stays unused in headers.

### 1.3 Indirect-call effect checking (closes the LG-002/LG-003 mechanism)

- [x] Extend `inspectCallSiteEffects` (`AstBanChecks.cpp`): for a `CallExpr` whose callee is not `getDirectCallee()`-resolvable, resolve the pointee's declared effect set and check it exactly as a direct callee's summary.
- [x] Keep the direct-callee path byte-identical in behavior: the 9.1.1/9.1.2 gates plus the existing suite prove no regression on direct calls.

### 1.4 Registration/conversion compatibility

- [x] On implicit function-to-pointer and pointer-to-pointer conversions, check the subtyping rule of §1.0. This is the check that fires at `vrunloop_register`, `sys0_virtual_clock` binding, `vbatch_exchange_init`/`submit`, and the replayer step registration.
- [x] Interaction with VOBJC-MEM-031/DYN-019: sealed-dispatch methods keep their existing path; a method reference converted to a qualified fn-pointer goes through the same rule (its effects from its `veriObjC(...)` annotations).

### 1.5 Kit migration (qualified by invocation context, not by header)

- [x] `<vstd/runloop.h>`: `vrunloop_poll_fn` gains `fn_effect(nolatency)`; registration sites updated; the `vrunloop_def` contract scorecard wording updated to type-level enforcement.
- [x] `<sys0/time.h>`: `sys0_tick_source_fn` gains `fn_effect(nolatency)`; the wall-clock cold callback keeps its own cold-qualified typedef for cold contexts.
- [x] `<vstd/timer.h>`: `vtimer_tick_source_fn` gains `fn_effect(nolatency)`.
- [x] `<vstd/batch.h>`: `vbatch_cold_wait_fn` gains `fn_effect(cold, effect_io, effect_blocking)`; **`vbatch_handler_fn` gains `fn_effect(cold, effect_io, effect_blocking)` too** — it is invoked inside the `cold`/`io`/`blocking` drain worker, so its type must *permit* persistence work; qualifying it `nolatency` would forbid the cold handlers it exists to run. Under the split subtyping rule, `pure`/`nolatency` handlers still convert to it cleanly.
- [x] `<host/journal_replay.h>`: `rt_journal_replay_step_fn` gains its replay effect set, and `examples/lowlatency/pipeline_platform_shims.h`'s `hft_shim_replay_step_fn` gains `fn_effect(cold, effect_io)`.
- [x] Flagship and examples: concrete callbacks already annotated keep compiling; delete now-redundant workarounds only where the type makes them provably redundant.
- [x] `<vstd/clock_sealed.h>` / `<vstd/runloop_sealed.h>` (Experimental, LG-018) stay: sealed classes and effect types are complementary; record the per-family outcome in 7f.5's lasting-fix decision.

### 1.6 Governance artifacts

- [x] `checks.json` descriptors for the new ids: enforcement stage `SEMA`, exact diagnostic substrings, negative plugin tests, stock-ObjC corpus twins.
- [x] VOBJC-META-012 canonical-suggestion strings updated to `veriObjC(fn_effect(...))` spellings.
- [x] `stability.json`: new check grades start `Experimental`; the four kit typedefs' effect qualifiers graded in `dialect_surface`.
- [x] Friction log: LG-002 and LG-003 closed with the closing tests; LG-004 note that the type half is done (module half is Part 2).

### 1.7 Mapping to 7f.5 (avoid double implementation)

| 7f.5 task | Disposition |
| --- | --- |
| Reject unannotated fn-pointer callees in nolatency/pure code | Implemented here (§1.0 call rule, §1.3); 7f.5 verifies and closes LG-002 |
| Escape check: scope-rooted reference through indirect call | **Not** subsumed; stays in 7f.5 (orthogonal: lifetime, not effects) |
| Annotate flagship callbacks | Done by the sealed headers for clock/runloop; remaining batch/replay callbacks qualified here |
| Close LG-002/LG-003 with tests | Joint: §1.1/§1.4 tests are the closing tests; 7f.5 records them |
| Stable-tier reconciliation | Stays in 7f.5: demote callback-bearing Stable headers or close entries before any promotion claims |

**Done when (Part 1):** registering a non-conforming callback at any of the four kit boundaries fails at compile time on both stock-Clang (macro) and plugin builds; an unqualified indirect call in `nolatency`/`pure` code fails; LG-002/LG-003 closed with tests; 100% coverage on the new checker paths; and `llvm-objdump -d` of the flagship hot loop is byte-identical before/after (the types are metadata only).

## Part 2 · 7c.2 `@steady` module gate + opaque-capability seal

**Goal (memo §2.2):** turn the boot → steady barrier into a closed-world compile-time guarantee: (a) a module-level steady region in which every function is steady-safe by construction (LG-004), and (b) static rejection of forged opaque capabilities via aggregate `InitListExpr` outside `sys0/` runtime headers (LG-001's static half, retiring the runtime `SYS0_CAP_BOOT_SEAL` dependence where the compiler now covers it).

### 2.0 Design decisions (RESOLVED — see [`docs/steady-region-gate-spike.md`](./docs/steady-region-gate-spike.md))

| Decision | Locked Choice | Rationale |
| --- | --- | --- |
| Gate shape | **`veriObjC(steady_begin);` / `veriObjC(steady_end);`** (`typedef` region markers inside canonical `veriObjC(...)`) | Raw `#pragma veriobjc steady begin/end` fails `-Werror,-Wunknown-pragmas` in `clangd-23` (with CMake `-Wall -Werror`) and in `9.1.2`'s stock-Clang `-Wall -Werror` differential gate, and silently no-ops on typos under `-w`. `veriObjC(steady_begin)`/`veriObjC(steady_end)` uses the single `7f.3` surface, works multi-region & inside `@implementation`, closes per-`FileID` (never leaks across `#include`), and fails hard on typos even under `-w` |
| Steady-safe definition | Any function or ObjC method **defined** in a steady region must declare no `cold`, `effect_io`, `effect_blocking`, `effect_alloc`, or `effect_shared_retain` (directly or transitively through direct callees, `7c.1` indirect `fn_effect` pointers, and closed-world `@sealed` `ObjCMessageExpr` targets), failing closed on unannotated externals and unqualified indirect calls (`VOBJC-MEM-033`) | Matches the memo's closed-world phrasing; composes with `7c.1` (`VOBJC-META-014`/`015`) and `7f.4` (`VOBJC-MEM-031`) without silently skipping ObjC method callees |
| Static-global & external-global rule | Reject all mutable non-capability `static` globals and function-local `static`s declared inside steady regions **and** references (`DeclRefExpr`) from steady-region bodies to non-capability mutable globals defined outside the region (`VOBJC-MEM-033`). Permit capability-typed statics (governed by `MEM-020`/`032`/`006` + `SYS0_CAP_BOOT_SEAL`) and **deeply `const`** `.rodata` statics (transitively `const` at every pointer/field/element level; `volatile`, `_Atomic`, `_Thread_local`, and ObjC/block pointers rejected regardless of `const`) | Closes `LG-004`'s mutable cross-iteration state channel (including `static int * const p = &x;` and out-of-region mutable globals) while keeping idiomatic `.rodata` lookup tables zero-overhead |
| Cap seal | `objc_opaque_cap`-typed objects (`vcore_set`, `varena_cap`, `vmap_cap`) constructed by aggregate `InitListExpr` or nested `ImplicitValueInitExpr` (`{0}`, `{}`, omitted struct field init) are rejected outside `sys0/` runtime headers (`VOBJC-MEM-032`) | `LG-001`'s static half; runtime `SYS0_CAP_BOOT_SEAL` stays as defense in depth |

### 2.1 Red: failing tests first

- [ ] Negative: typo'd region token (`veriObjC(steady_begn);`) fails hard even under `clang-23 -w` (self-test in plugin gate).
- [ ] Negative: malformed region boundaries — `steady_begin` without matching `steady_end` in the same `FileID` (proving `#include` isolation), stray `steady_end`, and nested `steady_begin` (`test_banned_steady_region_malformed_bounds.m`, `VOBJC-MEM-033`).
- [ ] Negative: `veriObjC(cold, effect_io, effect_blocking)` function defined inside a steady region, plus unannotated steady-region function transitively calling `@cold` / `@io` / unannotated `extern` / `@sealed` `@io` method (`test_banned_steady_region_cold_def.m`, `VOBJC-MEM-033`).
- [ ] Negative: unannotated steady-region function calling a `@blocking` / `@io` kit function through a `7c.1` qualified `fn_effect` type or unqualified fn-pointer (`test_banned_steady_region_indirect_blocking.m`, `VOBJC-MEM-033`, composes with Part 1).
- [ ] Negative: `static uint64_t leak;`, function-local `static`, shallow pointer-const `static int * const p`, `const struct { int *p; }`, `volatile`/`_Atomic`/`_Thread_local` `const` statics, and reading an out-of-region mutable global from inside a steady region (`test_banned_steady_region_static_leak.m`, `VOBJC-MEM-033`).
- [ ] Negative: `vcore_set c = {0};` / `{}` / nested aggregate forgery in user code outside `sys0/` (`test_banned_cap_initlist_forgery.m`, `VOBJC-MEM-032`).
- [ ] Valid twins & corpus rows: existing steady code compiles unchanged; capability construction through `sys0_` boot APIs unaffected; capability-static valid twin documents governing checks (`MEM-020`/`032`/`006` + `SYS0_CAP_BOOT_SEAL`); deeply-`const` `.rodata` tables pass (`test_valid_steady_region_and_cap_seal.m`, `examples/steady_phase_barrier.m`). **Keep `examples/banned/valid_objc_pipeline_cold_drain_in_steady.m` intact** and add new corpus rows (`valid_objc_steady_region_unannotated_cold_call.m`, `valid_objc_steady_region_static_global_leak.m`, `valid_objc_cap_initlist_forgery.m`) proving the delta `7c.2` adds.

### 2.2 Implementation

- [ ] Region tracking in the plugin (source-range stack, composes with includes); violations reported with the VOBJC-MEM-03x ids, stage `SEMA`, exact diagnostic substrings into `checks.json`.
- [ ] Transitive effect check reuses direct-callee summaries; a call to an unannotated external from a steady region fails closed.
- [ ] Interaction audit with MEM-031 (sealed dispatch), DYN-019 (override restatement) and META-013 (macro allowlist): one composed test per interaction, no duplicated enforcement.
- [ ] `--effects-report` interplay: for gated modules the compile-time gate subsumes survivor diffing; survivor-diff evidence stays for ungated code and as a belt-and-braces CI check.

### 2.3 Adoption and evidence

- [ ] Mark the flagship's steady regions (both hosted and bare-metal builds compile the same source).
- [ ] `examples/README.md`: document the region pair in the house-idiom section (struct-or-class rule shelf).
- [ ] `stability.json` grades for the new ids and the pragma/attribute surface; `examples/banned/` corpus rows for every negative.
- [ ] Friction log: LG-004 closed; LG-001 annotated as statically covered outside `sys0/` with the runtime seal retained.
- [ ] **Numeric claims about steady-path latency wait for 7f.7/7f.9.** The gate's justification rests on the compile-time guarantee, not on the un-hardened bench numbers.

**Done when (Part 2):** an injected cold/io/blocking definition, an injected static-global leak, and a forged capability `InitListExpr` all fail compilation inside the marked surface; the existing valid corpus and flagship compile unchanged; 100% coverage on the new checks; zero codegen delta.

## Part 3 · Sequencing, audit, and governance

- [ ] Order: 9.1.1/9.1.2 in CI → Part 1 (1.1 → 1.6) → Part 2 (2.0 spike → 2.3) → 7f.5 lands its escape check and Stable reconciliation, closes LG-002/003 records → 7f.6/7f.6b → 7f.7 → 7f.8 → 7f.9 → Phase 8 at 8.0.1.
- [ ] Every task: Red commit then Green commit; audit trifecta (llvm-cov 100% on new paths, `nm` zero libc/runtime symbols, `llvm-objdump` codegen-neutrality for metadata-only changes); no number, no claim.
- [ ] plan.md: tasks land as new numbered items (7c.1.x, 7c.2.x) under the existing §7c entries; completed records above remain immutable.
- [ ] Wave-boundary review artifact at the end of each part, per the standing process rule.

## Risks

| Risk | Mitigation |
| --- | --- |
| `annotate_type` payload strings do not macro-expand; commas split arguments | Nested-paren functional tokens (`fn_effect(cold, effect_io)` is one token) — proven in the 7f.3c spike; keep payloads single-token |
| Plugin cannot attach to all type positions | Only `FunctionProtoType` pointees of pointer types are qualified in v1; record unsupported positions in the spike doc |
| Method bodies via `ObjCMessageExpr` callees bypass effect summaries (LG-012) | Out of scope here; tracked for 7f.6 with its own fix — but the steady-region transitive check must not silently skip method callees: fail closed on unknown callees |
| Stable headers change semantics | Registration sites get compile errors on migration; that is the feature — sweep examples in the same commit, run the full corpus |
| Metamorphic gates catch order-dependence in the new checks | That is their job; land them first (Part 0) and treat any finding as a blocker, not a backlog row |

**Out of scope:** 7c.3 and 7c.4 (deferred per memo; revisit conditions recorded), Phase 8 refinements, the escape/lifetime half of 7f.5, and any bench re-recording (7f.7/7f.9).
