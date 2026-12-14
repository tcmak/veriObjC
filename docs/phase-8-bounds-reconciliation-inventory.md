# 🧬 Phase 8 Bounds & Invariant Reconciliation Inventory (`Task 8.0.1`)

> **Status:** Normative Pre-Block-`8.1` Reconciliation Gate (`14 Dec 2026`, Read-Only Inventory)  
> **Machine-Readable Registry Home:** [`docs/spec/dialect-v0/checks.json`](./spec/dialect-v0/checks.json) (`phase8_bounds_inventory` + `phase8_reconciliation` on `18` descriptors) $\rightarrow$ Section `E` of [`docs/spec/dialect-v0/generated-checks-table.md`](./spec/dialect-v0/generated-checks-table.md) (enforced in CI by `diag_registry_tests` Self-Test #9)  
> **Governing Rules:** `plan.md` §`Block 8.0` & [`execution_guide-veriobjc-usability-pre-phase-8.md`](../execution_guide-veriobjc-usability-pre-phase-8.md) Part `0` (duplicated enforcement paths for one property are rejected; every property names a single survivor before Block `8.1` edits compiler sources)

---

## 1. Executive Summary & Single-Survivor Verdicts

Phase 8 introduces Z3-discharged `QF_BV` scalar/pointer refinements (`veriObjC(where("<qf_bv_expr>"))` in the `CfgDataflowChecks.cpp` flow environment `Γ`, **Block `8.1`**), cross-field `Folded`/`Unfolded` struct/ivar predicates (**Block `8.2`**), and zero-runtime-erasure ghost symbolic indices & dependent-pair wire carriers (`veriObjC(index(sym_expr))`, **Block `8.3`**).

Auditing `compiler/src/{ContainerChecks,AstBanChecks,CfgDataflowChecks,StaticDispatchLowering,SmtContractVerifier}.cpp`, `rt/include/veriobjc_runtime.h`, and `vstd/include/vstd/{runloop,runloop_sealed,timer,blocklist,stream,vector,hash,io,span,stack}.h` resolves every existing or proposed bounds/invariant mechanism into **one** survivor:

| ID | Mechanism Family | Current Implementation | Verdict | Named Survivor & Phase 8 Home |
| :--- | :--- | :--- | :---: | :--- |
| **`P8-REC-001`** | **`7c.3` `// lmax: N` loop bounds & `@spin` budgets** (`LG-006`) | Deferred/unbuilt pass ([`phase-7c-justification-memo.md`](./phase-7c-justification-memo.md) §2.3); runtime `max_polls > 0` (`<vstd/timer.h>:426`) & `max_items <= 4096` (`<vstd/runloop.h>:78,138,200`) | **`demote_to_refinement`** *(do not build `7c.3`)* | **`Tasks 8.1.1`–`8.1.3`** (`veriObjC(where("self >= 1 && self <= 4096"))` in `Γ`) + **`Task 8.3.1`** (`veriObjC(index(n))` loop/slice bounds). `VOBJC-MEM-022` (`vasync` busy-wait ban) stays separate. |
| **`P8-REC-002`** | **`7a.4` `vrunloop` / `vrunloop_sealed` step-bounds & budgets** | `_Static_assert` on macro caps + runtime checks in `vrunloop_register`/`vrunloop_step` (`<vstd/runloop.h>:332-395`) and `registerPollable:budget:`/`stepAt:trace:` (`<vstd/runloop_sealed.h>:87-117`) | **`demote_to_refinement`** *(zero separate AST pass)* | **`Tasks 8.1.3` + `8.2.1` + `8.3.1`** (`1 <= budget <= 4096`, `work <= budget`, `count <= MaxPollables`, ghost-indexed `pollables` slice in `Experimental` `<vstd/runloop_sealed.h>`). `Stable` `<vstd/runloop.h>` C signatures & runtime status codes remain intact for unrefined callers. |
| **`P8-REC-003`** | **`7e.1` `vblocklist` index (`i < BlockCap * MaxBlocks`) & capacity** | Runtime `idx >= core->count` (`<vstd/blocklist.h>:166`) + AST preorder push tally `VOBJC-MEM-027` (`ContainerChecks.cpp:1613`), alongside CFG typestate `VOBJC-MEM-028` & `VOBJC-MEM-029` | **`demote_to_refinement`** *(bounds)* / **`keep_separate`** *(typestate)* | **`Tasks 8.2.1` + `8.3.1`** own `count <= block_cap * max_blocks` and zero-branch `idx < count` indexing (emitting `Stable` `VOBJC-MEM-027` on static capacity overflow instead of `VBlocklistPushCounts`). **`VOBJC-MEM-028`** (rewind pointer invalidation) & **`VOBJC-MEM-029`** (LIFO mark order) remain separate in `CfgDataflowChecks.cpp`. |
| **`P8-REC-004`** | **`2.6.1` `<vstd/stream.h>` `ContextCap` & wire widths** | Constant-only `EvaluateAsInt` checks in `AstBanChecks.cpp:3733` & `ContainerChecks.cpp:1578` (`VOBJC-HW-002`, skipping symbolic `token_idx`!) + static wire-width/`clog2` checks (`VOBJC-HW-001`) | **`demote_to_refinement`** (`HW-002`) / **`keep_separate`** (`HW-001`) | **`Tasks 8.1.3` + `8.2.1`** replace both `EvaluateAsInt` sites as the sole `VOBJC-HW-002` engine (`token_idx < ContextCap` / `req <= ContextCap`, closing the symbolic `token_idx` blind spot). **`VOBJC-HW-001`** stays separate for fixed hardware `vstream_def` wire widths; **`Task 8.3.1`** owns software `vspan` `zip` length equality (`lhs.len == rhs.len`). |
| **`P8-REC-005`** | **Fixed-capacity AST preorder container tallies** (`vvector`, `vhash_flat`, `vdma_ring`) | Per-`VarDecl` AST preorder counters `VVectorPushCounts` (`VOBJC-MEM-016`), `VHashInsertCounts` (`VOBJC-MEM-018`), `VDmaRingCounts` (`VOBJC-MEM-021`) in `ContainerChecks.cpp:1480-1609` | **`demote_to_refinement`** | **`Tasks 8.1.2` + `8.2.1`–`8.2.2`** path-sensitive `Γ` + `Folded`/`Unfolded` struct occupancy invariants (`count <= Cap`, `count <= 3/4 Cap`, `head - tail <= RingCap`), eliminating AST preorder false-positives across mutually exclusive `if`/`else` branches while keeping all three `Stable` check IDs. |
| **`P8-REC-006`** | **Dynamic slice/wire bounds, `@pre`/`@post` solver & object-invariant split** | Runtime `_Nullable` `vspan_at`/`vstack_array_at`, `veriobjc_from_bytes` raw pointer + `out_count`, `SmtContractVerifier.cpp` (`VOBJC-META-011`), and `ContainerChecks.cpp` collaborator wiring (`VOBJC-MEM-036`) | **`complement_refinement`** | **`Tasks 8.3.1`–`8.3.2`** add ghost-indexed zero-branch slice/wire carriers (`Stable` `_Nullable` accessors kept for unrefined callers); **`Block 8.2`** owns value-predicate invariants; **`VOBJC-MEM-036`** owns `@private` collaborator pointer wiring exclusively; **`SmtContractVerifier.cpp`** is the **single** `QF_BV` parser & Z3 driver. |

---

## 2. Detailed Code-Audit Findings & Architectural Guardrails for Phase 8

### 2.1 Four Concrete Defects Closed by Demoting `ContainerChecks.cpp` AST Counters (`P8-REC-003`, `P8-REC-004`, `P8-REC-005`)

1. **Branch-blind AST preorder over-counting (`ContainerChecks.cpp:1480-1639`):**
   `analyzeVResultAndStackArrays` walks `S->children()` in lexical AST preorder with a single mutable `DenseMap<const VarDecl *, uint32_t>` for `VVectorPushCounts` (`VOBJC-MEM-016`), `VHashInsertCounts` (`VOBJC-MEM-018`), `VDmaRingCounts` (`VOBJC-MEM-021`), and `VBlocklistPushCounts` (`VOBJC-MEM-027`). Pushing `3` elements in `if (cond)` and `3` elements in `else` on a capacity-`4` `vvector_def` sums to `6 > 4` in AST preorder even though every execution path pushes `3 <= 4`. Moving occupancy tracking into `CfgDataflowChecks.cpp`'s path-sensitive flow environment `Γ` (`8.1.2` / `8.2.2`) makes branch joins take the lattice join (`max` / predicate intersection) and retires all four ad-hoc maps in `ContainerChecks.cpp`.
2. **Symbolic `token_idx` blind spot on `VOBJC-HW-002` (`ContainerChecks.cpp:1577-1580`):**
   `__vstream_kv_append_raw` calls `CE->getArg(5)->EvaluateAsInt(Res, *Context)` and emits `VOBJC-HW-002` **only** when `EvaluateAsInt` returns `true`. Any non-constant `token_idx` (such as a loop counter or function parameter) silently bypasses compile-time `ContextCap` checking today. Routing `vstream_kv_append` and `__veriobjc_check_context_cap` (`AstBanChecks.cpp:3733`) through `8.1.3`'s `QF_BV` implication obligation (`Γ |- token_idx < ContextCap`) handles integer literals as the 0-variable base case while rejecting unproven symbolic indices fail-closed under `VOBJC-HW-002`.
3. **Residual steady-path bounds branches (`LG-006` $\rightarrow$ `Task 7b.5` `v2` target):**
   - `<vstd/runloop_sealed.h>:104-106`: `for (size_t i = 0u; i < (size_t)self->count && i < pollables.len; ++i)` + `vspan_at(&pollables, i)` (`idx >= len` branch). With `Block 8.2` proving `self->count <= N` and `Block 8.3.1` binding `pollables` to `veriObjC(index(N))`, both `i < pollables.len` and `vspan_at`'s internal `idx >= len` branch erase completely at `-O2`.
   - `<vstd/blocklist.h>:166` & `examples/lowlatency/classes/HftOrderBook.m:48-56`: `vblocklist_at(&self->orders, idx)` checks `if (idx >= core->count) return NULL;` on every slot visit even inside `0 .. vblocklist_len(&self->orders)` loops. `Task 8.3.1` ghost-indexed unchecked accessors discharge `cur.idx < total` statically, eliminating the per-order bounds branch measured in `Task 7b.5` (`v1` $\rightarrow$ `v2` `llvm-objdump -d` diff).
4. **Canonical `veriObjC(...)` spelling alignment (`Task 7f.3` / `VOBJC-META-013`):**
   `plan.md`'s early Phase 8 draft text pre-dated `Task 7f.3` (`Option A+: veriObjC(...)`) and wrote `veriobjc_where("...")` / `veriobjc_index(...)`. Under `LG-009` (`rt/include/veriobjc_runtime.h` & [`docs/annotation-spelling-inventory-and-spike.md`](./annotation-spelling-inventory-and-spike.md)), **Task `8.1.1` and Task `8.3.1` must expose refinements inside the unified `veriObjC(...)` macro** (`veriObjC(where("self < 4096"))`, `veriObjC(index("n"))`, matching `veriObjC(pre("..."), post("..."))` and `veriObjC(fn_effect(...))`) rather than introducing standalone `veriobjc_where` / `veriobjc_index` top-level attribute macros!

---

### 2.2 Mandatory Non-Duplication Boundaries for the Phase 8 Execution Guide

1. **One `QF_BV` Parser & One Z3 Bridge (`SmtContractVerifier.cpp` + `<host/smt_bridge.h>`):**
   `Task 8.1.1` and `Task 8.1.3` must extend `ContractExprParser`, `usualArithConvert`, and `rt_z3_discharge_smtlib2` in `compiler/src/SmtContractVerifier.cpp` (adding `self`, pointer null/alignment bit-vector carriers, earlier sibling `FieldDecl`s, and a `VOBJC-META-010`-style memoized `(Γ, P_actual, P_expected)` discharge cache + per-TU obligation budget). Building a second expression parser in `AstBanChecks.cpp` or `CfgDataflowChecks.cpp` is forbidden.
2. **Collaborator Pointer Wiring (`VOBJC-MEM-036`) vs. Value-Predicate Invariants (`Block 8.2`):**
   Locked on 13 Dec 2026 (`Task 7u.8.3` / `LG-013`): non-nullable `@private` Objective-C collaborator pointer definite-assignment stays permanently in `VOBJC-MEM-036` (purely syntactic/CFG, `0` Z3 calls), while scalar/cross-field value invariants (`capacity > 0`, `head < cap`, `count <= max_pollables`) live exclusively in **Block `8.2`** (`Folded`/`Unfolded` `StructInvariantState` in `CfgDataflowChecks.cpp`).
3. **`Stable` Diagnostic ID & Header ABI Continuity (`docs/stability.md` §3–4):**
   - `VOBJC-MEM-016`, `VOBJC-MEM-018`, `VOBJC-MEM-021`, and `VOBJC-MEM-027` are graded **`Stable`** in [`docs/spec/stability.json`](./spec/stability.json). When Blocks `8.1`–`8.3` demote their AST preorder counters onto `Γ` + `QF_BV` occupancy refinements, those four check IDs (and their `diagnostic_substring` contracts in `checks.json`) remain the emitted diagnostic IDs for container capacity overflow; new `VOBJC-META-*` IDs added in Phase 8 cover general refinement syntax (`non-QF_BV` predicates), general subtyping counterexamples, cyclic field predicates, `Unfolded` call leaks, and escaped ghost-index witnesses.
   - `Stable` headers (`<vstd/span.h>`, `<vstd/stack.h>`, `<vstd/runloop.h>`, `<vstd/blocklist.h>`, `<vstd/vector.h>`) keep their existing Tier-1/Tier-2 unrefined entry points intact and gain new `Experimental`-graded ghost-indexed / refined entry points alongside them (`no breaking signature changes to Stable symbols`).

---

## 3. Complete Per-Check Disposition Summary (`18` Reconciled Checks in `checks.json`)

- **Demoted onto Phase 8 `QF_BV` Refinements (`5` checks — diagnostic IDs preserved, ad-hoc AST counters/folds retired in Blocks `8.1`–`8.3`):**
  - `VOBJC-MEM-016` (`vvector` capacity) $\rightarrow$ `8.1.2 / 8.2.1 / 8.2.2`
  - `VOBJC-MEM-018` (`vhash_flat` 75% load ceiling) $\rightarrow$ `8.1.2 / 8.2.1 / 8.2.2`
  - `VOBJC-MEM-021` (`vdma_ring` descriptor capacity) $\rightarrow$ `8.1.2 / 8.2.1 / 8.2.2`
  - `VOBJC-MEM-027` (`vblocklist` `BlockCap * MaxBlocks` capacity) $\rightarrow$ `8.1.2 / 8.2.1 / 8.3.1`
  - `VOBJC-HW-002` (`vstream_kv_arena` `ContextCap`) $\rightarrow$ `8.1.3 / 8.2.1`
- **Shared `QF_BV` Solver Substrate (`1` check):**
  - `VOBJC-META-011` (`@pre`/`@post` Z3 `QF_BV` prover in `SmtContractVerifier.cpp` — shared parser & Z3 bridge for `8.1`–`8.3`)
- **Knowingly Kept Separate Non-`QF_BV` Checks (`12` checks):**
  - *Zero-SMT pointer/union dominance & arena topology (`4`):* `VOBJC-DYN-005` (`_Nullable` receiver), `VOBJC-MEM-014` (`vresult.is_ok` CFG dominance), `VOBJC-MEM-015` (single active `vstack_array` bump cursor), `VOBJC-MEM-036` (`@private` collaborator pointer wiring)
  - *Temporal typestate (`2`):* `VOBJC-MEM-028` (across-rewind pointer/`vspan` invalidation), `VOBJC-MEM-029` (LIFO `vblocklist_mark_t` order)
  - *Static AST lowering, physical ABI layout & fixed hardware wire elaboration (`3`):* `VOBJC-MEM-024` (`for-in` `ConstantArrayType` lowering), `VOBJC-MEM-030` (64B cache-line layout), `VOBJC-HW-001` (`vstream_def` static wire width & `clog2` adder-tree latency)
  - *Compile-time meta-evaluator resource budgets (`3`):* `VOBJC-META-005` (`vconstexpr` fuel), `VOBJC-META-008` (`vregex` 4096B `.rodata` DFA table), `VOBJC-META-010` (`vmono_instantiate` budget — template for `8.1.3` obligation budget)
