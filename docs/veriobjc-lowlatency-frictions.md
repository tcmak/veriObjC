# VeriObjC Phase 7 Low-Latency Friction Log (`docs/veriobjc-lowlatency-frictions.md`)

Per Phase 7a Rule 8 and the Part C friction-log discipline (`phase-7-kickoff-7a-execution-guide-trigger-map-evidence-templates.md`), Phase 7a builds strictly as library headers over shipped `rt/` / `vstd/` / `sys0/` / `host/` primitives with **zero compiler plugin changes**. Every compiler/plugin sharp edge encountered while assembling the kit is recorded below as an append-only `LG-xxx` entry with its workaround and Block 7c promotion candidate.

---

### LG-001: Opaque Capability Aggregate Literal Forgery (`InitListExpr`) & Generic Diagnostic Wording
- Found while:   Task 7a.2 / `sys0/include/sys0/mem.h`, `sys0/include/sys0/mmu.h`, `compiler/src/ContainerChecks.cpp:221-223`, `compiler/src/AstBanChecks.cpp:39`
- Symptom:       1) `ContainerChecks.cpp:221-223` rejects any `MemberExpr` naming `payload_DoNotAccessDirectly`, so direct reads/writes on `vcore_set`, `varena_cap`, and `vmap_cap` fail at compile time with zero plugin changes, **but** the hardcoded diagnostic reads `"VeriObjC Violation: Direct vatomic payload access without linear acquire guard."` rather than naming the capability type. 2) More importantly, pure C23 aggregate initialization of complete by-value structs builds an `InitListExpr` — never a `MemberExpr` (even with designated initializers). Consequently `vcore_set c1 = { 0xFF };`, `vcore_set c2 = { .payload_DoNotAccessDirectly = ... };`, `(vcore_set){ 0 }`, and `vcore_set c4 = {};` compile cleanly under `-fsyntax-only` unless `InitListExpr` is checked by the plugin.
- Workaround:    Keep `vcore_set`, `varena_cap`, and `vmap_cap` as flat by-value structs with `payload_DoNotAccessDirectly` (reusing the `MemberExpr` ban cleanly with zero compiler changes), enforce boot-only construction via `@cold @io` annotations (`annotate("objc_cold"), annotate("objc_effect_io")`), and embed a non-zero `SYS0_CAP_BOOT_SEAL` magic plus `SYS0_CAP_KIND_*` tag inside `payload_DoNotAccessDirectly` verified by every steady-path capability consumer so `{}` / `{0}` / forged-kind structs fail closed at runtime (tested in `tests/unit_rt/TestSys0Caps.cpp`). Scope `test_banned_capability_forged_init.m` in 7a.2 to calling `@cold @io` capability constructors outside `@cold`, paired with `test_banned_capability_direct_access.m` for member access rejection.
- Candidate:     7c.2
- Recommendation: promote — introduce an `objc_opaque_cap` type annotation forbidding user `InitListExpr` aggregate construction outside `isInRuntimeHeader` and generalize `ContainerChecks.cpp:221` diagnostic wording to distinguish opaque capabilities from `vatomic`.
- Status:        open

### LG-002: Indirect Pollable Function Pointers Erase `@nolatency` / `@cold` Effects
- Found while:   Task 7a.4 / `vstd/include/vstd/runloop.h`, `compiler/src/AstBanChecks.cpp:787-830`
- Symptom:       `VeriObjCVisitor::inspectCallSiteEffects` (`AstBanChecks.cpp:788`) inspects `CE->getDirectCallee()` only; C function pointer types such as `vrunloop_poll_fn` (`uint32_t (*)(void *, vticks, uint32_t)`) do not carry `@nolatency`, `@cold`, `@io`, `@blocking`, or `@alloc` effect qualifiers in the type system. Passing an unannotated or `@cold` callback to `vrunloop_register` outside `@nolatency` is not caught at the registration site unless the callback itself is annotated `veriobjc_nolatency` (or steady work uses the direct inline adapters).
- Workaround:    Provide both (a) direct inline bounded adapters (`vrunloop_drain_spsc`, `vrunloop_drain_dma_ring`, `vrunloop_poll_timers`) whose callees are 100% statically visible in the caller's AST, and (b) `vrunloop_def` / `vrunloop_register` / `vrunloop_step` with an explicit header Contract Scorecard requiring every `vrunloop_poll_fn` implementation to carry `veriobjc_nolatency` so Task 2.8.1 rejects `@blocking`/`@io`/`@alloc`/`@cold` inside the callback body (`test_banned_runloop_blocking_in_step.m`, `test_banned_runloop_alloc_in_step.m`).
- Candidate:     7c.1
- Recommendation: promote — attach effect qualifiers to function pointer types so registering a non-`@nolatency` / `@cold` / `@blocking` callback into a steady-path table fails at compile time.
- Status:        open

### LG-003: Batch Handler, Cold-Wait & Replay Function Pointers Also Erase Effect Bounds
- Found while:   Tasks 7e.4 & 7b.1 / `vstd/include/vstd/batch.h:35-36`, `host/include/host/journal_replay.h:38-40`, `examples/lowlatency/pipeline_batch_drain.m:28-36`
- Symptom:       Every callback boundary added in the 7e/7b kit (`vbatch_handler_fn`, `vbatch_cold_wait_fn`, `rt_journal_replay_step_fn`, `sys0_tick_source_fn`) repeats the `LG-002` limitation: C function-pointer typedefs strip `@nolatency`, `@pure`, `@cold`, `@io`, and `@blocking` annotations at indirect call sites (`CE->getDirectCallee() == nullptr`). For example, `sys0_virtual_clock_read` is called inside `@nolatency` `hft_pipeline_step_steady`, yet `sys0_tick_source_fn` cannot statically reject registering an `@io` / `@cold` wall-clock callback at boot.
- Workaround:    Annotate every concrete callback (`hft_poll_quote_timers`, `hft_poll_market_data_rx`, `hft_poll_batch_acks`) explicitly with `__attribute__((annotate("objc_nolatency")))`, quarantine `vbatch_cold_drain_batch` and `rt_batch_os_yield_or_sleep_cold` with `objc_cold` + `objc_effect_io` + `objc_effect_blocking`, and audit `--effects-report` across `examples/lowlatency/*.m` in Task `7b.3`.
- Candidate:     7c.1
- Recommendation: promote — make effect sets part of function and function-pointer types (`@nolatency`, `@pure`, `@cold`) so indirect registration sites (`vrunloop_register`, `sys0_virtual_clock`, `vbatch_cold_drain_batch`) are checked by ordinary type compatibility.
- Status:        open

### LG-004: Boot/Cold and Steady Functions Coexist Without a Module-Level `@steady` Phase Barrier
- Found while:   Task 7b.1 / `examples/lowlatency/pipeline.m:20-89`, `examples/lowlatency/pipeline_batch_drain.m:11-88`, `examples/lowlatency/feed_book_pipeline.h:260-615`
- Symptom:       Without a module- or file-level `@steady` phase qualifier, `@cold @io` boot/drain routines (`hft_pipeline_boot_init`, `hft_pipeline_cold_drain_once`) and `@nolatency` steady routines (`hft_pipeline_step_steady`) share file scope, and any helper function whose author omits `veriobjc_nolatency` defaults to unconstrained non-`@cold` code rather than steady-constrained code. Moreover, nothing at module scope statically forces boot-to-steady handoff to flow solely through `7a.2` sealed capability values (`vcore_set`, `varena_cap`, `vmap_cap`) rather than ad-hoc mutable `static` globals.
- Workaround:    Explicitly mark every steady function and pollable `objc_nolatency`, encapsulate all pipeline state inside `struct hft_pipeline_ctx` bound exclusively via `sys0_arena_cap_bind_stack` / `sys0_core_set_is_valid` / `sys0_map_cap_is_valid`, and ship negative corpus rows (`valid_objc_pipeline_cold_drain_in_steady.m`, `valid_objc_batch_wait_in_steady.m`) verifying `@cold` calls are rejected inside `@nolatency`.
- Candidate:     7c.2
- Recommendation: promote — add a `@steady` module/file-level phase gate (paired with `LG-001` opaque capability sealing) so every declaration in a steady translation unit is implicitly `@nolatency` and OS/boot globals are rejected with a Goose-style diagnostic naming the `@cold @io` bootstrap module.
- Status:        open

### LG-005: Guarded Early-Exit (`if (!vresult_is_ok(r)) continue;` / `return;`) Rejected by Lexical `IfStmt` Check
- Found while:   Task 7b.1 / `examples/lowlatency/feed_book_pipeline.h:438-442`, `examples/lowlatency/feed_book_pipeline.h:841-845`, `compiler/src/ContainerChecks.cpp:207-239`
- Symptom:       Writing idiomatic guard-clause decoding in `hft_poll_market_data_rx` (`if (!vresult_is_ok(dec)) { continue; } HftDecodedEvent ev = vresult_unwrap_checked(dec);`) and `hft_replay_apply_journal_record` (`if (!vresult_is_ok(dec)) { return false; } ...`) failed compilation with `"VeriObjC Violation: Unchecked vresult access on 'dec'"` because `ContainerChecks.cpp` tracks `ProvenOkVars` only lexically inside `IS->getThen()` / `IS->getElse()`, without recognizing CFG dominance when the negated branch terminates via `return`, `continue`, or `break`.
- Workaround:    Nest the happy-path `vresult_unwrap_checked(dec)` body inside `if (vresult_is_ok(dec)) { ... }` (and `if (!vresult_is_ok(dec)) { return false; } else { ... }`) in `examples/lowlatency/feed_book_pipeline.h`.
- Candidate:     none
- Recommendation: defer — subsume `objc_vresult` `.is_ok` branch tracking into Phase 8's path-sensitive `clang::CFG` flow environment (`Γ` in Tasks `8.0.1` / `8.1.2`) rather than adding special-case AST jump heuristics in `ContainerChecks.cpp`.
- Status:        open

### LG-006: Runtime Pollable/Spin/Order-Scan Loop Counters Leave Residual Bounds Branches in `-O2` Codegen
- Found while:   Tasks 7a.3, 7a.4 & 7b.1 / `examples/lowlatency/feed_book_pipeline.h:313-342`, `vstd/include/vstd/runloop.h:102-163`, `vstd/include/vstd/timer.h:436-441`
- Symptom:       Bounded hot-path loops (`vrunloop_drain_dma_ring`, `vtimer_spin_until`, `hft_pipeline_compute_snapshot` scanning `0 .. vblocklist_len(&pipe->orders)`, and `vblocklist_at` checking `idx >= core->count`) enforce termination and memory safety via runtime counter/index checks (`VRUNLOOP_ERR_BUDGET_EXCEEDED`, `idx >= core->count`), emitting compare-and-branch instructions in steady-path `-O2` assembly (`llvm-objdump -d` in `docs/phase-7b-gate-evidence.md`).
- Workaround:    Bound static container capacities at compile time (`vblocklist_def(..., 8, 8)` `VOBJC-MEM-027`, `vdma_ring_def(..., 16)` `VOBJC-MEM-021`, `_Static_assert` on `MaxWorkPerPollable <= 4096`) and keep runtime fail-closed guards for dynamic counts (`v1` baseline).
- Candidate:     7c.3
- Recommendation: defer — reconcile loop/index bounds onto Phase 8's Z3 `QF_BV` refinement & ghost-index machinery (`veriobjc_where` / `veriobjc_index` in Tasks `8.0.1` and `8.3.1`, measured in `7b.5` `v2`) instead of building a separate `7c.3` `lmax` checker that Phase 8 would immediately demote.
- Status:        open

### LG-007: Replay & Partitioned Determinism Rests on Explicit Virtual-Clock/Seed Threading Rather Than Compiler Attestation
- Found while:   Tasks 7a.5, 7e.3, 7e.5 & 7b.1 / `examples/lowlatency/pipeline_checkpoint_replay.m`, `examples/lowlatency/parallel_partitioned_determinism.m`, `sys0/include/sys0/time.h:70-73`
- Symptom:       `sys0_read_ticks()` (`rdtsc` / `cntvct_el0`) is intentionally callable from `@nolatency` production steady code, so `@nolatency` alone does not prove that a function is *deterministically replayable* (i.e., free of hardware cycle reads, unseeded entropy, and file-scope mutable `static` state). Today, bit-exact replay and parallel determinism are verified empirically by `rt_journal_replay_and_verify_vobj`, `rt_journal_replay_from_checkpoint_vobj`, and 4-thread `VOBJ v1` equality tests.
- Workaround:    Thread `struct sys0_virtual_clock *` and explicit `uint64_t seed` parameters into all deterministic pipeline and partitioned worker entry points, backed by golden byte-for-byte `VOBJ v1` verification (`TestLowLatencyPipeline.cpp`, `TestVstdPartition.cpp`, `fixtures/journal_v1/`).
- Candidate:     7c.4
- Recommendation: defer — `plan.md` §7c.4 requires effect-bounded function types (`7c.1`) to land first so injected tick-source and pure/journaled state rules compose through function-pointer boundaries rather than duplicating AST call-graph walks.
- Status:        open

### LG-008: Zero-Temporary Evaluation of `<vstd/expr.h>` Span Combinators Across `examples/lowlatency/`
- Found while:   Task 7b.1 & 7b.2 / `examples/lowlatency/blocklist_orderbook.m:68-78`, `examples/lowlatency/arena_trace_sweep.m:73-81`, `examples/lowlatency/feed_book_pipeline.h:313-342`
- Symptom:       Evaluated whether writing `examples/lowlatency/` without Task `7e.6` (`<vstd/expr.h>` expression-template-style map/fill/fold combinators over `vspan`/`vstream`) caused intermediate buffer allocations, extra loop passes, or ergonomics workarounds.
- Workaround:    None required: plain C23 `for` loops over `vspan` (`vblocklist_block_data` + `vspan_at`) and `VERIOBJC_SCOPED_STACK` scratch lower under `clang-23 -O2` to tight single-pass register loops with `0` heap/stack temporaries and `0` extra passes (`llvm-objdump -d` verified in `docs/phase-7b-gate-evidence.md`).
- Candidate:     7e.6
- Recommendation: reject — skip building `<vstd/expr.h>` per `plan.md` ("built only if the 7b friction log shows the pipeline needs it; no decorative code"); revisit only if a future multi-stage `<vstd/simd.h>` pipeline exhibits un-fused temporary materialization under `-O2`.
- Status:        resolved-by 7b.2 (no-build decision recorded)
