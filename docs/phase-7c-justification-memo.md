# ⚖️ Block 7c Language-Property Hardening Justification Memo (`Task 7b.4`)

> **Status:** Normative Gate Artifact (`Part B #2` & `Part C` of Phase 7 Kickoff Guide)  
> **Inputs:** [`docs/phase-7b-gate-evidence.md`](./phase-7b-gate-evidence.md) (`Task 7b.3`), [`docs/veriobjc-lowlatency-frictions.md`](./veriobjc-lowlatency-frictions.md) (`Task 7b.2`), [`docs/stability.md`](./stability.md) (`Task 7d.2`)  
> **Gate Rule (`plan.md` §7c):** Fail-closed by default—absence of committed evidence or friction rows yields **`defer`**. A candidate advances to a Block `7c` execution guide **if and only if** its verdict below is **`promote`** **and** its underlying substrate holds a **`>= Stable`** grade in [`docs/stability.md`](./stability.md).

---

## 1. Block `7c` Candidate Verdicts (Part C Schema)

| Candidate | Evidence (artifact paths) | Friction rows | Stability Tier (`7d.2`) | Verdict | Revisit condition |
| :--- | :--- | :--- | :---: | :---: | :--- |
| `7c.1` effect-carrying function types | [`docs/phase-7b-gate-evidence.md`](./phase-7b-gate-evidence.md), [`vstd/include/vstd/runloop.h`](../vstd/include/vstd/runloop.h), [`vstd/include/vstd/batch.h`](../vstd/include/vstd/batch.h), [`sys0/include/sys0/time.h`](../sys0/include/sys0/time.h), [`examples/lowlatency/pipeline.m`](../examples/lowlatency/pipeline.m), [`examples/lowlatency/pipeline_batch_drain.m`](../examples/lowlatency/pipeline_batch_drain.m) | `LG-002`, `LG-003` | **`Stable`** | **`promote`** | *(Promoted — eligible for Block `7c` execution guide)* |
| `7c.2` `@steady` module-level phase gate (& opaque-cap `InitListExpr` seal) | [`docs/phase-7b-gate-evidence.md`](./phase-7b-gate-evidence.md), [`sys0/include/sys0/mem.h`](../sys0/include/sys0/mem.h), [`sys0/include/sys0/mmu.h`](../sys0/include/sys0/mmu.h), [`examples/lowlatency/pipeline.m`](../examples/lowlatency/pipeline.m), [`examples/banned/valid_objc_pipeline_cold_drain_in_steady.m`](../examples/banned/valid_objc_pipeline_cold_drain_in_steady.m) | `LG-001`, `LG-004` | **`Stable`** | **`promote`** | *(Promoted — eligible for Block `7c` execution guide)* |
| `7c.3` bounded-loop (`lmax`) & `@spin` checks | [`docs/phase-7b-gate-evidence.md`](./phase-7b-gate-evidence.md), [`vstd/include/vstd/timer.h`](../vstd/include/vstd/timer.h), [`vstd/include/vstd/runloop.h`](../vstd/include/vstd/runloop.h), [`examples/lowlatency/feed_book_pipeline.h`](../examples/lowlatency/feed_book_pipeline.h) | `LG-006` | **`Stable`** | **`defer`** | Revisit **only** if Phase 8 (`Tasks 8.0.1` & `8.3.1` Z3 `QF_BV` refinements / ghost indices) cannot subsume constant `lmax`/`@spin` bounds without a dedicated loop attribute. |
| `7c.4` compiler-attested determinism | [`docs/phase-7b-gate-evidence.md`](./phase-7b-gate-evidence.md), [`fixtures/journal_v1/accept/hft_pipeline_v1.json`](../fixtures/journal_v1/accept/hft_pipeline_v1.json), [`examples/lowlatency/pipeline_checkpoint_replay.m`](../examples/lowlatency/pipeline_checkpoint_replay.m), [`examples/lowlatency/parallel_partitioned_determinism.m`](../examples/lowlatency/parallel_partitioned_determinism.m) | `LG-007` | **`Stable`** | **`defer`** | Revisit after **`7c.1`** (effect-carrying function types) lands, since `plan.md` §7c.4 specifies effect-bounded hot-path function types and injected tick-source typing as direct prerequisites. |

*(Companion library gate resolution from `7b.2`: optional Task **`7e.6` (`<vstd/expr.h>`)** is resolved as **`reject` / no-build** per `LG-008`—plain C23 loops over `vspan` and `vblocklist` emit zero intermediate allocations or temporaries under `clang-23 -O2`.)*

---

## 2. Per-Candidate Evidence Rationale

### 2.1 Why `7c.1` (`Effect-Carrying Function Types`) Is **`promote`**
- **Empirical pain across four distinct kit boundaries (`LG-002`, `LG-003`):** Building `<vstd/runloop.h>` (`vrunloop_poll_fn`), `<sys0/time.h>` (`sys0_tick_source_fn`), `<vstd/batch.h>` (`vbatch_handler_fn`, `vbatch_cold_wait_fn`), and `<host/journal_replay.h>` (`rt_journal_replay_step_fn`) proved that indirect function-pointer registration is the single largest gap in Task `2.8.1`'s direct-callee (`CE->getDirectCallee()`) effect checker. Today, registering an `@io` or `@cold` callback into `vrunloop_register` or `sys0_virtual_clock` is invisible at the registration site unless the callback author remembers `veriobjc_nolatency` on the definition.
- **Payoff:** Promoting `@nolatency`, `@pure`, `@cold`, and `@blocking` onto function/function-pointer types makes callback registration type-safe by construction while preserving zero runtime representation overhead.

### 2.2 Why `7c.2` (`@steady` Module Gate & Opaque Capability Seal) Is **`promote`**
- **Empirical pain in `7a.2` and `7b.1` (`LG-001`, `LG-004`):**
  1. `LG-001` showed that C23 aggregate initialization (`vcore_set c = {0};` / `{}`) constructs an `InitListExpr` without touching `MemberExpr`, forcing `7a.2` to carry a runtime `SYS0_CAP_BOOT_SEAL` check to catch forged capabilities that the compiler should reject statically.
  2. `LG-004` showed that in [`pipeline.m`](../examples/lowlatency/pipeline.m) and [`pipeline_batch_drain.m`](../examples/lowlatency/pipeline_batch_drain.m), omitting `veriobjc_nolatency` on any steady helper leaves it unconstrained by default, and nothing at module scope prevents non-capability `static` globals from leaking across the boot $\rightarrow$ steady boundary.
- **Payoff:** Pairing an `objc_opaque_cap` `InitListExpr` ban (outside `sys0/` runtime headers) with a module-level `@steady` qualifier turns the boot $\rightarrow$ steady barrier into a closed-world compile-time guarantee.

### 2.3 Why `7c.3` (`Bounded-Loop & @spin Checks`) Is **`defer`**
- **Architectural deduplication with Phase 8 (`LG-006`, `plan.md` Task `8.0.1`):** While [`docs/phase-7b-gate-evidence.md`](./phase-7b-gate-evidence.md) §2 records unproven bounds/loop branches (`15` in `hft_poll_market_data_rx`, `8` in `hft_pipeline_compute_snapshot`, `11` in `blocklist_orderbook.m`), Phase 8 (`Blocks 8.0`–`8.3`) is already unlocked and explicitly tasked (`Task 8.0.1`) with reconciling special-purpose bounds checks onto general Z3 `QF_BV` refinements (`veriobjc_where`) and ghost symbolic indices (`veriobjc_index`). Building a standalone `7c.3` `lmax` pass right before `8.0.1` would create immediate duplicate enforcement machinery.

### 2.4 Why `7c.4` (`Compiler-Attested Determinism`) Is **`defer`**
- **Sequencing dependency on `7c.1` (`LG-007`):** [`fixtures/journal_v1/accept/hft_pipeline_v1.bin`](../fixtures/journal_v1/accept/hft_pipeline_v1.bin), [`pipeline_checkpoint_replay.m`](../examples/lowlatency/pipeline_checkpoint_replay.m), and [`parallel_partitioned_determinism.m`](../examples/lowlatency/parallel_partitioned_determinism.m) prove that replay and lock-free partitioned determinism already hold byte-for-byte via library discipline. Turning that convention into a sound compiler attestation requires `sys0_tick_source_fn` and runloop pollables to carry effect/determinism bounds in their function types (**`7c.1`**) first; planning `7c.4` before `7c.1` lands would require throwaway AST special-casing.

---

## 3. Unlocked Next Waves Summary

1. **Block `7c` (Scoped strictly to `7c.1` & `7c.2`):** Ready to author the Block `7c` execution guide covering **only** `Task 7c.1` and `Task 7c.2` (`7c.3` and `7c.4` remain deferred).
2. **Phase `8` (`Task 8.0.1` Reconciliation Inventory $\rightarrow$ `8.1`–`8.3` `QF_BV` Refinements):** Ready to start immediately against the locked `v1` baseline in [`docs/phase-7b-gate-evidence.md`](./phase-7b-gate-evidence.md) (which `Task 7b.5` will re-measure in `v2`).
