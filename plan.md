# 🗺️ VeriObjC Master Implementation & TDD Execution Plan (`plan.md`)

This living checklist tracks the complete execution of **VeriObjC (Verifiable Objective-C)** across its modular compiler plugin (`compiler/`), freestanding micro-runtime (`rt/`), standard library (`vstd/`), and host verification harnesses (`host/`).

Every implementation step follows strict **Test-Driven Development (TDD: Red ➔ Green ➔ Refactor ➔ Audit)** governed by [`AGENTS.md`](./AGENTS.md) and the specifications in [`docs/`](./docs/).

---

## 🧭 Progress Dashboard

* **Overall Status:** Phases 0–5, Block 6.0, Block 7a (`7a.1`–`7a.5`, `7a.7`), Block 7d (`7d.1`–`7d.6`), Block 7e (`7e.1`–`7e.5`; `7e.6` skipped per `LG-008`), Block 7b (`7b.1`–`7b.4` `v1` reference pipeline, friction log, gate evidence & `7c` memo), Phase 9 plugin-hardening baseline (`9.1.1` valid-mutant gate & `9.1.2` metamorphic/differential gate), Block 7c promoted tasks (`7c.1` `veriObjC(fn_effect(...))` & `7c.2` `veriObjC(steady_begin)`/`veriObjC(steady_end)` + opaque-capability seal), & Block 7f (`7f.1`–`7f.6` canonical `veriObjC(...)` surface, object-style flagship slice, indirect-call soundness closure, `Stable` tier reconciliation, probe shapes & `--opaque-report` debt gate) Complete (`13/13` CTest suites passing; `6.0` `vosh`, `6.1` `vpm`, and `7a.6` `vpm` template deferred); **Next Up:** Block 7f (`7f.6b`–`7f.9` multi-TU `@sealed` lowering, benchmark hardening, thicker reference app & final `v1` re-baseline per [`execution_guide-fixed-before-p8.md`](./execution_guide-fixed-before-p8.md)), gating Phase `8` (`8.0.1`)
* **Compiler Substrate:** Clang / LLVM 23.1.5 (`clang-23`) + Z3 ≥ 4.8.12 (64-bit host prover), split cleanly across `PluginMain.cpp`, `AstBanChecks.cpp`, `CfgDataflowChecks.cpp`, `ContainerChecks.cpp`, `StaticDispatchLowering.cpp`, and `SmtContractVerifier.cpp`
* **Test Framework:** CppUTest (`CPPUTEST_ROOT`)
* **Build System:** CMake + Make / Ninja (portable `find_package(LLVM REQUIRED CONFIG)`)
* **Version Control:** Git (`main` / `master`, standalone repository with zero external submodules)
* **CLI & Build Guide:** See [`BUILDING.md`](./BUILDING.md) for command line instructions.
* **Planned (Draft):** Phase 7 — 7a Low-Latency Library Kit (zero compiler changes), 7b Reference Demonstration (dogfooding the kit; two-pass v1/v2 measurement around Phase 8), 7c Language-Property Hardening (gated on 7b evidence), 7d Dialect Spec & Stability Governance (order-independent; Hare-inspired), 7e Computational-Finance Lessons Applied (blocklist allocator, false-sharing discipline, checkpointed replay, cold-side batch executor, parallel determinism; rides 7a/7b). **Phase 8 (Draft) — SMT-Backed Refinement & Index Types (`QF_BV`):** middle-ground dependent-type ergonomics, registered under Phase 7d gates. **Phase 9 (Draft) — Test-of-Tests:** mutation gate, checked-flow coverage, oracle-declared tests, valid-mutant/metamorphic/totality validation of the plugin, property-based `rt/` testing, memory-model litmus, crash-consistency injection (appended at the end of this file; wording pending a planning pass)

---

## 📦 Phase 0: Toolchain, Build System & Environment Setup

- [x] **Task 0.1: VCS Initialization & Structure**
  - Git repository initialized with `.gitignore`, `.gitattributes` (LF), `LICENSE`, and `AGENTS.md`.
  - Directory structure: `rt/`, `compiler/`, `vstd/`, `sys0/`, `hw/`, `host/`, `tests/` (`unit_rt/`, `plugin/`, `integration/`).
- [x] **Task 0.2: Unified CMake Configuration**
  - Configured C23 / C++26 with Clang 23 via portable `LLVM_DIR` / `CPPUTEST_ROOT` discovery.
  - Test runner executable `unit_rt_tests`, `plugin_tests`, and integration gates running in CTest and `.github/workflows/ci.yml`.

---

## ⚡ Phase 1: Freestanding Closed-World Micro-Runtime (`rt/`)
*(Mapped to: `docs/veriobjc-poc-execution-plan.md` Module 2 & `docs/veriobjc-proof-of-concept.md` Phase 1)*

### 1.1 Data-Stack Substrate (`veriobjc_stack`)
- [x] **Task 1.1.1: Stack Initialization & Capacity Invariants [TDD Cycle 1]**
  - Bounded initialization (`base`, `top`, `size`).
  - Zero-heap allocation; O(1) state tracking.
- [x] **Task 1.1.2: Contiguous Allocation & Word Alignment [TDD Cycle 1]**
  - `veriobjc_stack_alloc` advances top in O(1) with pointer alignment (`sizeof(void*)`).
  - Overflow and integer wrap-around protection.
- [x] **Task 1.1.3: Reference Stability Across Growth [TDD Cycle 1]**
  - Proven invariant: allocating new elements never reallocates or moves prior data.
- [x] **Task 1.1.4: One-Store Scope Reset (`@arena` / `@scoped`) [TDD Cycle 1]**
  - `veriobjc_stack_reset` restores top pointer to scope mark.
  - Disassembly audit: verified compiled to **exactly one `movq` store instruction**.
  - Binary audit (`nm`): verified **zero references to libc/malloc**.
- [x] **Task 1.1.5: 100% Branch Coverage & Edge-Case Hardening**
  - Audited via `llvm-cov` with all True/False branches covered (null pointers, boundary additions, small instance padding).
- [x] **Task 1.1.6: Closed-World Object Construction Hook (`veriobjc_alloc_init`)**
  - Lay down `isa` and object instance memory contiguously on the data stack.

### 1.2 Reusable Freelist Pools (`veriobjc_pool`)
*(Mapped to: `docs/veriobjc-foundational-library.md` §3 & `docs/veriobjc-proof-of-concept.md` Phase 1)*
- [x] **Task 1.2.1: Pool Initialization over Data Stack [TDD Cycle 2]**
  - Backing memory tied to a `veriobjc_stack`.
  - Slot size fixed statically; initial high-water mark count = 0; free_head = `UINT32_MAX`.
- [x] **Task 1.2.2: Pool Allocation (`veriobjc_pool_alloc`) [TDD Cycle 2]**
  - If freelist non-empty: pop freelist head in O(1).
  - If freelist empty: bump data stack by `slot_size` and increment high-water count.
  - Zero general heap calls.
- [x] **Task 1.2.3: Pool Free (`veriobjc_pool_free`) [TDD Cycle 2]**
  - Push slot index onto the embedded freelist head.
  - Memory itself is never released to an OS allocator.
- [x] **Task 1.2.4: Same-Typed Stale Read Invariant Test [TDD Cycle 2]**
  - Reading a freed pool slot yields a valid address of the correct type, never memory corruption.
  - High-water mark stable: 100 re-allocations resolved from freelist; data stack did not grow.
  - Binary audit: zero undefined symbols (`nm`), zero libc/malloc references.
- [x] **Task 1.2.5: Weak Generation-Counted Handle (`vweak<T>`) [TDD Cycle 3]**
  - Implemented `veriobjc_gen_pool` and `veriobjc_handle` (`slot`, `generation`).
  - Active slots hold odd generation; freeing bumps to even generation; reallocating bumps to next odd.
  - Stale handle access provably detects generation mismatch and returns `NULL` (`stale`) instead of reading garbage.
  - Double-free is mathematically rejected via generation state check.
  - 100% branch coverage verified with `llvm-cov`; zero libc/malloc symbols verified with `nm`.

### 1.3 Headerless Object Packing & Link-Time Sealed Dispatch
*(Mapped to: `docs/veriobjc-poc-execution-plan.md` Module 2, Tasks 1 & 3)*
- [x] **Task 1.3.1: Zero-Base-Tax Object Layout Audit [TDD Cycle 4]**
  - Headerless `@owned` object packing: `sizeof(Object)` matches exact sum of ivars with zero prefix metadata bytes.
  - Polymorphic objects carry strictly `sizeof(void*)` / 8-byte sealed header.
- [x] **Task 1.3.2: Freestanding Dispatch Table Primitives (`<rt/dispatch.h>`) [TDD Cycle 7]**
  - 32-bit FNV-1a integer selector hash resolution (`veriobjc_sel_hash`), conflict-free `.rodata` dispatch table (`veriobjc_vtable`, `veriobjc_vtable_entry`) with O(1) `(sel_id >> shift) & mask` lookup, and 8-byte `veriobjc_sealed_header` (`veriobjc_alloc_sealed`) supporting compiler-synthesized closed-world tag dispatch.
- [x] **Task 1.3.3: Scoped Cleanup Hook (`VeriObjC_ScopeRelease` / `VERIOBJC_SCOPED_STACK`) [TDD Cycle 4]**
  - RAII-style `__attribute__((cleanup))` automation resetting stack windows upon block termination.
  - Nested scopes unwind deterministically in LIFO order; disassembles to a single `movq` store instruction.
  - 100% branch and null guard coverage; zero libc symbols in `nm`.

### 1.4 Self-Relative `VOBJ` v1 Snapshot Format
*(Mapped to: `docs/veriobjc-poc-execution-plan.md` Module 2, Task 5)*
- [x] **Task 1.4.1: Self-Relative Link Primitives (`__relative(8|16|32)`) [TDD Cycle 8]**
  - Narrow offset pointer encoding (`veriobjc_rel8`, `veriobjc_rel16`, `veriobjc_rel32`) for position-independent structures across raw `memcpy`.
  - Range overflow checks, self-link sentinel rejection (`delta == 0`), and null safety.
- [x] **Task 1.4.2: Verified Framing & Loading (`to_bytes` / `from_bytes`) [TDD Cycle 9]**
  - Framed snapshot serialization (`veriobjc_tape_header`, `veriobjc_to_bytes`) and zero-copy verified loading (`veriobjc_from_bytes`) with 32-bit FNV-1a checksum and structural invariants.
  - Exhaustive byte-by-byte mutation fuzz sweep and hostile header rejection verified in `TestTapeAndRelPtr.cpp`.
- [x] **Task 1.4.3: Self-Relative Link Bounds & Alignment Verification (`veriobjc_verify_rel32_link`) [TDD Cycle 9]**
  - Bounds-checked and element-alignment-checked verification of loaded `__relative(32)` links before dereference.
  - 100.00% region, function, and branch coverage verified via `llvm-cov-23`; zero external/libc symbols verified via `nm`.

---

## 🛠️ Phase 2: Modular Clang Frontend & LLVM IR Plugin (`compiler/`)
*(Mapped to: `docs/veriobjc-poc-execution-plan.md` Module 1, Tasks 1–16)*

### 2.1 Modular Plugin Infrastructure
- [x] **Task 2.1.1: Clang 23 `PluginASTAction` & Modular Split [TDD Cycle 5 / Task C2.1a]**
  - CMake target `libVeriObjCPlugin.so` split cleanly across `PluginMain.cpp`, `AstBanChecks.cpp`, `CfgDataflowChecks.cpp`, `ContainerChecks.cpp`, and `StaticDispatchLowering.cpp` (`compiler/include/veriobjc/VeriObjCVisitor.h`).
  - Registered under `-plugin veriobjc-check` / `-add-plugin veriobjc-check` and `-fpass-plugin=`.

### 2.2 Strict Zero-Bypass Dynamic Feature Ban (`AstBanChecks.cpp`)
- [x] **Task 2.2.1: Ban Generic `id` Type [Negative AST Tests] [TDD Cycle 5]**
  - Intercepts `VarDecl`, `ParmVarDecl`, `FieldDecl`, and `TypedefNameDecl` using `isObjCIdType()`.
  - Verified across negative test suite (`test_banned_id.m`, `test_banned_id_field.m`, `test_banned_id_param.m`) and positive tests.
- [x] **Task 2.2.2: Ban `NSObject` Inheritance & Apple Runtime Reflection [TDD Cycle 6]**
  - Rejects any inheritance from `NSObject` and calls to dynamic reflection/swizzling functions (`NSClassFromString`, `class_copyMethodList`, `objc_getClass`, `objc_msgSend`, `method_exchangeImplementations`).
- [x] **Task 2.2.3: Untyped Receiver Ban on `ObjCMessageExpr` [TDD Cycle 6]**
  - Validates `E->getReceiverInterface() != nullptr` (`test_banned_nsobject.m`, `test_banned_reflection.m`, `test_banned_untyped_msg.m`).

### 2.3 Nominal Devirtualization & Sealed Dispatch (`StaticDispatchLowering.cpp`)
- [x] **Task 2.3.1: Devirtualization of `@final` / Known Types [TDD Cycle 10 / Task C2.3]**
  - Closed-world selector check in `VisitObjCMessageExpr`: rejects undeclared selectors (`test_banned_unresolved_msg.m`) without mutating `ObjCMessageExpr` in the AST.
  - LLVM IR `PassInfoMixin` lowering pass (`VeriObjCStaticDispatchPass` in `compiler/src/StaticDispatchLowering.cpp`) rewrites monomorphic/`@final` `@objc_msg_lookup` call sites directly to `@_i_<Class>__<Selector>` (or `@__veriobjc_direct_*`) and strips `@.objc_load_function`, `@llvm.global_ctors`, `@__objc_exec_class`, and `.objc_*`/`_OBJC_*` metadata globals (`0` ObjC runtime symbols verified via `nm` and `llvm-objdump -d`).
- [x] **Task 2.3.2: Sealed Class & Protocol Dispatch Matrix [TDD Cycle 11 / Task C2.3]**
  - First-class `__attribute__((objc_sealed))` and `__attribute__((objc_final))` Clang Sema attributes enforcing sealed class inheritance (`test_banned_unsealed_inheritance.m`, `valid_objc_unsealed_inheritance.m`), final class non-subclassability (`test_banned_final_inheritance.m`), sealed protocol conformance (`test_banned_unsealed_protocol.m`), and 16-bit closed-world tag uniqueness.
  - Freestanding 8-byte prefix header (`struct veriobjc_sealed_header`, `veriobjc_alloc_sealed` in `<rt/dispatch.h>`, policed by `CfgDataflowChecks.cpp` via `test_banned_escape_sealed_upcast.m`) + LLVM IR tag-switched dispatch synthesis (`@__veriobjc_dispatch_<Class>__<Selector>`) proven end-to-end without `-lobjc` in `tests/integration/test_e2e_sealed_polymorphism.m` and `examples/sealed_synth_hierarchy.m`.

### 2.4 Linear Ownership & Data-Stack State Tracker (`CfgDataflowChecks.cpp`)
- [x] **Task 2.4.1: Move Semantics & Consumed State Tracker [TDD Cycle 12 / Task C2.2]**
  - Path-sensitive forward monotone dataflow worklist over `clang::CFG` (`compiler/src/CfgDataflowChecks.cpp`) tracking `Unreached -> Live/Moved -> MaybeMoved` across `if`/`else` join blocks, local pointer aliases, and loop back-edges via `veriobjc_move()` / `__veriobjc_mark_moved` and `__attribute__((objc_consumed))`.
  - Double-free, alias use-after-move, and loop back-edge use-after-move rejected at compile time while branch-symmetric moves are accepted (`test_banned_double_free.m`, `test_banned_use_after_move.m`, `test_banned_use_after_move_alias.m`, `test_banned_use_after_move_loop_backedge.m`, `test_valid_branch_symmetric_move.m`).
- [x] **Task 2.4.2: Reference Root Safety [TDD Cycle 12 / Task C2.2]**
  - `clang::CFG` stack-scope provenance lattice (`StackScoped(depth)`) + interprocedural pointer-forwarding summaries proving data-stack allocations and views (`vstring_view`, `vspan`) never escape via outer variables, globals, struct fields, out-parameters, subobject addresses (`&inner[0]`), return values, or identity/forwarding helper functions (`test_banned_escaping_stack_ref.m`, `test_banned_escape_*.m`, `valid_objc_escape_via_out_param.m`).
- [x] **Task 2.4.3: Flat-Value Channel Enforcement [TDD Cycle 12]**
  - Registered `__attribute__((objc_flat))` Sema attribute and statically verifies payload types of `veriobjc_channel_send` and `objc_flat` structs/typedefs contain zero pointer/reference fields at any nesting depth (`test_banned_nonflat_channel.m`, `test_valid_linear_and_channel.m`).

### 2.5 Syntactic & Compile-Time Passes (`AstBanChecks.cpp` / `StaticDispatchLowering.cpp`)
- [x] **Task 2.5.1: Range-Based For Loop Check & Lowering [TDD Cycle 13]**
  - Lowering and bounded-container enforcement for `ObjCForCollectionStmt` (`for (Elem *x in container)`), eliminating `objc_enumerationMutation` and rejecting unbounded containers (`test_valid_range_for.m`, `test_banned_unbounded_for_in.m`).
- [x] **Task 2.5.2: Multi-Frame Error Return Verification (`return err from f`) [TDD Cycle 14]**
  - Static call-graph active-frame verifier ensuring every `veriobjc_return_err_from(err, target_frame)` call site provably terminates inside an active `target_frame` without an exception unwinder (`test_valid_err_from.m`, `test_banned_uncaught_err_from.m`).
- [x] **Task 2.5.3: Non-Escaping Function Blocks [TDD Cycle 15]**
  - Monomorphizes non-escaping `BlockExpr` closures into direct static C functions while rejecting escaping blocks (`test_valid_function_block.m`, `test_banned_escaping_block.m`).
- [x] **Task 2.5.4: Constrained Generics (`vgeneric`) Definition-Site Checking [TDD Cycle 16]**
  - Enforces explicit sealed constraint bounds (`<T : SealedBound *>`) on generic type parameters and rejects unconstrained or unsealed bounds (`test_valid_constrained_generic.m`, `test_banned_unconstrained_generic.m`).
- [x] **Task 2.5.5: Fueled Interpreter for `vconstexpr` [TDD Cycle 17]**
  - AST-level fuel-bounded interpreter (`MAX_STEPS = 4096`, `MAX_DEPTH = 64`) with memoization and deterministic fuel-exhaustion diagnostics (`test_valid_vconstexpr.m`, `test_banned_vconstexpr_fuel.m`).
- [x] **Task 2.5.6: Compile-Time Regex (`vregex`) to Minimized DFA in `.rodata` [TDD Cycle 18]**
  - Thompson NFA → Subset Construction → Hopcroft Minimization inside `compiler/src/` lowering `vregex_match` into `.rodata` transition tables and rejecting backreferences/lookarounds/state explosion (`test_valid_vregex.m`, `test_banned_backref_regex.m`, `test_regex_state_explosion.m`).
- [x] **Task 2.5.7: Nominal Local Type Inference (`auto`) [TDD Cycle 19]**
  - Exact nominal local deduction rejecting array decay and `auto` on parameters/exported returns (`test_valid_auto_local.m`, `test_banned_auto_param.m`, `test_banned_auto_export.m`).

### 2.6 Fixed-Point Streaming Kernel Checks (`<vstd/stream.h>`)
*(Mapped to: `docs/veriobjc-advanced-substrate.md` §6 — Language-side contracts only; RTL synthesis belongs outside `veriObjC`)*
- [x] **Task 2.6.1: Wire-Level Stream Types (`Bits<W>` / `Stream<T, N>`) [TDD Cycle 20]**
  - Compile-time width and context-cap verification (`test_banned_stream_width_mismatch.m`, `test_banned_context_overflow.m`).
- [x] **Task 2.6.2: Branchless CMUX & Popcount Reduction Primitives [TDD Cycle 20]**
  - Pure-CPU branchless `veriobjc_cmux`, `veriobjc_ternary_popcount_reduce`, and `veriobjc_ternary_dot_512` with `vstream_latency_contract` (`test_valid_ternary_dot.m`, `examples/ternary_glu_block.m`).
- [x] **Task 2.6.3: `objc_hw_kernel` Zero-Multiplication & Transitive Call-Graph Gate [TDD Cycle 20 / Task C2.2]**
  - Fails compilation on both direct and transitive helper runtime multiplication/division/modulo (`*`, `*=`, `/`, `/=`, `%`, `%=`) across the call graph (`compiler/src/CfgDataflowChecks.cpp`, `test_banned_zero_dsp_helper_mul.m`).

### 2.7 Ban List Compliance Suite
- [x] **Task 2.7.1: Centralized Ban Registry & Diagnostic Compliance Tests [TDD Cycle 21]**
  - Single-source ban registry (`docs/veriobjc-ban-list.md`) mapped 1:1 to `tests/plugin/negative/test_*.m`.
- [x] **Task 2.7.2: Valid-ObjC Rejection Corpus (`examples/banned/`) [TDD Cycle 21]**
  - Dual-direction gate (`tests/integration/run_ban_corpus_test.sh`, `ban_corpus_tests`): compiles `-Werror` clean under stock Clang 23 and fails under `veriobjc-check` with the exact named diagnostic.

### 2.8 Effect System, FFI Discipline, Reflection & Topology
- [x] **Task 2.8.1: Effect Type System & `@nolatency` Enforcement [TDD Cycle 22]**
  - Effects (`@alloc`, `@io`, `@blocking`, `@fence`, `@shared-retain`), `@nolatency`/`@pure`/`@cold` quarantine checks, and `--effects-report`.
- [x] **Task 2.8.2: FFI Effect & Boundary Checking [TDD Cycle 22]**
  - Default `@cold` on unannotated `extern fn`, flat/handle-only `@export` ABI enforcement, allocator-mixing ban, and `--export-header-stdout`.
- [x] **Task 2.8.3: Compile-Time Reflection & SoA Transmuter [TDD Cycle 23]**
  - `veriobjc_reflect_*` and `vsoa_def3` lowered to 64-byte-aligned C arrays (`test_valid_reflect_soa.m`).
- [x] **Task 2.8.4: `vvariant`/`vmatch` Exhaustiveness & `vtrait` Closed Tables [TDD Cycle 23]**
  - Exhaustive `vmatch` verification (`test_banned_nonexhaustive_match.m`, `test_valid_vvariant_match.m`) and `objc_vtrait`.
- [x] **Task 2.8.5: Monomorphization Deduplication & Instantiation Budgets [TDD Cycle 23]**
  - Signature/body deduplication, budget enforcement (`test_banned_mono_budget.m`), and `--mono-report`.
- [x] **Task 2.8.6: Static Topology & Fixed Task DAGs [TDD Cycle 24]**
  - Cycle-checked static task DAGs (`test_banned_dag_cycle.m`), WCET constant folding, and IRQ-woken stack `vasync` frames (`test_valid_static_dag_vasync.m`).
- [x] **Task 2.8.7: Built-in-Place Construction Verification [TDD Cycle 24]**
  - `veriobjc_push_inplace` and `veriobjc_inplace_only` copy rejection (`test_banned_temp_copy_inplace.m`, `test_valid_inplace_construct.m`).

---

## 📚 Phase 3: Foundational Standard Library (`vstd/`)
*(Mapped to: `docs/veriobjc-foundational-library.md`)*

- [x] **Task 3.1: Text & Slices (`<vstd/string.h>`, `<vstd/span.h>`)**
- [x] **Task 3.2: Stack Arrays (`<vstd/stack.h>`)**
- [x] **Task 3.3: AST-Checked Inplace Containers (`<vstd/vector.h>` / `ContainerChecks.cpp`)**
  - Native C11/C23/ObjC `VVector_decl` / `VVector(T, N)` and constrained `VVector<T : VVectorItem *>` containers verified via Clang AST `ConstantArrayType` inspection (zero source-text preprocessing hacks; header-safe without `@end`; arbitrary capacities `N` by value; non-`@flat @final @sealed` by-value carriers rejected).
- [x] **Task 3.4: Cache-Aligned Maps (`<vstd/map.h>`, `<vstd/hash.h>`)**
- [x] **Task 3.5: Algebraic Data Types (`<vstd/variant.h>`)**
- [x] **Task 3.6: Strong Types (`<vstd/strong.h>`)**
- [x] **Task 3.7: Branch-Proven Result (`<vstd/result.h>`)**
- [x] **Task 3.8: Concurrency & Linear Guards (`<vstd/channel.h>`, `<vstd/atomic.h>`)**
- [x] **Task 3.9: Fixed-Point Streaming & Pure-CPU Ternary Primitives (`<vstd/stream.h>`, `<vstd/ternary.h>`)**
  - Pure-CPU round-half-up `veriobjc_ternary_dot_512` / `vternary_rmsnorm_shift`, token shift, GLU mux gate, and static-capacity KV arena checks.
- [x] **Task 3.10: Freestanding Floor (`sys0/`)**
- [x] **Task 3.11: Device & Real-Time Non-Blocking I/O (`<vstd/io.h>`, `hw/`)**
- [x] **Task 3.12: Lazy Execution Pipelines & `vasync` (`<vstd/execution.h>`)**
- [x] **Task 3.13: Hardware-Aware SIMD Vectorization (`<vstd/simd.h>`)**
- [x] **Task 3.14: Contracts Library (`<vstd/contracts.h>`)**
- [x] **Task 3.15: Cohesion & Minimal-Binary Gate (`tests/integration/check_vstd_cohesion.sh`)**

---

## 📊 Phase 4: Measurement, Latency CI & Verification ("No Number, No Claim")
*(Host-only harnesses isolated under `host/include/host/` so `rt/` stays strictly `-ffreestanding -mno-sse`)*

- [x] **Task 4.1: Cycle-Accurate Microbenchmark Harness (`<host/bench_harness.h>`)**
  - `rdtsc` / `CNTVCT_EL0` cycle extraction (`rt_bench_read_cycles`, `rt_bench_compute_stats`) with deterministic p50/p99/p99.9 + teardown stats (`tests/unit_rt/TestBenchHarness.cpp`). *(Note: keep general container/systems benchmarks domain-neutral without requiring ML-specific metadata.)*
- [x] **Task 4.2: Survivor Reports as Build Artifacts (`compiler/src/` & `<host/survivor_report.h>`)**
  - `--effects-report`, `--branch-report`, `--mono-report`, and diff audit engine (`rt_survivor_diff_audit`, `tests/unit_rt/TestSurvivorReport.cpp`).
- [x] **Task 4.3: Latency Budget Gates (`<host/latency_gate.h>`)**
  - Fail-closed p50/p99/p99.9/teardown regression gate (`rt_latency_gate_check`, `tests/unit_rt/TestLatencyBudgetGate.cpp`).
- [x] **Task 4.4: External SMT Solver Discharge (`Z3` CLI / Bit-Vector & LIA Contract Verification)**
  - Enforced `Z3 >= 4.8.12` (64-bit) discovery in `CMakeLists.txt` (`-DZ3_EXECUTABLE=...`, `-DVERIOBJC_REQUIRE_Z3=OFF`), `scripts/install.sh`, and `.github/workflows/ci.yml` while keeping `rt/` strictly freestanding (`-ffreestanding -mno-sse`, zero process/libc dependencies).
  - Implemented safe POSIX `pipe` + `fork` + `execvp` `z3 -smt2 -in` execution and cross-version witness parsing (`Z3 4.8.12` `(model ...)` through `Z3 4.13+` and `(get-value ...)`) in `<host/smt_bridge.h>` (`rt_z3_discharge_smtlib2`) plus exact C bit-vector (`QF_BV`) contract verification in `compiler/src/SmtContractVerifier.cpp` (`--smt-verify`, `--smt-report`, `--smt-timeout-ms=<ms>`, `--z3-path=<path>`).
  - Verified all four solver outcomes (`Z3_UNSAT_PROVEN`, Goose-style `Z3_SAT_COUNTEREXAMPLE` naming function, `line:col`, `@post`, and concrete witness bindings, fail-closed `Z3_UNKNOWN_TIMEOUT`, and `Z3_SOLVER_UNAVAILABLE`) across `tests/unit_rt/TestSmtContractBridge.cpp`, `tests/plugin/positive/test_valid_smt_z3_proof.m`, `tests/plugin/negative/test_banned_smt_z3_counterexample.m`, `examples/vcontracts_bounds_proof.m`, and `examples/banned/valid_objc_contract_counterexample.m` (`rt_contract_eval_endpoints_stub` retained strictly as a clearly labeled non-SMT unit helper).

---

## 🔄 Phase 5: End-to-End Integration Verification

- [x] **Task 5.1: Network Processor Kernels & Audio DSP Examples Smoke Suite (`run_examples_smoke_test.sh`)**
- [x] **Task 5.2: Round-Trip `VOBJ` v1 Snapshot Persistence (`order_book_snapshot.c`, `TestTapeAndRelPtr.cpp`)**
- [x] **Task 5.3: Ternary Block Elaboration & Transitive Zero-Multiplication Gate (`ternary_glu_block.m`, `cfg_branch_move_router.m`)**
- [X] **Task 5.4: retired/migrated to project setun and TernaryTape.jl**
- [x] **Task 5.5: Mixed-Size Sealed Hierarchy Composition Test (Heterogeneous Arena Allocation + Upcast Tag Dispatch + One-Store Scope Reset)**
  - *Goal:* Prove sealed polymorphism, heterogeneous ivar sizes, stack-root escape policing, and one-store scope reset together in one end-to-end freestanding composition test.
  - *Deliverables (Red ➔ Green):*
    - Added `tests/integration/test_e2e_sealed_mixed_scope.m` (wired into `run_e2e_sealed_polymorphism_test.sh` / CTest `e2e_sealed_polymorphism_tests`) plus standalone `examples/sealed_mixed_scope.m` (wired into `run_examples_smoke_test.sh`), illegal upcast-escape corpus `examples/banned/valid_objc_sealed_upcast_escape.m` + `tests/plugin/negative/test_banned_escape_sealed_{span,compound_span,field_and_outparam}.m`, and updated `examples/README.md`.
    - Allocated concrete `@sealed @final` subclasses with differing ivar counts and byte sizes (`8B`, `16B`, `32B`) interleaved inside a single `VERIOBJC_SCOPED_STACK` arena on one `veriobjc_stack`, stored them in a `<vstd/span.h>` slice of superclass-typed pointers, and dispatched overridden selectors across the heterogeneous batch.
  - *Acceptance Criteria (Audit Trifecta):*
    - **Tag-switched dispatch & zero slicing:** Every superclass-pointer send resolves via `@__veriobjc_dispatch_<Class>__<Selector>` with all subclass ivars intact across differing object sizes; `nm` shows **zero** `objc_msgSend`, `objc_msg_lookup`, `__objc_exec_class`, `malloc`, or `free` symbols.
    - **One-store reset under heterogeneity:** Disassembly audit (`llvm-objdump -d` in `run_e2e_sealed_polymorphism_test.sh`) verifies scope exit restores `stack->top` to the scope mark via a single `movq` pointer store despite mixed concrete allocation sizes.
    - **Escape rejection:** Storing any upcast superclass pointer (directly or via `vspan_init` / compound-literal `vspan`) into an outer-scope variable, struct field, or out-parameter fails compilation under `CfgDataflowChecks.cpp` with a Goose-style root-escape diagnostic.
    - **Coverage:** Maintained 100.00% `llvm-cov` region/function/branch coverage on `rt/`.
- [x] **Task 5.6b: `VOBJ` v1 Single-Table Snapshot Persistence (`rt/`, `fixtures/vobj_v1/`)**
- [x] **Task 5.7: Host Tooling Isolation & Pure-CPU Round-Half-Up Ternary Fallback (`host/`, `<vstd/ternary.h>`)**

---

## 🧰 Phase 6: SDK Driver (veriobjc-cc), Scripting (vosh) & Package Manager (vpm)
*(Mapped to: `docs/veriobjc-poc-execution-plan.md` §0)*

### Block 6.0 — SDK Packaging, `veriobjc-cc` Driver, C99 Interop & Soundness Hardening
Real-world external consumer dogfooding and soundness audits surfaced ten usability, CI determinism, and verification sharp edges closed before `vosh` builds on top of the SDK:

- [x] **6.0.1 `cmake --install` SDK Layout & `veriobjc-cc` Compiler Wrapper (`CMakeLists.txt`, `tools/veriobjc-cc.in`, `scripts/install.sh`, `BUILDING.md`):**
  Installed a self-contained, relocatable prefix (`bin/veriobjc-cc`, `lib/veriobjc/libVeriObjCPlugin.so`, `lib/veriobjc/libveriobjc_rt.a`, `include/veriobjc/{rt,vstd,sys0,hw,host}`) alongside build-tree `build/bin/veriobjc-cc`. `veriobjc-cc` injects `-std=gnu23 -fblocks`, `-Xclang -load/-add-plugin veriobjc-check`, `-fpass-plugin` (omitted in `-E`/`-fsyntax-only` modes for `-Werror` cleanliness), and `-I` SDK headers (preserving user-site macro diagnostics), links `libveriobjc_rt.a` automatically when producing executables, forwards `--smt-*`/`--effects-report`/`--branch-report`/`--mono-report`/`--export-header-stdout`, and rejects `-fobjc-runtime=gnustep*` with an actionable error (`veriobjc_cc_sdk_tests`).
- [x] **6.0.2 Dangling COMDAT Guard in `StaticDispatchLowering` (`compiler/src/StaticDispatchLowering.cpp`):**
  Cleared `GO.setComdat(nullptr)` (and privatized `linkonce` `.objc_*` selector symbols) across `M.global_objects()` and skipped any referenced COMDAT before erasing `.objc_*` entries from `M.getComdatSymbolTable()`, eliminating the LLVM 23 ELF backend crash on live `@selector(...)` references (`tests/plugin/positive/test_valid_comdat_selector_guard.m`, `e2e_sealed_polymorphism_tests`).
- [x] **6.0.3 Runtime Archive Hygiene (`rt/src/veriobjc_runtime.c`, `CMakeLists.txt`):**
  Guarded the internal `veriobjc_runtime_*_test` disassembly probe wrappers behind `#ifdef VERIOBJC_ASM_PROBE`, added freestanding anchor `veriobjc_rt_abi_version`, and shipped `veriobjc_rt_static` (`libveriobjc_rt.a`, `-ffreestanding -mno-sse`) via CMake so `rt/src/veriobjc_runtime.c` compiles cleanly under `veriobjc-check`.
- [x] **6.0.4 Reject Unknown `annotate("veriobjc_*")` / `annotate("objc_*")` Spellings (`compiler/src/AstBanChecks.cpp`):**
  Implemented `VeriObjCVisitor::VisitDecl` allowlist verification emitting Goose-style diagnostics with canonical macro suggestions (`veriobjc_cold`, `veriobjc_pure`, `veriobjc_nolatency`, `veriobjc_export`) on any unrecognized `veriobjc_*` / `objc_*` `AnnotateAttr` (`test_banned_unknown_veriobjc_annotate.m`, `valid_objc_unknown_veriobjc_annotate.m`, `test_valid_canonical_annotations.m`).
- [x] **6.0.5 `@cold` Static Staging File Loader (`host/include/veriobjc_host_io.h`):**
  Implemented `veriobjc_host_load_file_staged` (`@cold @io @blocking`, `#if __STDC_HOSTED__`) backed strictly by caller-supplied static staging memory (returning `objc_vresult`-checked `veriobjc_host_io_result` + `veriobjc_host_slice_as_span` conversion to `vspan`, rejecting missing/empty/oversized files fail-closed with zero `malloc`/`free`) while preserving `<vstd/io.h>`'s freestanding zero-POSIX invariant (`TestHostIo.cpp`, `test_valid_host_staged_io.m`, `test_banned_host_io_in_default_fn.m`, `examples/host_staged_file_loader.m`, `valid_objc_host_io_outside_cold.m`).
- [x] **6.0.6 Domain-Neutral `-isystem` Freestanding C99 Header Interop Test (`tests/plugin/isystem_ext/synth_c99_frame.h`):**
  Added a synthetic single-file C99 frame header (statement-expression endian macros, C casts, `static inline` frame unpacker, and unannotated `extern` C prototype) included via `-isystem`, refined `VisitStmtExpr` (`isInSystemMacro`) and `CfgDataflowChecks` (`PointeeProv` separation for pointer fields vs embedded arrays), and verified both positive `@cold` staging + `VERIOBJC_SCOPED_STACK` handoff and negative `@nolatency` / adversarial pointee-escape rejections (`test_valid_isystem_c99_interop.m`, `test_banned_isystem_c99_in_nolatency.m`, `test_banned_escape_via_pointee_field.m`, `examples/isystem_c99_frame_stage.m`, `valid_objc_isystem_extern_in_nolatency.m`).
- [x] **6.0.7 Deterministic Freestanding Cohesion Gate (`tests/integration/check_vstd_cohesion.sh`, `scripts/install.sh`):**
  Eliminated the `SIGPIPE`/`pipefail` race with Clang builtin `<stddef.h>` (`long double`) by filtering `clang-23 -E` output via `# <line> "<file>"` markers down to repository headers only, verified a negative self-test injecting `float` into a temporary `rt` header copy fails closed (`rc != 0`), verified 25/25 consecutive runs pass deterministically, and fixed `libclang-${LLVM_VERSION}-dev` / `libclang-cpp${LLVM_VERSION}-dev` package names in `scripts/install.sh` & `INSTALL.md`.
- [x] **6.0.8 Transitive Helper-Sink Escape & Struct-Field Alias Use-After-Move (`compiler/src/CfgDataflowChecks.cpp`):**
  Extended interprocedural helper parameter summaries (`HelperParamSummary`) to track global and out-parameter escape sinks transitively across helper call chains (`test_banned_escape_via_helper_global.m`, `valid_objc_escape_via_helper_global.m`), and tracked `LinearTarget` (`(RootVD, FieldDecl*)`) alias provenance + `MemberExpr` move invalidation so reading through `&s` / `&s.field` after moving `s` or `s.field` fails closed (`test_banned_use_after_move_field_alias.m`, `valid_objc_use_after_move_field_alias.m`).
- [x] **6.0.9 Fail-Closed Zero-DSP Hardware Kernel Call Graph (`compiler/src/CfgDataflowChecks.cpp`):**
  Rejected indirect calls (function pointers / blocks) and bodyless non-`objc_vconstexpr` `extern` callees reachable directly or transitively from any `objc_hw_kernel` (`test_banned_hw_kernel_fnptr_call.m`, `test_banned_hw_kernel_extern_call.m`, `valid_objc_hw_kernel_fnptr_call.m`, `valid_objc_hw_kernel_extern_call.m`).
- [x] **6.0.10 Ban Raw Pointer Casts to `@sealed` / `@final` Classes (`compiler/src/AstBanChecks.cpp`):**
  Banned forging untagged `@sealed` / `@final` object pointers via raw pointer casts or unchecked downcasts outside `veriobjc_alloc_sealed` (allowing only `veriobjc_sealed_alloc` with matching `sizeof(Cls)`, valid derived-to-base Objective-C upcasts, and null pointer constants) so `veriobjc_sealed_tag(obj)` never reads out-of-bounds memory behind raw buffers (`test_banned_raw_cast_to_sealed.m`, `valid_objc_raw_cast_to_sealed.m`, `examples/vvector_inplace_batch.m`).
- [ ] **[Deferred] Task 6.0: `vosh` — Self-Hosted Zero-Boilerplate Scripting & Verification Runner (`tools/vosh/`)**
  - Written in **VeriObjC itself** (compiled in Stage 2 of CMake using `clang-23` + `libVeriObjCPlugin.so`, audited with `--effects-report` proving 0 allocations/syscalls outside `vosh_os_posix.m` `@cold @io` quarantine).
  - Supports `#!/usr/bin/env vosh` shebang execution, `#line`-preserving top-level snippet wrapping (pre-wired `VERIOBJC_SCOPED_STACK` scratch arena), and FNV-1a-64 content-addressed binary caching (`~/.cache/vosh/`) for millisecond re-runs.
  - Supports inline `//!` verification pragmas (`//! verify: smt, effects, branch`, `//! max-survivors: 0`) and `vosh --inspect <script.m>` TUI summary displaying Z3 `QF_BV` proof status, surviving effects, unproven branches, and `nm` zero-dispatch/zero-heap audit.

### Block 6.1 — Package Manager & Build Budget Runner (`vpm`) *(Deferred alongside Task 6.0 & Task 7a.6)*

- [ ] **[Deferred] Task 6.1: `vpm` Bootstrap & Content-Addressed Artifact Store**
  - Standalone CLI tool; pins the Clang/LLVM toolchain and manages a content-addressed store for verified `VOBJ` v1 snapshot images and build manifests (producer-agnostic, zero external repo coupling).
- [ ] **Task 6.2: Package Manifest & Compile-Time Budget Enforcement**
  - Enforces per-package instantiation bytes (Task 2.8.5), `vregex` DFA table bytes, and static arena budgets at build time.
- [ ] **Task 6.3: CI Survivor Report Archival & Diffing**
  - Automates per-commit `--effects-report`, `--branch-report`, and `--mono-report` artifact diffing via `rt_survivor_diff_audit` (Task 4.2).

---
## 🧵 Phase 7 (Draft): Low-Latency Library Kit (7a), Reference Demonstration (7b), Language-Property Hardening (7c), Spec/Stability Governance (7d) & Computational-Finance Lessons (7e)
*(Informed by real-world "wrap-the-OS" seam engineering practice (time, user-space networking, CPU pinning, custom memory allocators, busy-poll event loops, async persistence): the first tier is **library-only** — headers over already-shipped `rt/`/`vstd/`/`sys0/` primitives with zero compiler changes — so anyone can assemble a low-latency system from working examples; a reference application (Block 7b) dogfoods the kit end-to-end and produces the evidence; language-property hardening (Block 7c) is gated on that evidence rather than on waiting for external adoption. Type-vs-check scorecard: capability descriptors become opaque types now; `@nolatency` is documented as an effect on the function type (promotion deferred to 7c); `@steady`, `lmax`, and `@spin` remain checks; `vticks`/`vns` are already types. Per-task red/green with ban-corpus rows unchanged; annotations are earned by library usage, not designed upfront. Block 7d (dialect-spec freeze, stability governance, and registry/ABI CI automation, inspired by Hare's spec-first and release-policy discipline) is **order-independent** — it may start in any wave ahead of 7a–7c, and Block 7c promotions additionally require a ≥Stable tier grade from Task 7d.2.)*

### Block 7a — Low-Latency Library Kit (zero compiler changes; `<sys0/`, `<vstd/`, `host/`)

- [x] **Task 7a.1: Boot Calibration & Typed Clock Domains (`<sys0/time.h>`)**
  - One-time `@cold` calibration pinning the cycles→nanoseconds multiplier/offset at boot; strong types (`vticks`, `vns`, `<vstd/strong.h>` discipline) make cross-clock-domain mixing a compile error; documented drift/resolution contract per platform.
  - All unit tests run on an injected virtual tick source instead of wall time (deterministic under simulation).
- [x] **Task 7a.2: Opaque Boot Capability Types (`vcore_set`, `varena_cap`, `vmap_cap`)**
  - Nominal opaque structs with a private `payload_DoNotAccessDirectly` field in `<sys0/mem.h>` / `<sys0/mmu.h>`: direct access rejection **reuses the existing `vatomic` plugin ban** (zero new mechanism) and only `@cold @io` boot functions (`sys0_boot_reserve_cores`, `sys0_boot_reserve_arena`, `sys0_boot_map_dma`, `sys0_boot_map_from_arena`) produce sealed `SYS0_CAP_BOOT_SEAL` capabilities so zero-forged `{}` / `{0}` structs fail closed at runtime (documented in [`docs/veriobjc-lowlatency-frictions.md`](./docs/veriobjc-lowlatency-frictions.md) `LG-001` for Candidate 7c.2).
  - Freestanding fallback: `sys0_arena_cap_bind_stack` / `sys0_map_cap_bind_stack` bind deterministically onto plain `veriobjc_stack` backing so CI stays hosted-toolchain-free and deterministic.
  - Ban-corpus rows: `tests/plugin/negative/test_banned_capability_direct_access.m`, `test_banned_capability_forged_init.m` (+ `examples/banned/valid_objc_capability_{direct_access,forged_init}.m`); valid: `test_valid_capability_boot_to_steady.m`, `examples/capability_boot_to_steady.m`.
- [x] **Task 7a.3: Hierarchical Timing Wheel & Deadlines (`<vstd/timer.h>`)**
  - Hoisted pure nominal `vticks` / `vns` strong types + branchless arithmetic/comparison helpers (`{add, sub, lt, eq, le, gt, ge}`) into `rt/include/veriobjc_runtime.h` so `<vstd/timer.h>` stays cleanly in `vstd` without importing `sys0/`.
  - Implemented constant-bounds radix-$2^B$ hierarchical timing wheel (`vtimer_wheel_def`, `vtimer_wheel_init`, `vtimer_wheel_schedule`, `vtimer_wheel_advance`, `vtimer_wheel_cancel`), saturating `vdeadline` / `vdeadline_after` / `vdeadline_expired`, and bounded `vtimer_spin_until` over injected virtual tick sources with zero `/`, `%`, or `*` on hot paths and named fail-closed `vtimer_status_t` diagnostics (`TestVstdTimer.cpp`, `test_valid_timer_wheel_deadlines.m`, `test_banned_timer_blocking_in_nolatency.m`, `examples/timer_wheel_deadlines.m`, `valid_objc_timer_blocking_in_nolatency.m`).
- [x] **Task 7a.4: Step-Based Runloop & Pollables (`<vstd/runloop.h>`)**
  - Implemented deterministic busy-poll event-loop engine (`vrunloop_def`, `vrunloop_init`, `vrunloop_register`, `vrunloop_step`, `struct vrunloop_step_result`) plus direct bounded primitive adapters (`vrunloop_drain_spsc`, `vrunloop_drain_dma_ring`, `vrunloop_poll_timers`) over shipped Task 3.8 (`vspsc_channel`), Task 3.11 (`vdma_ring`), and Task 7a.3 (`vtimer_wheel`) headers with explicit Contract Scorecard bounds (`1 <= budget <= MaxWorkPerPollable <= VRUNLOOP_LMAX_CAP`, failing closed on `0` or over-budget config/pollable return and clock regression).
  - Verified `@blocking` / `@alloc` calls inside `veriobjc_nolatency` runloop steps are rejected by the shipped Task 2.8.1 effect gate (`test_banned_runloop_blocking_in_step.m`, `test_banned_runloop_alloc_in_step.m`, `valid_objc_runloop_blocking_in_step.m`, `examples/runloop_step_pollables.m`), and logged `LG-002` in [`docs/veriobjc-lowlatency-frictions.md`](./docs/veriobjc-lowlatency-frictions.md) for Candidate 7c.1 (`effect-carrying function types`).
- [x] **Task 7a.5: Ring Traffic Journal & Bit-Exact Replay (`<vstd/journal.h>`, `host/`)**
  - Implemented 64-byte cache-line content-addressed ring traffic journal (`struct veriobjc_journal_record_v1`, `VERIOBJC_JOURNAL_V1_TAG`, `veriobjc_journal_record_hash` in `rt/include/veriobjc_runtime.h`; `vjournal_def`, `vjournal_init`, `vjournal_append_raw`, `vjournal_send_spsc`, `vjournal_submit_dma`, `vjournal_to_bytes`, `vjournal_validate_bytes` in `<vstd/journal.h>`) with self-declared overhead constants (`32B` metadata + `32B` payload per record + `24B` `veriobjc_tape_header`).
  - Implemented host replay & bit-exact `VOBJ v1` state verifier (`<host/journal_replay.h>`, `rt_journal_replay_and_verify_vobj`) emitting named Goose-style divergence diagnostics (`RT_JOURNAL_REPLAY_ERR_STATE_DIVERGENCE`), plus golden corpus `fixtures/journal_v1/{accept,reject}` (`.bin` + `.json`), `TestVstdJournal.cpp`, `test_valid_journal_steady.m`, `test_banned_journal_host_load_in_nolatency.m`, `examples/journal_ring_replay.m`, and `valid_objc_journal_host_load_in_nolatency.m`.
  - *Tier note:* in 7a, determinism is a **tested convention** (fixtures catch drift); the checked-property version is 7c.4.
  - *Wave-boundary closeout:* Block 7a (`7a.1`–`7a.5`) Audit Trifecta, `--effects-report`, `nm`/`llvm-objdump`, and Part B/C handoff recorded in [`docs/phase-7a-review-audit.md`](./docs/phase-7a-review-audit.md).
- [ ] **[Deferred — rides Task 6.1 `vpm`] Task 7a.6: `vpm init --template=lowlatency` Starter Skeleton**
  - A working end-to-end example composing 7a.1–7a.5: boot phase (`@cold` staging + capability reservation) → steady runloop with ring pair + timing wheel → journaling + offline replay; the onboarding artifact for "anyone can start a low-latency project."
- [x] **Task 7a.7: Hardware Tick Probe — Literal-100% Coverage Closeout (`<sys0/time.h>`)**
  - Closes the sole Block 7a coverage gap recorded in [`docs/phase-7a-review-audit.md`](./docs/phase-7a-review-audit.md): the 4-line hardware `sys0_read_ticks()` (`lines 70–73`, calling `sys0_rdtsc`), intentionally unexecuted in deterministic unit tests per the Rule 10 virtual-clock rule (aggregate stood at `1171/1172` regions, `134/135` functions, `693/694` branches — the entire gap is this one function).
  - New dedicated host-side probe `tests/unit_rt/TestSys0HwTickProbe.cpp` (the Task 4.1 `TestBenchHarness.cpp` precedent: host tests are the sanctioned hardware-counter consumers), carrying an explicit header comment granting the Rule 10 exception **for this file only**: two successive `sys0_read_ticks()` calls must execute, and the second must be non-decreasing per the Task 7a.3 branchless `vticks` comparison helpers — no timing, cycle-count, or drift claims in prose (Rule 6: collect, claim nothing).
  - Red: `llvm-cov-23` on `sys0/include/sys0/time.h` reports the 4 lines unexecuted (98.73% regions baseline). Green: the probe executes them; the header reads 100.00% region/function/branch and the Block 7a nine-header aggregate reaches literal 100%.
  - Append-only audit addendum: a dated `Task 7a.7 Addendum` section in [`docs/phase-7a-review-audit.md`](./docs/phase-7a-review-audit.md) recording the new TOTAL row (supersession adds rows, never edits the original evidence, TTAPE v1.0 discipline).
  - Zero `compiler/` edits (Block 7a policy holds); no new CTest suite — rides `unit_rt_tests`.

### Block 7b — Reference Demonstration: HFT-Shaped Feed-Handler Pipeline (Dogfooding the Kit)

*Entry gate & execution guide (Part B #1):* Execution plan pinned in [`phase-7-tracks-7d-7e-7b-execution-guide.md`](./old_execution_guides/phase-7-tracks-7d-7e-7b-execution-guide.md) (§5, Waves B1–B2). Land the Block 7e kit components consumed by the pipeline first (`7e.1` `vblocklist`, `7e.4` `vbatch`, plus `7e.3`/`7e.5` for checkpointed/partitioned replay evidence); hold **zero `compiler/` edits** throughout Block 7b.

Rather than waiting for external adoption to validate Block 7a, the project builds its own demonstration: a self-contained, deterministic, HFT-shaped low-latency application assembled strictly from the 7a + 7e kit pieces. Its outputs — measurements, audit artifacts, and a friction log — are the evidence that gates Block 7c. (Portfolio precedent: the `vgeneric` frictions document, VG-001…VG-006; Phase 5 end-to-end integration examples, including the Task 5.2 `order_book_snapshot` lineage.)

- [x] **Task 7b.1: Reference Application Definition & Steady-Path Core (`examples/lowlatency/pipeline.m`)**
  - Implemented deterministic ITCH-shaped market-data feed decoder (`vresult` + exhaustive `vvariant`/`vmatch`) → `vblocklist` limit order book (`7e.1`) → `vtimer_wheel` TTL expiry (`7a.3`) → `vjournal` + `VOBJ v1` mid-run checkpoint (`7a.5`/`7e.3`) → `vbatch_exchange` cold audit handoff (`7e.4`) over `@cold @io`-calibrated/sealed `sys0/` capabilities (`7a.1`/`7a.2`) and `vrunloop_step` (`7a.4`) in [`examples/lowlatency/feed_book_pipeline.h`](./examples/lowlatency/feed_book_pipeline.h) and [`examples/lowlatency/pipeline.m`](./examples/lowlatency/pipeline.m) (**zero `compiler/` edits**).
  - Shipped all 7 standalone `v1` belief-test examples under [`examples/lowlatency/`](./examples/lowlatency/) (`blocklist_orderbook.m`, `arena_trace_sweep.m`, `false_sharing_bench.m`, `pipeline_batch_drain.m` + negative corpus [`valid_objc_pipeline_cold_drain_in_steady.m`](./examples/banned/valid_objc_pipeline_cold_drain_in_steady.m), `pipeline_checkpoint_replay.m`, `parallel_partitioned_determinism.m`, `model_product_static_dispatch.m`), wired into `run_examples_smoke_test.sh` (compiled `-O2 -Werror`, `nm`-audited, linked standalone without `-lobjc`, and executed on every CTest run) and `TestLowLatencyPipeline.cpp`.
- [x] **Task 7b.2: Friction Log (`docs/veriobjc-lowlatency-frictions.md`)**
  - Completed append-only friction entries `LG-001`..`LG-008` in [`docs/veriobjc-lowlatency-frictions.md`](./docs/veriobjc-lowlatency-frictions.md), recording every plugin/kit workaround encountered across `7a`, `7e`, and `7b.1` and resolving optional Task `7e.6` (`<vstd/expr.h>`) as **`reject` / skipped** (`LG-008`: zero intermediate allocations or temporaries in `-O2` `vspan`/`vblocklist` loops).
- [x] **Task 7b.3: Measurement & Audit Artifacts (Gate Evidence)**
  - Committed [`docs/phase-7b-gate-evidence.md`](./docs/phase-7b-gate-evidence.md), raw `M6` cycle/gate baseline [`fixtures/bench_7b3_lowlatency_v1.txt`](./fixtures/bench_7b3_lowlatency_v1.txt) (`RT_LATENCY_GATE_OK`), survivor audit (`0` steady-path `--effects-report` survivors across all 8 `examples/lowlatency/*.m` programs, `RT_SURVIVOR_DIFF_OK`), `nm`/`llvm-objdump` steady-path audit, literal `100.00%` `llvm-cov-23` coverage across all 14 `rt/`+`7a`+`7e` headers (`1,481/1,481` regions, `161/161` functions, `894/894` branches), and end-to-end replay goldens [`fixtures/journal_v1/accept/hft_pipeline_v1.{bin,json}`](./fixtures/journal_v1/accept/hft_pipeline_v1.json) + `hft_pipeline_v1_{ckpt,state}.{bin,json}` (with 856/856 single-byte mutation rejection in `TestLowLatencyPipeline.cpp`).
- [x] **Task 7b.4: Block 7c Justification Memo**
  - Graduated the dogfooded `7a` + `7e` substrates and `VOBJC-MEM-026`..`030` checks from `Experimental` $\rightarrow$ **`Stable`** in [`docs/stability.md`](./docs/stability.md) / [`docs/spec/stability.json`](./docs/spec/stability.json) (`17` monotone promotions, `0` regressions) and authored [`docs/phase-7c-justification-memo.md`](./docs/phase-7c-justification-memo.md): **`7c.1`** (`promote`), **`7c.2`** (`promote`), **`7c.3`** (`defer` to Phase 8 `8.0.1`/`8.3.1` `QF_BV` refinements), **`7c.4`** (`defer` until `7c.1` lands).

**Two-pass measurement model:** **v1** (this block) validates the 7a/7e library tier with the existing checks and feeds the 7b.4 memo; **v2** (Task 7b.5, after Phase 8) re-runs the same examples on the refinement-typed hot paths, so the v1→v2 artifact diff becomes Phase 8's zero-runtime-erasure evidence on a measured pipeline.

- [ ] **Task 7b.5: Post-Phase-8 Re-Baseline (the v2 measurement pass)**
  - Once Phase 8 Blocks 8.1–8.3 land: re-run the measured examples (and the pipeline) with `veriobjc_where` / `veriobjc_index` in the hot loops — same inputs, same declared budgets.
  - Commit the v1→v2 artifact diff (bounds branches eliminated from the assembly, outputs byte-identical, cycle delta) as proof of zero-runtime-erasure on a real measured pipeline; extends Task 8.3.2's audit from a synthetic example to a full artifact.

#### Examples roadmap (`examples/lowlatency/`; owned by Block 7b; wired into `run_examples_smoke_test.sh`, Task 5.1 lineage)

Each example validates one belief veriObjC makes about the world, carries a one-line provenance comment naming its motivating source (all designs veriObjC-native — domain inspiration only, zero ported code).

1. **`blocklist_orderbook`** (exercises 7e.1; continues the Task 5.2 `order_book_snapshot` lineage) — *v1*: price-level order book on `vblocklist` — growth-past-blocks pointer-survival audit, mark/rewind intraday scrollbacks, `VOBJ v1` snapshot round-trip re-fuzzed byte-by-byte. *Belief tested: pointer-stable growth without relocation is enforceable; arena wipe beats free; snapshots are mutation-hostile.*
2. **`arena_trace_sweep`** (exercises 7e.1 + Task 2.8; motivator: Ch. 10 tape discipline) — *v1*: write-once op trace on the steady arena — forward record, backward zero-allocation sweep against a mark. *Belief tested: the arena's memory model natively supports evaluate-then-adjoint-sweep; `nm` proves nothing ever left the data stack.*
3. **`false_sharing_bench`** (exercises 7e.2; motivator: Ch. 3.5 postmortem) **【measured: v1, re-measured v2】**: unpadded vs cache-line-padded partitioned counters through the Task 4.1/4.3 gate. *Belief tested: the padding annotation rule is worth having; the delta is the teaching number.*
4. **`pipeline_batch_drain`** (exercises 7e.4; ships with its negative-corpus pair) — *v1*: hot steady runloop + `@cold @io`-quarantined OS-blocking drain worker over SPSC channels + return channel. *Belief tested: all waiting lives outside the hot path, and the plugin proves it.*
5. **`pipeline_checkpoint_replay`** (exercises 7e.3) **【measured: may land in v2 — benefits most from 8.3.1 ghost indices】**: N virtual ticks → mark snapshots → reload mid-run checkpoint → bit-exact divergence-free replay against `fixtures/journal_v1/checkpoint/` goldens. *Belief tested: the world can be rewound to any mark, deterministically — the flagship demo.*
6. **`parallel_partitioned_determinism`** (exercises 7e.5; motivator: Ch. 7 skip-ahead/partitioned-randomness design) **【measured: v1, re-measured v2】**: four workers, disjoint `VERIOBJC_SCOPED_STACK` arenas, worker-index-seeded inputs; 4-worker output bit-identical to the serial run; zero locks, `nm`-audited. *Belief tested: determinism by construction, not synchronization — direct 7c.4 evidence.*
7. **`model_product_static_dispatch`** (exercises Task 2.3; motivator: Ch. 6 template-method model/product decoupling) — *any wave*: the same decoupling shape via `@sealed`/`@final` + static dispatch lowering. *Belief tested: object-oriented structure survives with zero-dispatch, zero-runtime code (`llvm-objdump -d` sweep).*

*Build order: v1 — 1 and 4 first (the pipeline's components), then 2; measured examples land in their marked pass; provenance notes attribute the motivating chapter without embedding sourced code.*

### Block 7c — Language-Property Hardening (gated on Block 7b evidence + `7d.2` stability tier)

*Entry gate (Part B #2):* No task in Block 7c enters planning or gets an execution guide until (a) the **Task 7b.4 Justification Memo** marks its candidate row `promote` backed by committed `7b.3`/`7e.5` artifacts, and (b) its substrate holds a `≥ Stable` tier grade in **Task 7d.2** (`docs/stability.md`). Absence of evidence = `defer`.

- [x] **Task 7c.1: Effect-Carrying Function Types (promote `@nolatency` from attribute to function-type property — gated by the 7b.4 memo)** *(Red: `00e51f4`, Green: [`veriObjC-block-7c-execution-guide.md`](./old_execution_guides/veriObjC-block-7c-execution-guide.md) Part 1)*
  - Implemented split-polarity function-pointer effect classification & subtyping in `compiler/src/AstBanChecks.cpp` over C23 `veriObjC(fn_effect(...))` `AttributedType` chains (`effectsAndGuaranteesFromPointee`, `effectsAndGuaranteesFromFnPtrType`, `verifyAllFnEffectConversions`): *guarantees* (`nolatency`, `pure` with `pure => nolatency`) flow contravariantly (`guarantees(F) >= guarantees(T)`), *permissions* (`cold`, `effect_alloc`, `effect_io`, `effect_blocking`, `effect_fence`, `effect_shared_retain`) flow covariantly (`permissions(F) <= permissions(T)`), and unannotated functions / unqualified pointers fail closed (**`VOBJC-META-015`**, stage `SEMA`).
  - Extended `inspectCallSiteEffects` and `@sealed` transitive `inspectMessageSendEffects` (`VOBJC-MEM-031`) to enforce indirect-call permissions/guarantees and reject unqualified indirect calls in `@nolatency` / `@pure` contexts (**`VOBJC-META-014`**, stage `SEMA`), with `100.00%` `llvm-cov` coverage on all new `7c.1` checker paths and zero hot-loop codegen overhead (`llvm-objdump -d` steady-path neutrality on `pipeline.m` and `pipeline_oo.m`).
  - Migrated all kit callback typedefs (`vrunloop_poll_fn`, `sys0_tick_source_fn`, `vtimer_tick_source_fn`, `vbatch_handler_fn`, `vbatch_cold_wait_fn`, `rt_journal_replay_step_fn`, and `hft_shim_replay_step_fn`), closed **`LG-002`** and **`LG-003`** in [`docs/veriobjc-lowlatency-frictions.md`](./docs/veriobjc-lowlatency-frictions.md), added [`examples/fn_effect_kit_callbacks.m`](./examples/fn_effect_kit_callbacks.m) + [`test_valid_fn_effect_subtyping.m`](./tests/plugin/positive/test_valid_fn_effect_subtyping.m) + 5 negative plugin tests + 2 dual-direction corpus twins, and graded `VOBJC-META-014`/`015` + `fn_effect_type_qualifiers` as `Experimental` in [`docs/spec/stability.json`](./docs/spec/stability.json).
- [x] **Task 7c.2: `@steady` Module-Level Phase Gate & Opaque-Capability Seal (gated by the 7b.4 memo; settled §2.0 scope in [`docs/steady-region-gate-spike.md`](./docs/steady-region-gate-spike.md))** *(Red: `3fb9394`, Green: [`veriObjC-block-7c-execution-guide.md`](./old_execution_guides/veriObjC-block-7c-execution-guide.md) Part 2)*
  - **7c.2.1 (`VOBJC-MEM-032`, stage `SEMA`):** Tagged `vcore_set`, `varena_cap` (`<sys0/mem.h>`), and `vmap_cap` (`<sys0/mmu.h>`) with internal `objc_opaque_cap` and implemented `verifyAllOpaqueCapAggregateInits()` in `compiler/src/AstBanChecks.cpp` rejecting direct `InitListExpr` and nested `ImplicitValueInitExpr` capability forgery outside `sys0/` runtime headers (`LG-001` static half closed; `VOBJC-MEM-020` and `SYS0_CAP_BOOT_SEAL` retained as defense in depth; [`test_banned_cap_initlist_forgery.m`](./tests/plugin/negative/test_banned_cap_initlist_forgery.m), [`valid_objc_cap_initlist_forgery.m`](./examples/banned/valid_objc_cap_initlist_forgery.m)).
  - **7c.2.2 (`VOBJC-MEM-033`, stage `SEMA`):** Implemented per-`FileID` `veriObjC(steady_begin);` / `veriObjC(steady_end);` phase gate (`verifyAllSteadyRegions()` in `compiler/src/AstBanChecks.cpp`) rejecting (a) unclosed, stray, or nested region markers (plus typo `-w` hard-fail self-test; `LG-019`), (b) any function or ObjC method defined in a steady region that declares or transitively/indirectly/`@sealed`-dispatches `cold`, `effect_io`, `effect_blocking`, `effect_alloc`, `effect_shared_retain`, unannotated `extern`, or unqualified indirect calls, and (c) any non-capability, non-deeply-`const` `static` variable declared inside a steady region (file-scope or function-local; `volatile`, `_Atomic`, `_Thread_local`, shallow pointer-const `int * const`, and `const struct` with mutable pointees rejected) **plus** any `DeclRefExpr` from steady code (or transitive helpers) to an out-of-region mutable non-capability global (`LG-004` closed).
  - **7c.2.3 (Adoption, Governance & Zero-Delta Evidence):** Marked all steady regions across the OO flagship (`examples/lowlatency/classes/Hft*.m`, `pipeline_oo.m`, `pipeline_batch_drain.m`) for both hosted and bare-metal freestanding builds (`0` lines `llvm-objdump -d` diff across `12,973` lines of disassembly; `100.00%` `llvm-cov` coverage on new checker paths), added [`examples/steady_phase_barrier.m`](./examples/steady_phase_barrier.m) + [`test_valid_steady_region_and_cap_seal.m`](./tests/plugin/positive/test_valid_steady_region_and_cap_seal.m) + 4 negative plugin tests + 2 corpus twins, and graded `VOBJC-MEM-032`/`033` + `steady_begin`/`steady_end`/`objc_opaque_cap` `Experimental` in [`docs/spec/stability.json`](./docs/spec/stability.json).
- [ ] **Task 7c.3: Bounded-Loop & Bounded-Spin Checks Promoted (optional — gated by the 7b.4 memo)**
  - `lmax` loop bounds and the `@spin` worst-case budget promote from documented 7a.4 header contracts to enforced checks in `CfgDataflowChecks.cpp` (precedent: the `vasync_task_is_ready` busy-wait ban, Task 3.12); ban-corpus rows unchanged in name.
- [ ] **Task 7c.4: Determinism as Checked Property (optional — gated by the 7b.4 memo)**
  - For programs whose hot path is effect-bounded (7c.1) and whose time reads flow through injected tick sources: registered journaling + replay verifiability becomes a compiler-attested property, closing the tier gap left open by 7a.5.

### Block 7d — Dialect Specification, Stability Governance & Registry Automation (order-independent; Hare-inspired)

*(Rationale: Hare's most transferable practices are its normative language specification, its written release policy, and freestanding-as-first-class documentation. veriObjC today *is* `plan.md` + docs + the Task 2.7.1 ban registry; this block turns that into governed, CI-checked artifacts so the verification claim outlives any single contributor or model agent.)*

- [x] **Task 7d.1: `VeriObjC Dialect Specification v0` (`docs/spec/dialect-v0/`)**
  - Authored normative prose specification [`docs/spec/dialect-v0/README.md`](./docs/spec/dialect-v0/README.md) alongside machine-readable single-source-of-truth check catalog [`docs/spec/dialect-v0/checks.json`](./docs/spec/dialect-v0/checks.json) (`60` descriptors binding all `91` `tests/plugin/negative/*.m` files and all `49` `examples/banned/valid_objc_*.m` corpus files across `SEMA | AST | CFG | SMT`) and stdlib-Python generator [`scripts/gen_dialect_spec.py`](./scripts/gen_dialect_spec.py) emitting [`docs/spec/dialect-v0/generated-checks-table.md`](./docs/spec/dialect-v0/generated-checks-table.md).
- [x] **Task 7d.2: Stability Matrix & Release Policy (`docs/stability.md`)**
  - Authored [`docs/stability.md`](./docs/stability.md) defining the four governance tiers (**`Frozen` / `Stable` / `Experimental` / `Provisional`**) and break/migration rules across all `33` public headers (`rt/`, `vstd/`, `sys0/`, `hw/`, `host/`), `60` dialect checks, `10` `veriobjc-cc` flags, and wire formats (`VOBJ v1`, `Journal v1` + fixture corpora), alongside per-symbol JSON / YAML-1.2 manifest [`docs/spec/stability.json`](./docs/spec/stability.json).
- [x] **Task 7d.3: Diagnostic & Ban-Registry Compliance Automation (`tests/integration/check_diag_registry.sh`)**
  - Implemented [`scripts/verify_diag_registry.py`](./scripts/verify_diag_registry.py) + [`tests/integration/check_diag_registry.sh`](./tests/integration/check_diag_registry.sh) (CTest `diag_registry_tests`) enforcing `generated-checks-table.md` byte-exact sync, zero orphan/duplicate negative or corpus tests, live `clang-23` + `libVeriObjCPlugin.so` diagnostic substring verification across all `140` compilations, and 4 built-in negative self-tests.
- [x] **Task 7d.4: ABI & Symbol Freeze Audit (`tests/integration/check_rt_symbols.sh`)**
  - Committed golden exported symbol surface [`rt/abi/libveriobjc_rt_v1.symbols`](./rt/abi/libveriobjc_rt_v1.symbols) (`ABI_VERSION: 1`, `R veriobjc_rt_abi_version`) and [`tests/integration/check_rt_symbols.sh`](./tests/integration/check_rt_symbols.sh) (CTest `rt_symbols_tests`) enforcing exact exported-symbol match, `veriobjc_rt_abi_version` anchor consistency, zero undefined symbols (`U`), zero forbidden heap/ObjC/block symbols, and 4 built-in negative self-tests.
- [x] **Task 7d.5: Bare-Metal Chapter & Freestanding CI Job**
  - Authored [`docs/writing-for-bare-metal.md`](./docs/writing-for-bare-metal.md) covering freestanding compiler flags (`-ffreestanding -nostdlibinc -mno-sse -nostdlib`), the five-layer architecture (`host/` excluded), `sys0/` substrate, `@cold` sealed capability reservation $\rightarrow$ steady `VERIOBJC_SCOPED_STACK` handoff, and linking without `libc`/`libobjc`.
  - Implemented [`tests/integration/check_bare_metal_freestanding.sh`](./tests/integration/check_bare_metal_freestanding.sh) + [`tests/integration/test_bare_metal_steady_composed.m`](./tests/integration/test_bare_metal_steady_composed.m) (CTest `bare_metal_freestanding_tests` + dedicated step in `.github/workflows/ci.yml`), sweeping all `27` freestanding headers, compiling & `nm`-auditing steady-path C/ObjC examples, linking & executing a `-nostdlib -static -Wl,-e,_start` bare-metal ELF (`0` undefined symbols, `0` `%xmm` ops), and running 4 negative self-tests.
- [x] **Task 7d.6: Stability-Grade CI Guard (optional)**
  - Implemented [`scripts/check_stability_tiers.py`](./scripts/check_stability_tiers.py) + [`tests/integration/check_stability_tiers.sh`](./tests/integration/check_stability_tiers.sh) (CTest `stability_tiers_tests`) enforcing zero ungraded headers/checks/flags, `clang-23 -H` header-closure monotonicity, per-symbol upward-tier-inversion rejection ("no upward vegetables" across `625` parsed top-level symbols, including mixed-tier `rt/` and `sys0/` headers), `--diff` tier-regression reporting, and 6 negative self-tests.

### Block 7e — Computational-Finance Lessons Applied (rides Blocks 7a/7b; source: Antoine Savine, *Modern Computational Finance: AAD and Parallel Simulations*, Wiley 2019 — Ch. 3 parallel C++, Ch. 10 AAD tape memory management, Ch. 13 check-pointing, Ch. 15 expression templates)

*(Rationale: quantitative-finance low-latency practice independently arrived at several of veriObjC's allocator shapes — the book's write-once, mark/rewind, wholesale-wiped tape is functionally the arena + one-store scope reset design — and supplies four concrete, testable additions the kit lacks. Examples exercising these additions live in Block 7b's roadmap; 7e's own acceptance is unit-level tests + ban-corpus rows. All tasks follow the standing red/green + audit-trifecta discipline.)*

- [x] **Task 7e.1: Pointer-Stable Growable Blocklist (`<vstd/blocklist.h>`)**
  - Implemented segmented fixed-capacity power-of-two block storage (`vblocklist_def`, `vblocklist_init`, `vblocklist_push`, `vblocklist_push_slot`, `vblocklist_at`, `vblocklist_mark`, `vblocklist_rewind`, `vblocklist_block_as_span`) bumping segments from `veriobjc_stack` with zero element relocation, zero per-element destruction, and $O(1)$ one-store arena + logical rewind (`movq %r8, 0x8(%rcx)` verified via `llvm-objdump -d`, `100.00%` region/function/branch coverage in `TestVstdBlocklist.cpp`).
  - Registered `"objc_vblocklist:"` in `AstBanChecks.cpp`, static capacity ceiling `VOBJC-MEM-027` in `ContainerChecks.cpp`, and finite-height CFG dataflow checks in `CfgDataflowChecks.cpp` for across-rewind element-pointer & `vspan`-view invalidation (`VOBJC-MEM-028`) and strict LIFO mark/rewind ordering (`VOBJC-MEM-029`) across `test_valid_blocklist_grow_mark_rewind.m`, `test_banned_blocklist_{capacity_overflow,ptr_across_rewind,rewind_past_newer_mark}.m`, `examples/blocklist_mark_rewind.m`, and `valid_objc_blocklist_{capacity_overflow,ptr_across_rewind,rewind_past_newer_mark}.m`.
- [x] **Task 7e.2: False-Sharing Discipline (`<vstd/pad.h>` + annotation rule + Phase 4 experiment)**
  - Implemented `<vstd/pad.h>` (`VERIOBJC_CACHELINE_BYTES = 64`, `valign_cacheline`, `vcacheline_slot_def`, `veriobjc_partitioned`, `vpad_is_cacheline_aligned`, `100.00%` coverage in `TestVstdPad.cpp`) plus AST layout enforcement `VOBJC-MEM-030` (`checkPartitionedRecord` in `AstBanChecks.cpp`) requiring 64-byte alignment, distinct cache-line field offsets, and 64-byte array-element strides on `veriobjc_partitioned` structs (`test_valid_partitioned_cacheline.m`, `test_banned_unpadded_partitioned_struct.m`, `examples/pad_partitioned_counters.m`, `valid_objc_unpadded_partitioned_struct.m`).
  - Recorded raw unpadded vs. `vcacheline_slot_def` cycle distributions (`p50`/`p99`/`p99.9`) via `<host/bench_harness.h>` in [`fixtures/bench_7e2_false_sharing.txt`](./fixtures/bench_7e2_false_sharing.txt) ("collect, claim nothing").
- [x] **Task 7e.3: Checkpointed Journal Replay (extends 7a.5)**
  - Added 32-byte `struct veriobjc_journal_checkpoint_v1` (`VERIOBJC_JOURNAL_SRC_CHECKPOINT = 3`, `VERIOBJC_JOURNAL_CHK_MAGIC`) in `rt/include/veriobjc_runtime.h`, steady-safe `vjournal_mark_checkpoint` in `<vstd/journal.h>`, and $O(\text{events since mark})$ host verifier `rt_journal_replay_from_checkpoint_vobj` in `<host/journal_replay.h>` enforcing checkpoint header/hash/state-byte binding and contiguous `seq_no` verification (`100.00%` coverage across both headers).
  - Committed trust model + positive/negative golden corpus [`fixtures/journal_v1/checkpoint/`](./fixtures/journal_v1/checkpoint/) (`README.md`, `accept/`, `reject/` `.bin` + `.json`), `test_valid_journal_checkpoint.m`, `test_banned_checkpoint_replay_in_nolatency.m`, `examples/journal_checkpoint_replay.m`, and `valid_objc_checkpoint_replay_in_nolatency.m`.
- [x] **Task 7e.4: Batch Executor on the Cold Side of the Barrier (`<vstd/batch.h>`)**
  - Implemented 100% freestanding `<vstd/batch.h>` (`vbatch_exchange_def`, steady `@nolatency` `vbatch_submit_steady` / `vbatch_poll_completions_steady`, and `@cold @io @blocking` `vbatch_cold_drain_batch`) paired with hosted `<host/batch_worker.h>` (`rt_batch_os_yield_or_sleep_cold`), proving bidirectional SPSC steady $\leftrightarrow$ cold quarantine (`100.00%` coverage in `TestVstdBatch.cpp` including 2-pthread bidirectional backpressure round-trips; `test_valid_batch_drain_quarantine.m`, `test_banned_batch_{wait_in_steady,submit_blocking}.m`, `examples/batch_cold_drain.m`, `valid_objc_batch_wait_in_steady.m`).
- [x] **Task 7e.5: Parallel Determinism by Input Partitioning (extends the 7c.4 design story)**
  - Implemented 100% freestanding `<vstd/partition.h>` combining counter-based SplitMix64 skip-ahead streams (`vdet_rng_at`, `vdet_rng_worker_item`), deterministic slice partitioning (`vpartition_compute_slice`), 64B-isolated `vpartition_table_def` (`veriobjc_partitioned` + `vcacheline_slot_def`), and canonical `0 .. NumWorkers - 1` `VOBJ v1` gathering (`vpartition_serialize_vobj`).
  - Verified bit-exact `VOBJ v1` output equality between 1-thread serial execution and 100 4-pthread parallel runs over disjoint `VERIOBJC_SCOPED_STACK` arenas with zero locks (`100.00%` coverage in `TestVstdPartition.cpp`, `test_valid_partitioned_determinism.m`, `test_banned_partition_dynamic_spawn.m`, `examples/partitioned_parallel_determinism.m`, `valid_objc_partition_dynamic_spawn.m`).
- [ ] **Task 7e.6 (optional, friction-log-gated — Skipped: no friction evidence, `LG-008`): Zero-Temporary Combinators over Spans (`<vstd/expr.h>`)**
  - Evaluated across `examples/lowlatency/` in Task `7b.2` (`LG-008` in [`docs/veriobjc-lowlatency-frictions.md`](./docs/veriobjc-lowlatency-frictions.md)): plain C23 `for` loops over `vspan` and `vblocklist` lower under `clang-23 -O2` to single-pass register loops with `0` intermediate allocations or temporaries (`docs/phase-7b-gate-evidence.md`). Skipped per the `plan.md` no-decorative-code rule.

*(Ordering: Block 7a is independent of Block 6.0 except 7a.6 riding Task 6.1; 7a.1 → 7a.3; 7a.5 feeds 7b.3 — 7e.1 and 7e.3 extend it; Block 7b gates Block 7c per the 7b.4 memo, with 7e.4 supplying the 7b pipeline topology and 7e.5 supplying 7c.4 design evidence; Block 7d is order-independent; Block 7f post-review hardening (`execution_guide-fixed-before-p8.md`) closes soundness, spelling, object-style, freestanding-link, and benchmark-gate gaps before Phase 8 starts at `8.0.1`; the examples' v2 re-baseline (7b.5) follows Phase 8 Blocks 8.1–8.3. Wave-boundary review artifacts apply per the standing process rule.)*

### Block 7f — Post-Review Hardening (`execution_guide-fixed-before-p8.md` & `old_execution_guides/object-style-examples-plan.md`; gates Phase 8)

*(Mirrored from [`execution_guide-fixed-before-p8.md`](./execution_guide-fixed-before-p8.md) and [`object-style-examples-plan.md`](./old_execution_guides/object-style-examples-plan.md) following the 6–7 December review. Completed task records above remain immutable; corrections to earlier audit/dashboard claims land as explicit numbered `7f.*` items below. Phase 8 starts at `8.0.1` only after `7f.5` and `7f.6` are closed and `LG-002`/`LG-003` have their closing tests.)*

- [x] **Task 7f.1: Quick Mechanical Fixes & Review Cosmetics** *(Red: `20fab44`, Green: `ae927f4`)*
  - Replace the five `| grep -q` pipelines under `set -euo pipefail` in `tests/integration/check_vstd_cohesion.sh` (preventing `SIGPIPE` exit `141` from masking early matches), and add a top-of-header `float` injection self-test on `rt/include/veriobjc_runtime.h`.
  - Replace the `&base_snap` vs `&base_snap` self-diff in `TestLowLatencyPipeline.cpp` with a live `--effects-report` survivor comparison against a committed baseline + an injected-regression failure test.
  - Deduplicate the double bare-metal gate execution in `.github/workflows/ci.yml`, sync the `plan.md` Progress Dashboard (including unticking skipped `7e.6` `[ ]` and closing `Task 5.4`'s bold `**`), confirm `"extra_plugin_args": ["--smt-verify"]` in `checks.json`, and pin `SEMA | AST | CFG | SMT` stage vocabulary across spec/guide docs.
- [x] **Task 7f.2: Freestanding `memcpy` / `memset` / `memmove` / `memcmp` in `libveriobjc_rt.a` & ABI `v2` Bump** *(Red: `2a37bab`, Green: `1722afc`)*
  - Implement `memcpy`, `memset`, `memmove` (`memcpy` undefined on overlap, `memmove` overlap-safe), and `memcmp` in a dedicated `-fno-builtin` `rt/src/veriobjc_mem.c` translation unit inside `libveriobjc_rt.a` (leaving builtins enabled elsewhere).
  - Exercise Task `7d.4`'s symbol-freeze protocol live: update `rt/abi/libveriobjc_rt_v1.symbols`, bump `veriobjc_rt_abi_version` (`1` → `2`), tighten `check_bare_metal_freestanding.sh` undefined-symbol rules, and append a numbered correction addendum to [`docs/phase-7a-review-audit.md`](./docs/phase-7a-review-audit.md).
  - Refactor `pipeline_batch_drain.m` and `pipeline_checkpoint_replay.m` onto the *"one program, two shim sets"* boundary (steady path never imports `host/`; explicit build macro at the single shim boundary; both hosted and freestanding branches compiled in CI with negative self-test on unguarded hosted `#include`; identical journal bytes asserted mechanically; link-level bare-metal ELF evidence stated honestly).
- [x] **Task 7f.3: Single Canonical Annotation Spelling — `veriObjC(...)` (Unlocks the `7c.1` Execution Guide)** *(Red: `61d8d55` / `3935dbe`, Green: `cb83d3b` / `c51c307` / closing sweep)*
  - Inventoried all `39` plugin tags (`23` user annotations + `16` internal container tags) in `dialect_surface` of [`docs/spec/stability.json`](./docs/spec/stability.json) and ran the Clang 23.1.5 `[[veriobjc::cold]]` + `Option A+: veriObjC(...)` + `clangd-23` spikes ([`docs/annotation-spelling-inventory-and-spike.md`](./docs/annotation-spelling-inventory-and-spike.md)).
  - Recorded the maintainer decision (`LG-009` in [`docs/veriobjc-lowlatency-frictions.md`](./docs/veriobjc-lowlatency-frictions.md)): unified variadic **`veriObjC(...)`** macro (`sealed`, `final`, `consumed`, `flat`, nested contracts `veriObjC(pre("..."), post("..."))` retiring `veriobjc_pre`/`vcontract_pre`, unified `veriObjC(fn_effect(...))` for `7c.1` function-pointer types, private `_VERIOBJC_*` plumbing, `vconstexpr`/`vtrait` declaration keywords routing through `veriObjC(...)`, conceptual `@cold` doc legend, and trailing-only placement on ObjC methods).
  - Swept all headers, `examples/` (+ [`examples/canonical_veriobjc_annotations.m`](./examples/canonical_veriobjc_annotations.m)), `tests/`, and plugin diagnostics, and added AST gate **`VOBJC-META-013`** ([`test_banned_noncanonical_annotation_spelling.m`](./tests/plugin/negative/test_banned_noncanonical_annotation_spelling.m), [`valid_objc_noncanonical_annotation_spelling.m`](./examples/banned/valid_objc_noncanonical_annotation_spelling.m)).
- [x] **Task 7f.4: Object-Style Slice of the Flagship ([`object-style-examples-plan.md`](./old_execution_guides/object-style-examples-plan.md) & [`docs/phase-7f4-object-vs-callback-comparison.md`](./docs/phase-7f4-object-vs-callback-comparison.md))**
  - [x] Step 0 *(Red: `c2d74d7`, Green: `18afb75`)*: Verified and enforced closed-world `@sealed` message-send effect checking (`VOBJC-MEM-031`, declaration-order independent in `finalizeTranslationUnitAudits()`), first-class `ObjCMethodDecl` body & `--effects-report`/`--branch-report` auditing, and fail-closed override restatement + Liskov effect non-widening across base classes and `@sealed` protocols (`VOBJC-DYN-019`, normative rule in [`docs/spec/dialect-v0/README.md`](./docs/spec/dialect-v0/README.md), `LG-010` in [`docs/veriobjc-lowlatency-frictions.md`](./docs/veriobjc-lowlatency-frictions.md), [`sealed_pollable_effect_dispatch.m`](./examples/sealed_pollable_effect_dispatch.m)).
  - [x] Steps 1–2 + Refactoring Sweep *(Red: `8b49fa5` / `f5d6074` / `a2872d5` / `006adf7`, Green: `c66860b` .. Phase 4 sweep in [`veriobjc-object-style-refactoring-plan-7f-4-sweep.md`](./old_execution_guides/veriobjc-object-style-refactoring-plan-7f-4-sweep.md))*: Implemented `@sealed` `HftPollable` hierarchy (fail-closed base `A5` + `HftQuoteTimerPollable`, `HftMarketDataRxPollable`, `HftBatchAckPollable`, `0` pointers into pipeline fields `B2`, stepped by `@final` `HftPollableRunloop` leaving `<vstd/runloop.h>` untouched), `@final` `HftFeedPipeline` (booted via `hft_oo_create_pipeline` `B6`; `LG-011`), `@final` `HftLedger` & `HftAuditChannel` (`B2`, canonical journal-input-first ordering `A3`), and single `@final` `HftOrderBook` (`B1`/`B3`–`B5`: owns both `vblocklist` & `vtimer_wheel`, drives both live execution and offline full/checkpoint replay, reclaims cancelled/expired slots across 65+ cycles `A1`, stores full 64-bit `order_id` `A2`, refuses wheel-overflow adds `A4`, tracks unknown modify/cancel `A6`, and follows the standardized 3-way `vresult`/value/`bool` error protocol `B8`) in [`feed_book_pipeline_oo.h`](./examples/lowlatency/feed_book_pipeline_oo.h), [`feed_book_pipeline_compat_v1.h`](./examples/lowlatency/feed_book_pipeline_compat_v1.h) (`B7`), & [`pipeline_oo.m`](./examples/lowlatency/pipeline_oo.m), paired with [`valid_objc_orderbook_unchecked_add_vresult.m`](./examples/banned/valid_objc_orderbook_unchecked_add_vresult.m).
  - [x] Steps 3–4 *(Post-Sweep Evidence & Decision: [`docs/phase-7f4-object-vs-callback-comparison.md`](./docs/phase-7f4-object-vs-callback-comparison.md), linked from [`docs/phase-7b-gate-evidence.md`](./docs/phase-7b-gate-evidence.md) §5)*: Verified `0` steady survivors across all steady/init Objective-C methods (`--effects-report`), `0` indirect hot-step calls (`llvm-objdump -d` tag-switch inlining across both `VClock` and `HftPollable`), `0` ObjC runtime/heap symbols (`nm`), and `0` undefined symbols / `0` `%xmm` ops in the bare-metal freestanding link (`check_bare_metal_freestanding.sh`); logged `LG-011`..`LG-018` (`7f.6`, `7f.6b`, `7c`, Phase 8); adopted the struct-or-class test + 3-way error protocol in [`examples/README.md`](./examples/README.md); confirmed `7f.5`/`7c.1` remain necessary for C-header function-pointer callbacks (`LG-002`/`LG-003`); converted [`examples/batch_cold_drain.m`](./examples/batch_cold_drain.m), [`examples/lowlatency/pipeline_batch_drain.m`](./examples/lowlatency/pipeline_batch_drain.m) (`LG-017` closed), [`examples/lowlatency/pipeline_checkpoint_replay.m`](./examples/lowlatency/pipeline_checkpoint_replay.m), [`examples/runloop_step_pollables.m`](./examples/runloop_step_pollables.m) (`Experimental` `<vstd/runloop_sealed.h>`), [`examples/timer_wheel_deadlines.m`](./examples/timer_wheel_deadlines.m) & [`examples/clock_domain_calibration.m`](./examples/clock_domain_calibration.m) (`Experimental` `<vstd/clock_sealed.h>`), and filled hollow classes across [`veriObjC-oo-refactoring-2.md`](./old_execution_guides/veriObjC-oo-refactoring-2.md) (`Steps 1`–`11`); and added `"one object-style workload"` to `Stable` entry criteria in [`docs/stability.md`](./docs/stability.md) §4.
- [x] **Task 7f.5: Close the Indirect-Call Soundness Hole (Fail-Closed Effects & Escape + `Stable` Tier Reconciliation)** *(Joint with `7c.1`; Escape Red: `69ea42d`, Green: `VOBJC-MEM-034`)*
  - Implemented `VOBJC-MEM-034` (stage `CFG`) in `compiler/src/CfgDataflowChecks.cpp` rejecting any scope-rooted data-stack reference (`ArgP.Depth > 0`: `veriobjc_stack_alloc`, local arrays/addresses, `vspan` views, scoped `@sealed` pointers, or branch-joined stack pointers) passed to an indirect function-pointer call ([`test_banned_escape_via_indirect_call.m`](./tests/plugin/negative/test_banned_escape_via_indirect_call.m), [`valid_objc_escape_via_indirect_call.m`](./examples/banned/valid_objc_escape_via_indirect_call.m), [`test_valid_indirect_call_non_stack_args.m`](./tests/plugin/positive/test_valid_indirect_call_non_stack_args.m), [`examples/indirect_call_escape_quarantine.m`](./examples/indirect_call_escape_quarantine.m); `100.00%` `llvm-cov` coverage), complementing `7c.1`'s unqualified indirect-call ban (`VOBJC-META-014`), split-polarity `fn_effect` subtyping (`VOBJC-META-015`), and `hft_vclock_read_cb_` `veriObjC(pure, nolatency)` annotation.
  - Recorded the complementary per-callback-family disposition (`@sealed` classes vs. `7c.1` `veriObjC(fn_effect(...))`) in [`docs/phase-7f4-object-vs-callback-comparison.md`](./docs/phase-7f4-object-vs-callback-comparison.md) §4, verified `LG-001`..`LG-004` closed ahead of tier reconciliation so zero `Stable` headers carry open soundness entries (`0` demotions), and codified the normative Friction-Log Graduation & Demotion Rule in [`docs/stability.md`](./docs/stability.md) §4 & §6.
- [x] **Brought-Forward Phase 9 Gates: Tasks `9.1.1` (Valid-Mutant Gate) & `9.1.2` (Metamorphic Reordering Gate)**
  - Run in CI ahead of `7c.1`/`7c.2` & `7f.6` (`tests/integration/check_valid_mutants.sh`, `tests/integration/check_metamorphic_differential.sh`) to prove order-invariance and differential runtime semantics mechanically.
- [x] **Task 7f.6: Unrun Probe Shapes & `--opaque-report` Debt Gate** *(Red: `b40631f`, Green: `VOBJC-MEM-001`, `VOBJC-MEM-005`, `VOBJC-DYN-018`, `VOBJC-MEM-014`, `VOBJC-META-013`, `--opaque-report`)*
  - Closed all eight probe shapes with Red $\rightarrow$ Green negative, valid-twin, dual-direction ban-corpus, and `9.1.1`/`9.1.2` order-invariance verification: (1) monotone SCC fixpoint `getCallableParamSummary` eliminating recursive helper summary caching order-dependence ([`test_banned_escape_recursive_helpers.m`](./tests/plugin/negative/test_banned_escape_recursive_helpers.m), [`valid_objc_escape_recursive_helpers.m`](./examples/banned/valid_objc_escape_recursive_helpers.m)); (2) array-element (`arr[i]`) linear move and pool-free aliasing ([`test_banned_use_after_move_array_slot.m`](./tests/plugin/negative/test_banned_use_after_move_array_slot.m), [`valid_objc_use_after_move_array_slot.m`](./examples/banned/valid_objc_use_after_move_array_slot.m)); (3) fail-closed `veriobjc_sealed_alloc` `sizeof(DstClass)` + 16-bit FNV-1a type-tag validation ([`test_banned_sealed_alloc_bad_size_or_tag.m`](./tests/plugin/negative/test_banned_sealed_alloc_bad_size_or_tag.m), [`valid_objc_sealed_alloc_bad_size_or_tag.m`](./examples/banned/valid_objc_sealed_alloc_bad_size_or_tag.m)); (4) indirect-call stack-reference escape (`VOBJC-MEM-034`, including un-scoped `veriobjc_stack_alloc` arena references); (5) `LG-005` path-sensitive `clang::CFG` set-intersection dominance for `vresult` guard clauses (`return`, `continue`, `break`, `&&`, `||`, `?:`, boolean equality; [`test_banned_vresult_nonaborting_guard.m`](./tests/plugin/negative/test_banned_vresult_nonaborting_guard.m)); (6) `--opaque-report` zero-unanalyzed-construct audit flag (`Experimental` in [`docs/spec/stability.json`](./docs/spec/stability.json), gated at `Opaque: 0 (fully-analyzed)` across flagship steady methods with an injected `@inline-asm` regression self-test); (7) `LG-012` `ObjCIvarRefExpr` + closed-world `@sealed`/`@final` `ObjCMessageExpr` escape summaries paired with `LG-011` active-`VERIOBJC_SCOPED_STACK` arena-provenance reconciliation (retiring the compound-literal `hft_oo_create_pipeline` macro in [`HftFeedPipeline.h`](./examples/lowlatency/HftFeedPipeline.h); [`test_banned_escape_objc_ivar_and_method_sink.m`](./tests/plugin/negative/test_banned_escape_objc_ivar_and_method_sink.m), [`valid_objc_escape_objc_ivar_sink.m`](./examples/banned/valid_objc_escape_objc_ivar_sink.m)); and (8) `LG-018` `Preprocessor::getMacroDefinitionAtLoc` kit-header macro provenance in `VOBJC-META-013`, deleting `kAllowedMacros[]` and rejecting spoofed `*_def` names ([`test_banned_spoofed_kit_def_macro.m`](./tests/plugin/negative/test_banned_spoofed_kit_def_macro.m), [`valid_objc_spoofed_kit_def_macro.m`](./examples/banned/valid_objc_spoofed_kit_def_macro.m), [`examples/probe_shapes_and_opaque_audit.m`](./examples/probe_shapes_and_opaque_audit.m)).
- [x] **Task 7f.6b: Header-Closed Multi-TU `@sealed` / `@final` Lowering (`LG-016`)** *(Red: `5a657fd`, Green: `VOBJC-META-017`)*
  - *Design Note & Dated Amendment (13 Dec 2026 — Option 1 locked & landed):* Closed `LG-016` structurally without hand-maintained rosters, LTO, or dynamic dispatch by enforcing **same-`FileID` `@sealed` families (`VOBJC-META-017`)**: every `@interface` whose transitive superclass chain reaches a `@sealed` root must reside in the exact same `FileID` as the `@sealed` root's `@interface` (rejecting out-of-header `.h` subclasses, TU-local `.m` subclasses of header-defined `@sealed` bases, and chained out-of-header `@sealed` subclasses in [`test_banned_out_of_header_sealed_subclass.m`](./tests/plugin/negative/test_banned_out_of_header_sealed_subclass.m) and [`valid_objc_out_of_header_sealed_subclass.m`](./examples/banned/valid_objc_out_of_header_sealed_subclass.m)), with a **compiler-derived** (never annotated) exemption solely when the entire hierarchy declares zero methods (`VVectorItem` `vgeneric` structural marker — adding a single method anywhere in the hierarchy automatically pulls it back under the same-`FileID` rule). Consolidated the 4 `HftPollable` `@interface`s into [`HftPollable.h`](./examples/lowlatency/HftPollable.h), added `VStepClock` to [`<vstd/clock_sealed.h>`](./vstd/include/vstd/clock_sealed.h) and `vrunloop_sealed_decl`/`vrunloop_sealed_impl` to [`<vstd/runloop_sealed.h>`](./vstd/include/vstd/runloop_sealed.h), deleted `examples/lowlatency/classes/hft_oo_unity.m`, promoted `.m` `@sealed`/`@final` `_i_*`/`_c_*` definitions to `ExternalLinkage` (and header-inline `@implementation` bodies to `LinkOnceODRLinkage`), synthesized ODR-identical `LinkOnceODRLinkage` `__veriobjc_dispatch_<Base>__<sel>` switches across TUs, flipped `lg016_multi_tu_sealed` + [`examples/multi_tu_sealed_dispatch.m`](./examples/multi_tu_sealed_dispatch.m) green, and compiled all 10 `examples/lowlatency/classes/Hft*.m` files as separate `.o` TUs across CMake, `run_examples_smoke_test.sh`, `check_bare_metal_freestanding.sh`, and `check_metamorphic_differential.py` *(revisit trigger: explicit roster option only if a single `@sealed` family grows large enough for header-coarsened rebuild time to matter)*.
- [x] **Task 7f.7: Benchmark Harness Hardening (No Re-Record Here)** *(Red: `d043ccf`, Green: `<host/bench_harness.h>`, `<host/latency_gate.h>`, `check_hotloop_insn_budget.sh`)*
  - Upgraded [`false_sharing_bench.m`](./examples/lowlatency/false_sharing_bench.m) to run 4 concurrent POSIX worker threads released simultaneously across atomic spin-barrier epochs (`rt_bench_run_contended_lanes`); enforced `>= 1,000` (`RT_BENCH_MIN_SAMPLES_P99`) and `>= 10,000` (`RT_BENCH_MIN_SAMPLES_P999`) sample floors with $O(N \log N)$ in-place heapsort (`rt_bench_compute_cpu_stats`); replaced arbitrary `50,000,000`-cycle ceilings with measurement-derived `rt_latency_derive_cpu_budget` + `rt_latency_gate_check_cpu` (`RT_LATENCY_GATE_UNGROUNDED_BUDGET`, `RT_LATENCY_GATE_INSUFFICIENT_SAMPLES`); added CPU provenance & record validation/formatting (`rt_bench_cpu_provenance`, `rt_bench_cpu_record`, `cycle_claim=recorded-only`, zero `dsp_mode` / `dollar_cents` filler); committed [`examples/lowlatency/hft_pipeline_bench.m`](./examples/lowlatency/hft_pipeline_bench.m) (`lowlatency_7b_hft_pipeline_8step_v1`); added deterministic `-O2` `llvm-objdump -d` hot-loop instruction, memory-operand, and zero-indirect-call CI gate ([`scripts/check_hotloop_insn_budget.py`](./scripts/check_hotloop_insn_budget.py), [`fixtures/hotloop_insn_budget_v1.json`](./fixtures/hotloop_insn_budget_v1.json), [`check_hotloop_insn_budget.sh`](./tests/integration/check_hotloop_insn_budget.sh)); and shipped negative injected-regression self-tests for every gate while keeping `fixtures/bench_7b3_lowlatency_v1.txt` untouched until `7f.9`.
- [x] **Task 7f.8: Thicker Byte-Parsing Reference Application** *(Red: `146905a`, Green: `38f69a5` + `compat_v1` retirement)*
  - *Dated Decision (13 Dec 2026 — Option 1 locked & landed):* Upgraded the multi-TU object-style flagship ([`examples/lowlatency/pipeline_oo.m`](./examples/lowlatency/pipeline_oo.m) + 10 `classes/Hft*.m` TUs) to variable-length little-endian byte wire framing (`16B` CANCEL, `24B` MODIFY/TRADE, `32B` ADD via `hft_oo_encode_wire_frame` / `hft_oo_parse_wire_bytes` with truncated, oversized, trailing-byte, and unknown-kind fail-closed tests), duplicate active `order_id` rejection (`HFT_BOOK_ERR_DUPLICATE_ID` / `HFT_REJECT_DUPLICATE_ID`), and a deterministic seeded `1,200`-message `v1.5` session (`hft_oo_generate_seeded_wire_packet` covering 64-slot full-book burst + capacity rejections, `>= 10` TTL expiries, `>= 10` duplicate-ID adds, unknown cancels/modifies/trades, `>= 9` live orders across mid-run checkpoint & final state, and `>= 20` acked cold-audit batches); committed bit-exact [`hft_pipeline_oo_v15{,_ckpt,_state}.{bin,json}`](./fixtures/journal_v1/accept/hft_pipeline_oo_v15.json) goldens (`2,099` records, `134,360` bytes) alongside untouched `hft_pipeline_v1*`; retired `examples/lowlatency/feed_book_pipeline_compat_v1.h` and all 6 compat-only `HftOrderBook` / `HftFeedPipeline` hooks in a dedicated atomic commit with a CI include guard in [`run_examples_smoke_test.sh`](./tests/integration/run_examples_smoke_test.sh); kept [`examples/lowlatency/pipeline.m`](./examples/lowlatency/pipeline.m) (`feed_book_pipeline.h`) frozen as the C-callback-surface canary; froze [`docs/phase-7f4-object-vs-callback-comparison.md`](./docs/phase-7f4-object-vs-callback-comparison.md) as `v1-vs-v1`; and re-audited all `Stable` promotions (`0` demotions in [`docs/stability.md`](./docs/stability.md)).
- [x] **Task 7f.9: Final `v1` Re-Baseline & Remaining Pre-Phase-8 Gates (`9.1.3` Totality Fuzzing, `9.3.3` TSAN)** *(Red: `cdda155`, Green: `scripts/record_bench_v1.sh`, `plugin_totality_fuzz_tests`, `tsan_concurrency_tests`)*
  - *Dated Decision (13 Dec 2026 — Provisional / Bare-Metal Fixture Split):* Shipped 1-command [`scripts/record_bench_v1.sh`](./scripts/record_bench_v1.sh) routing recordings strictly by detected machine provenance (`environment=bare-metal` + `isolcpus=...` $\rightarrow$ `fixtures/bench_7b3_lowlatency_v1.txt`; VM/container or `core_isolation=none` $\rightarrow$ [`fixtures/bench_7b3_lowlatency_v1_vm_provisional.txt`](./fixtures/bench_7b3_lowlatency_v1_vm_provisional.txt)); recorded all 4 `10,000`-sample benchmarks (`lowlatency_7b_hft_pipeline_8step_v1`, `lowlatency_7b_false_sharing_{unpadded,padded_64b}_v1`, `lowlatency_7b_partitioned_4lane_512p_v1`) with `cycle_claim=recorded-only` and verified provenance, sample floor, derived budgets, and `+1`-cycle failure in [`TestBenchHarness.cpp`](./tests/unit_rt/TestBenchHarness.cpp) (claim gate documented in [`docs/phase-7b-gate-evidence.md`](./docs/phase-7b-gate-evidence.md) §1.1); and wired CTest #15 `plugin_totality_fuzz_tests` (`9.1.3` — [`scripts/check_plugin_totality_fuzz.py`](./scripts/check_plugin_totality_fuzz.py), 240+ malformed/corrupted/truncated/cyclic `.m` inputs + 3 crash/ICE/timeout self-tests) and CTest #16 `tsan_concurrency_tests` (`9.3.3` — [`tests/integration/check_tsan_concurrency.sh`](./tests/integration/check_tsan_concurrency.sh), `-fsanitize=thread` over `<vstd/batch.h>`, `<vstd/partition.h>`, `false_sharing_bench.m`, and `parallel_partitioned_determinism.m` + intentional data-race self-test) ahead of Phase 8 (`8.0.1`).

### Block 7u — Pre-Phase-8 Usability, Actionable Diagnostics, Library Reference & Daily Object-Style Ergonomics
*(Governing guide: [`execution_guide-veriobjc-usability-pre-phase-8.md`](./execution_guide-veriobjc-usability-pre-phase-8.md). Baseline pin: git tag `coldstart-baseline` on `0486426` (`13 Dec 2026`) isolates the human `Step 1` cold-start test while **Lane B** (`7u.5`, `7u.7`, `7u.8`) lands immediately on `main`. Two hard gates relative to Phase 8: **`7u.5`** must complete before Phase 8's diagnostic-vocabulary expansion begins so every `8.x` check is born with `[<ID>]` + `--explain`, and **`7u.8`** must land before Phase 8 Block `8.1` edits `AstBanChecks.cpp` / `CfgDataflowChecks.cpp`; read-only `Task 8.0.1` may run in parallel at any time.)*

- [ ] **Task 7u.1 (`Step 1`, Lane A — Human Cold-Start Test on `coldstart-baseline` `0486426`):** Human tester with zero compiler-source access builds a ~200-line token-bucket / sealed-policy program from documents alone (`4h` time box), recording `UX-001+` stumbles + provenance (`0486426`, date, clone-to-hello and clone-to-done times) in `docs/veriobjc-usability-frictions.md` and `examples/coldstart/` (races against `main` triaged via `resolved-by <commit>` after re-running, never silently dropped).
- [ ] **Task 7u.2 (`Step 2`, Lane A — Fix the First Hour; depends on `7u.1`):** Plain `veriobjc-cc examples/hello_world.m -o hello && ./hello`, front-page hello-world quickstart, visible output in `sealed_mixed_scope.m`, pinned CI container/devcontainer, `veriobjc-cc --freestanding`, supported-platforms table, license holder confirmation, and `INSTALL.md` timing/distro boundary.
- [ ] **Task 7u.3 (`Step 3`, Lane A — Six-Chapter CI-Compiled Tutorial; depends on `7u.2`):** `docs/tutorial/` + `examples/tutorial/` (`Ch 1`–`Ch 6`, with `Ch 6` teaching same-header `@sealed` family + multi-TU `.m` `@implementation`s per `VOBJC-META-017` and two registered deliberate-error files), built and output-diffed in CI.
- [ ] **Task 7u.4 (`Step 4`, Lane C — Reorganize Documentation & Concept-to-Code Table; depends on `7u.3`):** `docs/{tutorial,guides,reference,design,evidence,frictions,archive}/` + `docs/README.md` index, 3-line provenance headers, `docs/reference/concept-to-code.md`, compile-or-tag fenced-block CI gate, and `docs/design/` banners.
- [x] **Task 7u.5 (`Step 5`, Lane B — Actionable Diagnostics & `veriobjc-cc --explain <ID>`; Phase 8 Gate #1):** *(Red: `bb441e0`, Green: `VERIOBJC_REPORT_CHECK` + `GeneratedCheckRegistry.inc` + `veriobjc-cc --explain` + `docs/first-week-errors.md`)*
  - *Diagnostic format amendment (13 Dec 2026):* Kept all existing error message bodies byte-identical so all `Stable` `diagnostic_substring` contracts in [`checks.json`](./docs/spec/dialect-v0/checks.json) hold untouched while prefixing every plugin error with `[<ID>] <existing message>` via compile-time-verified `VERIOBJC_REPORT_CHECK(CheckID, Loc, Fmt)` against generated [`GeneratedCheckRegistry.inc`](./compiler/include/veriobjc/GeneratedCheckRegistry.inc) (`75` registered descriptors including `VOBJC-MEM-035` for `@pure` effectful-call rejection) and emitting `note: VeriObjC approved replacement: <checks.json replacement> (see 'veriobjc-cc --explain <ID>')` whenever `replacement` is non-empty.
  - Captured live terminal output for the 10 most common checks; bound passing `positive_examples` for all `75` `checks.json` entries; shipped `veriobjc-cc --explain <ID>` (`Experimental` flag in `stability.json`, installed with `share/veriobjc/checks.json`) tested across all `75` check IDs in [`run_veriobjc_cc_sdk_test.sh`](./tests/integration/run_veriobjc_cc_sdk_test.sh); and authored CI-compiled [`docs/first-week-errors.md`](./docs/first-week-errors.md) verified against live compiler output by [`verify_diag_registry.py`](./scripts/verify_diag_registry.py).
- [ ] **Task 7u.6 (`Step 6`, Lane C — Testing, Debugging & Editor Recipes; depends on `7u.2`):** `docs/testing-your-code.md`, 3-command `examples/template/` starter project (retiring `7a.6` template debt), checked `-g -O0` `gdb`/`lldb` behavior across lowered `@sealed` sends, `clangd` `compile_commands.json` guide, and multi-TU CMake recipe in `BUILDING.md`.
- [x] **Task 7u.7 (`Step 7`, Lane B — `vstd/` Library Reference & Conventions):** *(Red: `77d249a`, Green: `vvector_def` + 26 header docblocks & `///` symbol docs + `docs/reference/vstd.md` + CTest #17 `vstd_reference_tests`)*
  - *Conventions locked (13 Dec 2026):* Codified the two-tier error split (`Tier 1`: `bool`/`_Nullable`/total primitives with at most one enumerable failure condition vs. `Tier 2`: `*_status_t`/`vresult` multi-failure subsystems, grandfathering `Stable` headers without breaking signatures); documented the single-container decision rule in [`<vstd/vector.h>`](./vstd/include/vstd/vector.h) (`vvector_def` for all value, struct, and pointer types of any capacity `N`, retaining `Stable` `VVector<T : VVectorItem *>` per the exception path solely for `vgeneric` constraint coverage and ABI continuity); locked lowercase `v<name>_def(...)` going forward by adding `vvector_def(...)` (`Experimental` in [`stability.json`](./docs/spec/stability.json)) while keeping `VVector_decl` as a deprecated `Stable` alias; added CI-compiled `@vstd-example-begin`..`@vstd-example-end` docblocks and 1-line `///` comments on all `211` public symbols across all `26` `vstd/` headers; and generated [`docs/reference/vstd.md`](./docs/reference/vstd.md) via [`scripts/gen_vstd_reference.py`](./scripts/gen_vstd_reference.py) enforced in CI by CTest #17 `vstd_reference_tests` ([`check_vstd_reference.sh`](./tests/integration/check_vstd_reference.sh)).
- [ ] **Task 7u.8 (`Step 8`, Lane B — Close Daily Object-Style Frictions `LG-015` $\rightarrow$ `LG-014` $\rightarrow$ `LG-013` & Derived Root Classes; Phase 8 Gate #2 before Block `8.1`):**
  - **`7u.8.1` (`LG-015`):** Permit TU-paired anonymous class extensions (`@interface Cls () ... @end`) for private Objective-C methods while keeping named categories banned (`VOBJC-DYN-006`).
  - **`7u.8.2` (`LG-014`):** Compile-time `veriObjC(abstract)` methods/bases rejecting concrete `@final` subclasses missing overrides and direct `veriobjc_alloc_sealed` of abstract bases, with explicit interaction tests against `VOBJC-META-017` (cross-TU ODR dispatch) and `VOBJC-MEM-031`.
  - **`7u.8.3` (`LG-013`):** Purely syntactic/CFG definite-assignment check proving every non-nullable `@private` collaborator ivar is assigned on every success return path (defined as `true` for `bool` initializers, non-`NULL` for factory pointers, `is_ok` for `vresult`, or normal exit for `void`) and rejecting steady message sends on unwired allocations (unanalyzed write shapes fail closed into `--opaque-report`; value-predicate invariants reserved for Phase 8 Block `8.2`).
  - **`7u.8.4` (Compiler-derived root classes):** Pass `-Wno-objc-root-class` in `veriobjc-cc` (and stock-Clang corpus twin compile lines), derive root-ness from `!ID->getSuperClass()` with zero new annotation tokens, retire `__attribute__((objc_root_class))` from kit headers/examples, and remove all three workarounds from `examples/lowlatency/classes/Hft*.m`.
- [ ] **Task 7u.9 (`Step 9`, Lane C — Front-Page, Dashboard, Stability & Bare-Metal QEMU Consistency; depends on `7u.2` & `7u.4`):** CI-verified `README.md` / `plan.md` counts, `Journal v1` tier alignment & outside-user `Stable` criterion in `docs/stability.md`, honest `recorded-only` benchmark labeling (`7f.9` claim gate), minimal `_start` + linker script + QEMU execution in CI, and issue templates.

---

## 🧬 Phase 8 (Draft): SMT-Backed Refinement & Index Types (`QF_BV`) — Zero-Runtime-Erasure Dependent-Type Ergonomics
*(Mapped to: `docs/veriobjc-type-system-and-metaprogramming-vmeta.md` & `compiler/src/SmtContractVerifier.cpp`. Origin: external design proposal, amended in review; sections below preserve the original task structure with inline *(Amendment: …)* design notes.)*

**Decision in review — middle ground only.** Full dependent types (Lean/Rocq-style) are rejected as contradicting four load-bearing design decisions: (1) *no manual proofs* — dependent types make the programmer write proof terms while the compiler merely checks; veriObjC's bet is the inverse (obligations discharge automatically via Z3 or fail closed); (2) *decidability as a boundary* — type-level computation under full dependency needs termination and universe machinery, the opposite of the fuel-bounded, fail-closed-on-the-undecidable pattern (`vconstexpr`, Task 2.5.5) — `QF_BV`'s decidability is what makes "fail closed" meaningful; (3) *mutability* — dependency over in-place mutation forces ownership/borrow machinery into Objective-C; the `Folded`/`Unfolded` discipline (Block 8.2) is the refinement world's answer (Liquid Haskell's substitution/scrutinee shape); (4) *the plugin architecture* — a dependent-type elaborator is a second compiler, not a plugin. Industrial precedent supports the middle ground: Liquid Haskell, SPARK Ada predicate aspects, Dafny, Rust Flux/Refine — SMT discharges obligations silently, with essentially no industrial C-family deployment of full dependent types.

**Siting & gates (amendment):** Phase 8 is a *sibling of the SMT track*, not dependent on Blocks 7a–7c; parts of it precede Phase 7 items. Two hard gates: (1) every refinement diagnostic enters the Task 7d.1 descriptor registry and passes the Task 7d.3 automated compliance gate — this is the largest diagnostic-vocabulary expansion the dialect has taken, and it must be born pre-wired or the dialect spec is stale on arrival; (2) Block 8.0 (reconciliation) runs first so existing special-purpose checks demote onto the refinement machinery instead of doubling enforcement paths.

### Block 8.0 — Reconciliation of Existing Bounds Machinery (amendment; runs first)

*Entry gate (Part B #3 & #4 + Block 7f):* Requires **Task 7d.1** (`docs/spec/dialect-v0/` descriptor registry) + **Task 7d.3** (`check_diag_registry.sh`) live, **and** Block 7f soundness tasks **`7f.5` & `7f.6`** closed (with closing tests for `LG-002`/`LG-003`) before Phase 8 starts at `8.0.1`; the Phase 8 execution guide is written from the `7d.1` registry + `8.0.1` reconciliation inventory.

- [ ] **Task 8.0.1: Demote or Deduplicate Existing Bounds/Index Checks onto Refinements**
  - Inventory each special-purpose mechanism as either a refinement-obligation instance or a knowingly kept separate check (rationale filed in the 7d.1 descriptor registry): 7c.3 `// lmax: N` loop bounds (special case: constant range refinements), 7a.4 runloop step-bounds contracts, 7e.1 blocklist index obligations (`i < MaxBlocks * BlockSize`), Task 2.6.1 context caps.
  - Duplicated enforcement paths for one property are rejected; the survivor is named in the registry.

### Block 8.1 — Scalar & Pointer `QF_BV` Refinement Types (`veriobjc_where`)

- [ ] **Task 8.1.1: Type-Level Refinement Attribute & Expression Parser (`AstBanChecks.cpp` / `SmtContractVerifier.cpp`)**
    - Register canonical `veriobjc_where("<qf_bv_expr>")` macro/attribute spelling in the `VeriObjCVisitor::VisitDecl` allowlist (extending Block 6.0.4) for `TypedefNameDecl`, `ParmVarDecl`, and `FieldDecl` over scalar integer and pointer carrier types (`uint8_t`–`uint64_t`, `int8_t`–`int64_t`, `size_t`, `uintptr_t`, raw pointers).
    - Parse `self`-bound predicates (e.g., `self < 4096`, `(self & 7) == 0`, `self >= 8 && self <= 1500`) into the existing `QF_BV` AST/SMT expression builder, rejecting non-`QF_BV` constructs (quantifiers, floats, impure calls) fail-closed with a named diagnostic (`test_banned_refinement_non_qfbv.m`, `valid_objc_refinement_non_qfbv.m`).
- [ ] **Task 8.1.2: Refinement Propagation Across `auto` & `vgeneric` (`CfgDataflowChecks.cpp` — amended design)**
    - **Amendment:** implement refinements as *facts in the flow environment* (`Γ` entries in the existing `CfgDataflowChecks.cpp` lattice, alongside `StackScoped`/move state), not as `TypedefType`/`AttributedType` sugar that must survive Clang's `ASTContext` canonicalization. The `veriobjc_where` attribute *seeds* `Γ` at declaration; propagation across `auto` (Task 2.5.7), ternaries, and `vgeneric` specializations (Task 2.5.4) then falls out of ordinary flow tracking rather than fighting canonical-type erasure.
    - Mutation-invalidation is thereby automatic: reassigning a witness variable re-fires its obligation (`test_valid_refinement_auto_propagation.m`, `test_banned_refinement_witness_mutation.m`).
- [ ] **Task 8.1.3: Subtyping & Implicit Assignment Discharge via Z3 `QF_BV` (`SmtContractVerifier.cpp`)**
    - Emit automatic `QF_BV` implication checks (`Γ ∧ P_actual(v) ⇒ P_expected(v)`) at assignment, return, and call-argument boundaries whenever a plain or refined value flows into a refined target type.
    - Integrate path-sensitive branch assumptions from `clang::CFG` (e.g., `if (idx < cap)`) into `Γ` so checked runtime guards discharge refinement subtyping automatically without redundant casts (`test_valid_refinement_branch_subtyping.m`, `test_banned_refinement_subtyping_violation.m`, `examples/banned/valid_objc_refinement_overflow.m`).
    - *(Amendment: obligation *budget + memoized discharge* per predicate pair — compile-time scale guard in the Task 2.8.5 mono-budget tradition; discharges are deduplicated so a pathological call graph cannot trigger per-boundary re-proving.)*

### Block 8.2 — Struct Field Refinements & Folded/Unfolded Typestate (`CfgDataflowChecks.cpp`)

- [ ] **Task 8.2.1: Dependent Struct Field Predicates (`FieldDecl` Cross-Field `QF_BV` Invariants)**
    - Support `veriobjc_where` predicates on `@flat` / `@sealed` struct fields referencing sibling fields declared earlier in the same struct (e.g., `uint32_t cap; uint32_t head __attribute__((veriobjc_where("self < cap")));`).
    - Enforce structural well-formedness: reject cyclic or forward-referencing field predicates at compile time (`test_banned_refinement_cyclic_field.m`).
    - *(Amendment: predicates must be layout-order-stable — a field reorder across versions that breaks a sibling predicate is rejected; predicate descriptors record the field order they assume.)*
- [ ] **Task 8.2.2: `clang::CFG` Folded / Unfolded Struct Mutation Tracking (`CfgDataflowChecks.cpp`)**
    - Extend the dataflow lattice with `StructInvariantState` (`Folded` vs. `Unfolded(dirty_fields)`) to support imperative multi-field updates without false-positive mid-update failures.
    - When a refined struct field is mutated, transition the struct variable to `Unfolded`, forbid passing it to functions expecting a `Folded` refined struct, and automatically re-verify all cross-field `QF_BV` predicates at the next sequence/call boundary or scope exit to transition back to `Folded` (`test_valid_struct_field_repack.m`, `test_banned_call_with_unfolded_struct.m`).
    - *(Amendment: soundness edge named in advance — a `@nolatency` callee must reject `Unfolded` struct arguments even if it does not read refined fields, unless the callee's own contract is discharged; and `Unfolded` recheck volume is bounded by the Task 8.1.3 obligation budget.)*

### Block 8.3 — Ghost Index Types & Dependent Pairs (`vspan<T, n>` / `from_bytes` Erasure)

- [ ] **Task 8.3.1: Ghost Symbolic Length & Alignment Indices (`<vstd/span.h>`, `<vstd/stack.h>`)**
    - Introduce compile-time ghost index annotations (`veriobjc_index(sym_expr)`) for `vspan` and `vstack_array` views, binding symbolic lengths and alignment guarantees to in-scope integer variables or constants without emitting VLA stack allocations.
    - Statically discharge `vspan` indexing (`span[i]`), slicing, and `zip` length-equality obligations via `QF_BV` (`i < len`, `lhs.len == rhs.len`), eliminating runtime bounds branches inside `@nolatency` loops (`test_valid_indexed_vspan_zero_bounds.m`, `test_banned_indexed_vspan_oob.m`).
    - *(Amendment: witness invalidation must be explicit — if the bound variable mutates or escapes scope, the view's obligations re-fire or the view is invalid; handled by the Task 8.1.2 flow environment, with dedicated ban rows for escaped witnesses: `test_banned_index_witness_escape.m`. This is the highest-payoff/lowest-tolerance item: bounds-branch elimination is real p99 money on the `@nolatency` path.)*
- [ ] **Task 8.3.2: Dependent-Pair (`Σ`-Type) Wire Validation Bridge (`veriobjc_from_bytes`)**
    - Extend `veriobjc_from_bytes` / `objc_vresult` parser patterns so a single boundary check on raw DMA/VOBJ bytes returns a validated dependent-pair carrier bundling a refined/indexed view (`vspan` with proven `len >= HeaderSize` and alignment) with its symbolic length witness ("parse, don't validate", with the witness carried in a flat carrier).
    - Audit via `llvm-objdump -d` and `nm` that all `veriobjc_where` predicates and ghost indices erase to zero machine instructions and zero runtime symbols (`examples/refined_market_data_parser.m`, `test_e2e_refinement_zero_overhead.m`).

*(Phase-8 ordering: 8.0 → 8.1 → 8.3; Block 8.2 rides 8.1.2's flow-environment design; 8.3.1's discharge supersedes the reconciled 7c.3/7a.4/7e.1 mechanisms per Block 8.0's registry decision. Gates: Task 7d.1/7d.3 registry compliance for every new diagnostic; Task 7d.2 stability grades for the `veriobjc_where`/`veriobjc_index` attributes; the Task 8.3.2 zero-overhead `llvm-objdump`/`nm` audit is a standing acceptance criterion for the whole phase.)*

---

## 🧪 Phase 9 (Draft): Test-of-Tests — Validating the Verifier, the Harness & the Determinism Claims

*(Rationale: the plan tests the runtime exhaustively but treats the plugin, the harness, and the ban registry as trusted components. Every claim the dialect makes — fail-closed rejection, zero-overhead erasure, deterministic replay — is mediated by code that is itself untested at the meta-level. Testing theory supplies direct complements to existing machinery; most items reuse shipped infrastructure. Blocks 9.0–9.2 are order-independent of Phases 7/8; 9.3's concurrency items ride 7e.4/7e.5; 9.4's crash-consistency rides 7a.5/7e.3.)*

### Block 9.0 — Harness & Coverage Hardening (extends Phase 4)

- [ ] **Task 9.0.1: Mutation Gate (the complement of coverage; `<host/mutation_gate.h>` + LLVM pass)**
  - Systematically mutate IR (operator flips, bound changes, deleted increments) per subsystem and rerun the test suite; killed/survived mutants recorded as a committed build artifact with a triage list (equivalent-mutant filings are explicit, never silent).
  - Survivor counts gated like the latency gate; reuses the IR-pass infrastructure (`StaticDispatchLowering.cpp` pattern) or `mull`; feeds "no number, no claim" with the *checking* number coverage can't supply.
- [ ] **Task 9.0.2: Checked-Flow Coverage (two-number coverage report)**
  - Instrument coverage so a block counts as *checked* only when values it defines flow into a predicate that can fail (branch condition, assertion, contract check, golden compare) — data-flow (def-use) criteria à la Rapps–Weyuker, implemented over LLVM def-use chains.
  - CI reports **executed** and **checked-flow** coverage side by side; an assertion-free suite exposes itself as ~0% checked-flow; `rt/` gated on both numbers.
- [ ] **Task 9.0.3: Oracle-Declared Tests (rejection applied to the test suite itself)**
  - Every test declares its oracle class up front: `golden` (fixture equality) · `property` (generator + invariant) · `contract` (Z3-discharged) · `crash` (fuzz/hang oracle). The harness rejects oracle-less tests with a named diagnostic; registered like any check in the Task 7d.1 registry.

### Block 9.1 — Verifier Soundness & Precision (test the plugin itself)

- [x] **Task 9.1.1: Valid-Mutant (Anti-Overfit) Gate — the dual of 9.0.1**
  - Apply behavior-preserving mutations to the `examples/` corpus (identifier renames, statement reordering, dead code, unused methods, temporaries) and assert the plugin **still accepts** every mutant. A ban corpus overfit to its own negative tests is exposed automatically.
  - Runner reuses the ban-corpus machinery in reverse (`tests/integration/check_valid_mutants.sh`).
- [x] **Task 9.1.2: Metamorphic Plugin Testing & Semantics-Preservation Differential**
  - *Verdict invariance:* behavior-preserving refactors never change accept/reject. *Semantics preservation:* every valid example compiled under `veriobjc-cc` vs stock `clang-23` produces identical observable behavior (extends the e2e tests from a handful of programs to a family).
  - [x] **`9.1.2a` (`redecls` merge, Red: `3a49f49`, Green: `eb82c65`):** Merged callee effects/permissions by union and guarantees by intersection across all `redecls()` (`VeriObjCVisitor.h`, `AstBanChecks.cpp`), closing the unannotated forward-prototype `@cold` quarantine bypass.
  - [x] **`9.1.2b` (whole-TU checking phase, Red: `b337ac1`, Green: `3ee0438`):** Moved read-only CFG and container body analyses (`analyzeCallableBodyReadOnly`) to `HandleTranslationUnit` while keeping pre-IR AST lowerings in `HandleTopLevelDecl`, eliminating intra-TU forward-prototype FFI false positives (`VOBJC-MEM-008`) and escape diagnostic drift (`VOBJC-MEM-001`).
  - [x] **`9.1.2c` (whole-TU position-independent `vconstexpr` rule, Red: `231d865`, Green: `8a4f1f5`):** Enforced whole-TU `vconstexpr` fuel checking in `HandleTranslationUnit` (`VOBJC-META-005`) and fail-closed rejection of bodyless `vconstexpr` callees (`VOBJC-META-016`).
- [x] **Task 9.1.3: Plugin Totality Fuzzing** *(Brought forward in `Task 7f.9`, CTest `plugin_totality_fuzz_tests`)*
  - Deterministic adversarial AST/CFG/attribute/hierarchy/SMT fuzzer ([`scripts/check_plugin_totality_fuzz.py`](./scripts/check_plugin_totality_fuzz.py) & [`tests/integration/check_plugin_totality_fuzz.sh`](./tests/integration/check_plugin_totality_fuzz.sh)) testing `>= 240` syntax-corrupted, truncated, delimiter-dropped, cyclic-`@sealed`, and malformed-contract `.m` inputs under per-file timeout: every input ends in *diagnose or accept* (`rc in {0, 1}`) with zero fatal signals, ICE banners, or hangs (backed by 3 negative `SIGSEGV`/ICE/timeout self-tests).
- [ ] **Task 9.1.4: Translation Validation of Lowering Passes (Alive2-style)**
  - For each IR transformation (e.g., `VeriObjCStaticDispatchPass`), verify transformed vs. original function equivalence — Z3/QF_BV where bit-vector-expressible, structural equivalence otherwise; fails closed on timeout. Trusts the lowering by *checking*, not by inspection.

### Block 9.2 — Property-Based & Stateful Testing (`<host/quickcheck.h>` + shrinking)

- [ ] **Task 9.2.1: Stateful Op-Sequence Testing over `rt/` (QuickCheck + delta debugging)**
  - Random op traces (alloc/free/reset/grow/scope/rewind) against `veriobjc_stack` / `veriobjc_pool` / `veriobjc_gen_pool` / channels, checked against invariant predicates (top monotonicity, freelist integrity, generation parity, LIFO order); violations shrink to minimal failing sequences (delta debugging). The `vweak<T>` generation state machine is the first target.
- [ ] **Task 9.2.2: Roundtrip Law Library (stated once, instantiated per artifact)**
  - Generic laws: `from_bytes(to_bytes(x)) == x`; `rewind(mark); re-run == first run`; `journal(replay(x)) == journal(x)`; snapshot stability across `memcpy` — instantiated per container/artifact instead of hand-written per fixture.
- [ ] **Task 9.2.3: Solver-Guided Test Generation (same Z3, one more consumer)**
  - When 9.0.1/9.0.2 expose a surviving mutant or unchecked def-use pair, discharge Z3 to generate an input reaching the hole; generated inputs land in the fixture corpora as permanent goldens.

### Block 9.3 — Concurrency & Memory-Model Validation (rides 7e.4/7e.5)

- [ ] **Task 9.3.1: Litmus / Model Checking of the Lock-Free Patterns (herd7-style, per architecture)**
  - The `vspsc_channel` acquire/release pairs and `vatomic` guard discipline are load-bearing hardware claims; validate the exact patterns against x86-TSO and ARM weak-memory models (small fixed litmus suite) — memory ordering proven sufficient *by construction*, per target.
- [ ] **Task 9.3.2: Scheduler-Jitter Determinism Fuzz (the adversarial 7e.5 red test)**
  - Run the parallel examples with injected yields/delays at random points across thousands of runs; journals byte-identical every time. Determinism claimed by construction, tested by perturbation.
- [x] **Task 9.3.3: TSAN / Contended CI Runs** *(Brought forward in `Task 7f.9`, CTest `tsan_concurrency_tests`)*
  - ThreadSanitizer CI gate ([`tests/integration/check_tsan_concurrency.sh`](./tests/integration/check_tsan_concurrency.sh) & [`tests/integration/tsan_batch_partition_harness.c`](./tests/integration/tsan_batch_partition_harness.c)) compiling and executing `<vstd/batch.h>` (40×32 2-thread SPSC exchange with bidirectional backpressure), `<vstd/partition.h>` (100×4-thread disjoint arenas + 64B-padded slots), [`false_sharing_bench.m`](./examples/lowlatency/false_sharing_bench.m), and [`parallel_partitioned_determinism.m`](./examples/lowlatency/parallel_partitioned_determinism.m) under `clang-23 -fsanitize=thread -O1 -g -Werror` (`0` TSan races + negative 2-thread data-race self-test).

### Block 9.4 — Crash Consistency & Environment Claims (rides 7a.5/7e.3)

- [ ] **Task 9.4.1: Torn-Operation / Crash-Consistency Injection**
  - Kill the journal drain mid-flush, truncate staging reads, half-commit checkpoint + journal: resume-from-any-prefix must be clean or detected, never silently wrong (the byte-mutation fuzz proves *rejection of corruption*; this proves *recovery behavior*). Fixtures under `fixtures/journal_v1/crash/`.
- [ ] **Task 9.4.2: Structure-Aware Coverage-Guided Fuzzing of Parsers**
  - `libFuzzer`-style grammar-aware fuzzing of `veriobjc_from_bytes` / journal / `c/ttape_reader.h` consumers, beyond the fixed exhaustive byte sweep; corpus + crash artifacts committed.
- [ ] **Task 9.4.3: Cross-Arch Bit-Exactness Gate**
  - CI runs the deterministic pipeline/examples on x86_64, aarch64, and qemu; journals/snapshots byte-identical across hosts — host/ISA independence as a committed gate, not a claim.
- [ ] **Task 9.4.4: Reproducible Artifact Check**
  - Rebuild-produced artifacts (dispatch tables, vregex DFAs, journals) byte-identical across rebuilds on the same toolchain; drift fails closed.

*(Phase-9 ordering: 9.0 → 9.1 (the verifier gates mature together); 9.2/9.3/9.4 ride their host blocks (7a/7e) and can start whenever those land; every new diagnostic or script enters the Task 7d.1 registry + 7d.3 compliance gate; mutation/coverage/oracle artifacts join Task 6.3 archival. Z3 remains the only solver dependency — the trusted base it adds is documented: pinned version, fail-closed timeout, witnesses archived with artifacts.)*