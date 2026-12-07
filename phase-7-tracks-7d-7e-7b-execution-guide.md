# 🧭 Phase 7 Execution Guide — Track 2 (`7d` Governance) & Track 1 (`7e` Substrate ➔ `7b` Reference Pipeline)

This guide nails down the concrete execution plan for the two tracks unlocked by the completion of **Block 7a (`7a.1`–`7a.5`)** ([`docs/phase-7a-review-audit.md`](./docs/phase-7a-review-audit.md)), while **Tasks `6.0` (`vosh`)**, **`6.1` (`vpm`)**, and **`7a.6` (`vpm` template)** remain intentionally deferred:

- **Track 2 — Block `7d` (`7d.1`–`7d.6`): Dialect Specification, Stability Governance & Automated Registry/ABI Gates** *(order-independent; zero dependencies on `7e`/`7b`; hard gate for `7c` tiering and Phase 8)*.
- **Track 1 — Block `7e` (`7e.1`–`7e.5` [+ gated `7e.6`]) ➔ Block `7b` (`7b.1`–`7b.4`): Computational-Finance Low-Latency Additions & HFT-Shaped Feed-Handler Reference Demonstration** *(produces the empirical artifacts and `7b.4` Justification Memo that gate Block `7c`)*.

Phase 8 dependencies follow the formal-verification policy in `plan.md` §Phase 8 (Z3 as documented trusted base; no proof assistants).

Advisory per project convention — [`AGENTS.md`](./AGENTS.md) and TDD evidence govern; this guide pins every layer boundary, plugin policy, test contract, and wave order so neither track hits avoidable rework.

---

## 📏 1. Standing Rules & Policy Shift Relative to Block 7a

All standing rules from [`AGENTS.md`](./AGENTS.md) §3 and [`phase-3-execution-guide-foundational-standard-library-vstd.md`](./phase-3-execution-guide-foundational-standard-library-vstd.md) apply unchanged:
1. **Red first, never weaken tests** (`<task-id>a: Red` observed failing before `<task-id>b: Green`).
2. **The Audit Trifecta** (`llvm-cov-23` 100% region/function/branch on testable runtime/header code · `nm` zero libc/`malloc`/`objc_msgSend`/`__objc_exec_class` · `llvm-objdump-23 -d` disassembly audit for hot-path/zero-overhead claims).
3. **Layer-table & cohesion discipline** (`tests/integration/check_vstd_cohesion.sh` updated in the same commit whenever headers/examples land).
4. **Goose-style diagnostics** (naming function, root/provenance, destination/offending field, and `line:col`).
5. **Adversarial escape/composition corpus** + **runnable positive (`examples/`) & dual-direction banned (`examples/banned/valid_objc_*.m`) pairs** on every feature task.
6. **Collect benchmarks, claim nothing** (raw cycle/percentile artifacts recorded via `<host/bench_harness.h>` and `<host/latency_gate.h>`).
7. **Virtual clock rule** (Rule 10 from `7a`): deterministic unit/replay tests never read wall time or `sys0_rdtsc`; only host benchmark harnesses read hardware cycle counters.

### Critical Policy Distinction Between Blocks `7d`, `7e`, and `7b`

| Block | `compiler/` Edits Allowed? | Governing Rule |
| :--- | :---: | :--- |
| **Block `7d`** (`7d.1`–`7d.6`) | **No** (read-only over `compiler/`) | Codifies, inventories, and CI-gates the *already-shipped* dialect, diagnostics, and `libveriobjc_rt.a` ABI surface. |
| **Block `7e`** (`7e.1`–`7e.5`) | **Scoped Yes (`7e.1` & `7e.2` only)** | `7e.1` extends `ContainerChecks.cpp` / `CfgDataflowChecks.cpp` for `vblocklist` capacity & across-rewind pointer invalidation; `7e.2` extends `AstBanChecks.cpp` for cross-thread partition cache-line padding. **`7e.3`, `7e.4`, `7e.5` are strictly header/library-only** (reusing shipped `@cold`/`@io`/`@blocking`/SPSC/journal checks). |
| **Block `7b`** (`7b.1`–`7b.4`) | **No (`0` `compiler/` edits)** | **Strict dogfooding rule:** `7b` tests the shipped `7a` + `7e` kit on a real pipeline. Any missing check discovered during `7b.1` MUST be logged in [`docs/veriobjc-lowlatency-frictions.md`](./docs/veriobjc-lowlatency-frictions.md) (`LG-003`+) with an explicit workaround and fed into `7b.4` — never patched silently into `compiler/` mid-demo. |

---

## 🗺️ 2. Master Wave Order & Cross-Track Synergy

Track 2 (`7d`) and Track 1 (`7e` ➔ `7b`) can run in parallel (e.g., separate branches/agents) **or** sequentially in the recommended interleaved order below. Running **Wave D1 before Wave E1** gives maximum leverage because `7e.1` and `7e.2`'s new diagnostics are then *born registered* in `docs/spec/dialect-v0/` and policed automatically by `check_diag_registry.sh`:

```mermaid
flowchart LR
    A["Block 7a Complete (7a.1-7a.5)"] --> D1["Wave D1: 7d.4 Symbol Gate + 7d.1 Spec v0 + 7d.3 Diag Gate"]
    D1 --> D2["Wave D2: 7d.2 Stability Matrix + 7d.5 Bare-Metal Gate (+ 7d.6)"]
    D1 --> E1["Wave E1: 7e.1 vblocklist + 7e.2 vpad False-Sharing"]
    E1 --> E2["Wave E2: 7e.3 Checkpointed Replay + 7e.4 Cold Batch + 7e.5 Parallel Determinism"]
    E2 --> B1["Wave B1: 7b.1 HFT Pipeline + examples/lowlatency/ v1 Suite"]
    B1 --> B2["Wave B2: 7b.2 Frictions + 7b.3 Gate Artifacts + 7b.4 Memo"]
    D2 --> G7C["Unlocks Block 7c (promoted rows only)"]
    B2 --> G7C
    D1 --> G8["Unlocks Phase 8 (Task 8.0.1 Inventory)"]
```

| Wave | Track | Tasks | Why This Exact Order |
| :--- | :---: | :--- | :--- |
| **Wave D1** | Track 2 (`7d`) | `7d.4`, `7d.1`, `7d.3` | Freezes `libveriobjc_rt.a` symbols (`7d.4`) and replaces manual ban-table maintenance with machine-readable descriptors + automated CTest verification (`7d.1` + `7d.3`) *before* `7e.1`/`7e.2` or Phase 8 add new diagnostics. |
| **Wave D2** | Track 2 (`7d`) | `7d.2`, `7d.5` *(+ optional `7d.6`)* | Establishes `docs/stability.md` + `stability.yaml` (`≥ Stable` grade needed before any `7c` promotion) and continuous `-ffreestanding -mno-sse` verification (`7d.5`). |
| **Wave E1** | Track 1 (`7e`) | `7e.1`, `7e.2` | Lands the two compiler-policed substrate headers (`<vstd/blocklist.h>` for the `7b.1` order book and `<vstd/pad.h>` for false-sharing measurement). |
| **Wave E2** | Track 1 (`7e`) | `7e.3`, `7e.4`, `7e.5` | Lands the three pure-library/host pieces consumed by `7b`: checkpointed replay (`7e.3`), `@cold @io` batch drain (`7e.4`), and lock-free partitioned determinism (`7e.5`). |
| **Wave B1** | Track 1 (`7b`) | `7b.1` + `examples/lowlatency/` `v1` | Assembles the end-to-end market-data feed ➔ order book ➔ ring/batch/journal pipeline and standalone belief-test examples strictly over `7a` + `7e`. |
| **Wave B2** | Track 1 (`7b`) | `7b.2`, `7b.3`, `7b.4` | Locks the friction log (resolving `7e.6` build/no-build), records p50/p99/p99.9 + survivor + replay artifacts, and writes the `7b.4` Justification Memo gating Block `7c`. |

---

## 🏛️ 3. Track 2 Walkthrough — Block `7d` (Governance, Spec & Automated Gates)

### Task `7d.4`: ABI & Symbol Freeze Audit (`tests/integration/check_rt_symbols.sh`)
*(Recommended first task in Wave D1 — fast, self-contained, immediately hardens CI.)*
- **Deliverables:**
  - Committed golden file `rt/abi/libveriobjc_rt_v1.symbols` listing exact defined symbols in `libveriobjc_rt.a` (currently `R veriobjc_rt_abi_version`).
  - `tests/integration/check_rt_symbols.sh` wired into `CMakeLists.txt` as CTest `rt_symbols_tests` (`8th` CTest suite).
- **Red:** Inject a synthetic dummy global or external symbol check against a temp archive copy (or mismatched golden) and observe `check_rt_symbols.sh` fail closed (`rc != 0`).
- **Green:**
  1. Inspect `build/libveriobjc_rt.a` via `llvm-nm-23` (or `nm` fallback discovered via CMake/PATH).
  2. Assert **exact match** between defined exported symbols (`T`, `D`, `R`, `B`) and `rt/abi/libveriobjc_rt_v1.symbols`.
  3. Assert **zero undefined symbols (`U`)** and **zero forbidden tokens** (`malloc`, `free`, `realloc`, `calloc`, `objc_msgSend`, `objc_msg_lookup`, `__objc_exec_class`, `_OBJC_`, `_Block_`, `float`, `double`).
  4. Include an internal negative self-test (following `check_vstd_cohesion.sh`'s self-test pattern) compiling a tiny C object with an external `malloc` reference into a `/tmp` archive and asserting rejection.
- **Acceptance:** Changing `libveriobjc_rt.a`'s symbol surface fails CTest unless `rt/abi/libveriobjc_rt_v1.symbols` and `veriobjc_rt_abi_version` are updated together.

### Task `7d.1`: `VeriObjC Dialect Specification v0` (`docs/spec/dialect-v0/`)
- **Deliverables:**
  - Machine-readable check descriptor catalog: `docs/spec/dialect-v0/checks.json` (or `.toml`/`.jsonl` parseable by standard Python 3 stdlib `json` with zero third-party pip packages!). **Pinning JSON (`docs/spec/dialect-v0/checks.json`) is strongly recommended** because Python 3's built-in `json` module is universally available in minimal CI images without `pyyaml`.
  - Schema per check entry:
    ```json
    {
      "id": "VOBJC-DYN-001",
      "category": "dynamic_dispatch",
      "stage": "AST",
      "source_file": "compiler/src/AstBanChecks.cpp",
      "summary": "Reject untyped generic 'id' object pointers in declarations, fields, parameters, and typedefs.",
      "diagnostic_substring": "Banned use of generic 'id' type",
      "plugin_negative_tests": [
        "tests/plugin/negative/test_banned_id.m",
        "tests/plugin/negative/test_banned_id_field.m",
        "tests/plugin/negative/test_banned_id_param.m"
      ],
      "ban_corpus_tests": [
        "examples/banned/valid_objc_id_usage.m"
      ],
      "replacement": "Concrete nominal class pointers or @sealed protocols"
    }
    ```
  - Generator script `scripts/gen_dialect_spec.py` (deterministic `--check` mode for CI + write mode) emitting `docs/spec/dialect-v0/generated-checks-table.md`, paired with hand-authored normative prose chapters in `docs/spec/dialect-v0/README.md` (Execution Model, Closed-World Object & Dispatch Model, Stack/Linear Memory Model, Effects & Quarantine, `vmeta` & `QF_BV` Contracts).
- **Red:** Run `python3 scripts/gen_dialect_spec.py --check` before generating tables (or with a drifted markdown table) -> exits non-zero.
- **Green:** Populate all shipped checks (`54` Ban Registry rows) in `checks.json`, generate `generated-checks-table.md`, and verify `--check` is idempotent.

### Task `7d.3`: Diagnostic & Ban-Registry Compliance Automation (`tests/integration/check_diag_registry.sh`)
- **Deliverables:**
  - `tests/integration/check_diag_registry.sh` wired into `CMakeLists.txt` as CTest `diag_registry_tests`.
- **Red:** Test against (a) a synthetic orphan `tests/plugin/negative/test_orphan.m` not referenced by any `checks.json` entry, (b) a synthetic `checks.json` entry pointing to a nonexistent test file, and (c) a `checks.json` entry whose `diagnostic_substring` does not match actual plugin stderr -> all three must fail closed!
- **Green:** Enforces 4 bidirectional invariants across `docs/spec/dialect-v0/checks.json`, `tests/plugin/negative/*.m`, and `examples/banned/valid_objc_*.m`:
  1. Every descriptor in `checks.json` has a unique `id`, valid `stage` (`SEMA | AST | CFG | SMT`), non-empty `diagnostic_substring`, and `>= 1` existing `plugin_negative_tests` file.
  2. Every file in `tests/plugin/negative/*.m` and every file in `examples/banned/valid_objc_*.m` is bound to **at least one** descriptor in `checks.json` (**zero orphan tests**).
  3. Invoking `clang-23` + `libVeriObjCPlugin.so` on each registered test emits the descriptor's exact `diagnostic_substring`.
  4. `python3 scripts/gen_dialect_spec.py --check` passes (`0` prose/descriptor drift).
- **Trap to avoid:** `test_banned_smt_z3_counterexample.m` and `valid_objc_contract_counterexample.m` require `--smt-verify`; include an optional `"extra_plugin_args": ["--smt-verify"]` field in `checks.json` so `check_diag_registry.sh` needs zero hardcoded filename `if`s!

### Task `7d.2`: Stability Matrix & Release Policy (`docs/stability.md` + `docs/spec/stability.json`)
- **Deliverables:**
  - `docs/stability.md` defining the four governance tiers (**`Frozen`**, **`Stable`**, **`Experimental`**, **`Provisional`**) and break/migration rules across `rt/`, `vstd/`, `sys0/`, `hw/`, `host/`, plugin checks, `veriobjc-cc` CLI flags, and wire formats (`VOBJ v1`, `Journal v1`).
  - Machine-readable `docs/spec/stability.json` (again JSON-first so stdlib Python 3 validates it with zero external deps; optionally aliased/documented for `7d.6`).
- **Initial Honest Grading Baseline:**
  - **`Frozen`:** `VOBJ v1` `veriobjc_tape_header` wire layout (`0x564F424A`), `veriobjc_rt_abi_version`.
  - **`Stable`:** `rt/` (`veriobjc_stack`, `veriobjc_pool`, `veriobjc_gen_pool`, `<rt/dispatch.h>`, `vticks`/`vns`), Phase 2 core bans/CFG ownership/effects, `vstd/` core headers (`string`, `span`, `stack`, `vector`, `map`, `hash`, `variant`, `strong`, `result`, `channel`, `atomic`, `io`, `contracts`), `veriobjc-cc` core flags.
  - **`Experimental`:** `objc_hw_kernel` / `<vstd/stream.h>` / `<vstd/ternary.h>`, `7a` low-latency kit (`<sys0/time.h>` calibration, `<sys0/mem.h>`/`<sys0/mmu.h>` capabilities, `<vstd/timer.h>`, `<vstd/runloop.h>`, `<vstd/journal.h>`, `Journal v1`) — *eligible to graduate to `Stable` upon `7b.3` gate completion*.
  - **`Provisional`:** Draft Phase `7c` / `7e` / `8` interfaces prior to gate passage.
  - **Grading Granularity (per symbol, not per header):** tiers attach to individual exported symbols/API items — `vticks`/`vns` may be `Stable` while the `sys0` calibration entry point stays `Experimental`. Task `7d.6`'s include-inversion check grades at symbol level accordingly, so `Stable` code including `sys0` types does not false-positive.

### Task `7d.5`: Bare-Metal Chapter & Freestanding CI Gate (`docs/writing-for-bare-metal.md` + `tests/integration/check_bare_metal_freestanding.sh`)
- **Deliverables:**
  - User-facing guide `docs/writing-for-bare-metal.md` covering the freestanding memory/object model, `sys0/` hardware seam (`time`, `mem`, `mmu`, `boot`), `host/` quarantine, `@cold` boot capability reservation -> steady `VERIOBJC_SCOPED_STACK` handoff, and linking without `libc` or `libobjc`.
  - `tests/integration/check_bare_metal_freestanding.sh` wired into CTest (`bare_metal_freestanding_tests`): compiles the composed steady-path translation units (`examples/kernel_dma_batch.c`, `examples/sys0_freestanding_floor.c`, plus a composed Objective-C steady-path unit combining `7a.1`–`7a.5` headers with **no `host/` include path** under `-ffreestanding -mno-sse -nostdlib -Werror`) and audits `nm` for `0` undefined external symbols (allowing only compiler-synthesized freestanding `memcpy`/`memset` or providing freestanding byte loops).
- **Optional Task `7d.6` (`check_stability_tiers.py`):** Verifies via `clang-23 -H` that no `Frozen` or `Stable` header `#include`s an `Experimental` or `Provisional` header ("no upward dependency inversion").

---

## ⚡ 4. Track 1 (Part I) Walkthrough — Block `7e` (Computational-Finance Additions)

### Task `7e.1`: Pointer-Stable Growable Blocklist (`<vstd/blocklist.h>` + `ContainerChecks.cpp` / `CfgDataflowChecks.cpp`)
- **Goal:** Segmented, relocation-free growable container (`vblocklist_def(Name, ElemType, BlockCap, MaxBlocks)`) bridging `veriobjc_stack` (O(1) mark/rewind, single contiguous slab) and `veriobjc_pool` (recycled slots):
  1. Fixed directory of `MaxBlocks` block pointers (`ElemType *blocks[MaxBlocks]`) allocated lazily on demand from a backing `struct veriobjc_stack *arena` (zero OS heap!).
  2. **Pointer stability:** Appending past `BlockCap` bumps a new block of `BlockCap * sizeof(ElemType)` from `arena`; prior blocks **never** move or reallocate, so `&elem` pointers stay valid across growth up to `BlockCap * MaxBlocks`.
  3. **O(1) `vblocklist_mark` / `vblocklist_rewind`:** Captures `{ count, allocated_blocks, arena_mark }` and rewinds both logical count and backing `veriobjc_stack->top` in O(1) with zero per-element destructors.
  4. **Power-of-two `BlockCap` (`_Static_assert`):** Index lookup `vblocklist_at(bl, idx)` computes `blocks[idx >> shift][idx & mask]` in O(1) with **zero `/` or `%`**.
- **Plugin Checks (`compiler/` — register new descriptors in `7d.1` `checks.json` in the same commit!):**
  1. `AstBanChecks.cpp` allowlist: permit `"objc_vblocklist:"` prefix annotation.
  2. `ContainerChecks.cpp`: statically reject constant-unrolled `vblocklist_push` sequences exceeding `BlockCap * MaxBlocks` (`"vblocklist push exceeds static capacity"`, `test_banned_blocklist_capacity_overflow.m`, `valid_objc_blocklist_capacity_overflow.m`).
  3. `CfgDataflowChecks.cpp`: track pointers derived from `vblocklist_push_slot` / `vblocklist_at(&bl, ...)` as rooted in `bl`'s current mark epoch; calling `vblocklist_rewind(&bl, mark)` invalidates live local element pointers derived from `bl`, rejecting subsequent dereference/escape (`"Dangling vblocklist pointer used after vblocklist_rewind"`, `test_banned_blocklist_ptr_across_rewind.m`, `valid_objc_blocklist_ptr_across_rewind.m`).
  4. **LIFO mark discipline + view invalidation (`CfgDataflowChecks.cpp`):** marks are strictly **LIFO** (nested-scope discipline like `veriobjc_stack`); rewinding past a newer mark is a named rejection (`"vblocklist rewind violates LIFO mark order"`, `test_banned_blocklist_rewind_past_newer_mark.m`, `valid_objc_blocklist_rewind_past_newer_mark.m`). Epoch invalidation covers **views too**: a `vspan` (or any iterator) sliced off a blocklist element and held across `vblocklist_rewind` is rejected alongside raw element pointers.
- **Red ➔ Green ➔ Audit:**
  - `tests/unit_rt/TestVstdBlocklist.cpp`: 100% `llvm-cov` coverage; push across all `MaxBlocks` verifying every captured element pointer from block `0` survives unchanged; nested `mark`/`rewind` restoring `stack.top` in one store (`llvm-objdump -d` audit); `examples/blocklist_mark_rewind.m`.

### Task `7e.2`: False-Sharing Discipline (`<vstd/pad.h>` + Annotation Rule + Phase 4 Experiment)
- **Goal:** Mechanical cache-line isolation for cross-thread partitioned structs.
- **Design:**
  - `<vstd/pad.h>` (`vstd` layer -> `rt` only):
    - `#ifndef VERIOBJC_CACHELINE_BYTES` / `#define VERIOBJC_CACHELINE_BYTES 64u`
    - `#define valign_cacheline __attribute__((aligned(VERIOBJC_CACHELINE_BYTES)))`
    - `#define veriobjc_partitioned __attribute__((annotate("objc_partitioned")))`
    - Helper macro `vcacheline_slot_def(Name, InnerType)` wrapping `InnerType value` aligned to `VERIOBJC_CACHELINE_BYTES` (`sizeof(Name) % VERIOBJC_CACHELINE_BYTES == 0`).
  - Plugin check (`AstBanChecks.cpp`):
    - Add `"objc_partitioned"` to `kExactAllowed` in `isKnownVeriObjCAnnotation`.
    - In `VisitRecordDecl`: if a complete struct carries `objc_partitioned`, verify every field (or array element type of a per-worker array field `workers[N]`) has alignment `>= VERIOBJC_CACHELINE_BYTES` and `sizeof(Elem) % VERIOBJC_CACHELINE_BYTES == 0` so two adjacent worker slots never share a 64-byte cache line! Otherwise emit Goose-style diagnostic naming struct, offending field, byte size/alignment, and `line:col` (`"Cross-thread @partitioned struct field shares cache line"`, `test_banned_unpadded_partitioned_struct.m`, `valid_objc_unpadded_partitioned_struct.m`).
  - **Measured Experiment (`tests/unit_rt/TestVstdPad.cpp` + `examples/lowlatency/false_sharing_bench.m`):**
    - Run unpadded vs `valign_cacheline`-padded partitioned counters through `<host/bench_harness.h>` (`rt_bench_compute_stats` p50/p99/p99.9) and record raw cycle artifacts (**claim nothing** in prose per Rule 6).

### Task `7e.3`: Checkpointed Journal Replay (Extends `7a.5` `<vstd/journal.h>` & `<host/journal_replay.h>`)
- **Layer Rule (Critical!):** Just like `7a.5`, `<host/journal_replay.h>` (`host` layer) **may not** `#include <vstd/journal.h>`. Any new wire record kind (`VJOURNAL_SRC_CHECKPOINT = 3u`) or checkpoint descriptor (`struct veriobjc_journal_checkpoint_v1`: `{ uint64_t journal_seq; uint64_t tick_raw; uint32_t chain_hash_at_mark; uint32_t state_vobj_checksum; }`) lives in `rt/include/veriobjc_runtime.h`!
- **Design (Zero Compiler Changes):**
  - `<vstd/journal.h>`:
    - `vjournal_mark_checkpoint(jnl_ptr, now, state_payload, elem_size, elem_count, state_tag, out_state_vobj_buf, out_cap, out_written, out_checkpoint_desc)`: serializes the current state snapshot to `VOBJ v1`, records a `VJOURNAL_SRC_CHECKPOINT` entry in the journal binding `(seq, tick_raw, state_vobj_checksum)` into the FNV-1a chain, and emits the checkpoint descriptor.
  - `<host/journal_replay.h>`:
    - `rt_journal_replay_from_checkpoint_vobj(...)`: validates the checkpoint `VOBJ v1` snapshot checksum against the journal's `VJOURNAL_SRC_CHECKPOINT` record at `checkpoint_seq`, loads the mid-run state snapshot, and replays **only** records `checkpoint_seq + 1 .. N - 1` (`O(events since mark)`), verifying bit-exact match with the final `VOBJ v1` state!
  - **Trust Model (documented in `docs/` next to the fixture corpus):** replay-from-checkpoint deliberately does **not** re-verify the pre-checkpoint journal chain — that is the point of `O(events since mark)`. The checkpoint snapshot is trusted as a validated `VOBJ v1` image; the checkpoint record's own chain binding (`journal_seq`, `tick_raw`, `state_vobj_checksum`) IS verified against the journal at load.
  - **Golden Corpus (`fixtures/journal_v1/checkpoint/{accept,reject}`):**
    - `accept/`: mid-run checkpoint at event `k` + 6-event journal + final state `.bin`/`.json`.
    - `reject/`: mismatched state snapshot checksum vs journal checkpoint record (`RT_JOURNAL_REPLAY_ERR_CHECKPOINT_MISMATCH`), out-of-range `checkpoint_seq`, tampered post-checkpoint chain hash, and post-checkpoint state divergence.

### Task `7e.4`: Batch Executor on the Cold Side of the Barrier (`<vstd/batch.h>` + `<host/batch_worker.h>`)
- **Layer & Freestanding Trap to Avoid:**
  `<vstd/batch.h>` lives in `vstd/` and will be compiled under `-ffreestanding -mno-sse` in `7d.5`! **Never `#include <pthread.h>` or `<unistd.h>` inside `<vstd/batch.h>`.**
- **Clean Two-Header Split (Zero Compiler Changes):**
  1. **`<vstd/batch.h>` (`vstd` layer -> `rt`, `<vstd/channel.h>` ONLY; 100% freestanding):**
     - `vbatch_exchange_def(Name, ReqType, RespType, CapPow2)` bundling outbound request `vspsc_channel` (steady producer -> cold worker consumer) + inbound completion `vspsc_channel` (cold worker producer -> steady consumer).
     - Steady `@nolatency`-safe `vbatch_submit_steady(ex_ptr, req_val)` and `vbatch_poll_completions_steady(ex_ptr, out_resps, max_items, out_drained)`.
     - Cold-side `@cold @io @blocking`-annotated (`veriobjc_cold veriobjc_effect_io veriobjc_effect_blocking`) `vbatch_cold_drain_batch(ex_ptr, max_batch, handler_fn, wait_fn, ctx)` — because it carries `veriobjc_cold` + `veriobjc_effect_blocking`, calling it from steady `@nolatency` or default code is **immediately rejected at compile time** by Task 2.8.1!
  2. **`<host/batch_worker.h>` (`host` layer -> `rt`, `#if __STDC_HOSTED__`):**
     - Provides the hosted OS-blocking wait helper (`rt_batch_os_yield_or_sleep_cold`, `@cold @io @blocking`) for real two-thread/cold-worker execution on hosted Linux without polluting `vstd/`.
- **Ban Corpus Pairs:** `test_banned_batch_wait_in_steady.m` / `valid_objc_batch_wait_in_steady.m` (`@cold` / `@blocking` drain called in `@nolatency`), `test_banned_batch_submit_blocking.m`.

### Task `7e.5`: Parallel Determinism by Input Partitioning (`<vstd/partition.h>` or `<host/parallel_det.h>`)
- **Design (Zero Compiler Changes):**
  - Pure, multiplier-safe or SplitMix64/counter-based skip-ahead deterministic stream generator (`vdet_rng_at(seed, worker_id, item_idx)` in `<vstd/partition.h>`, `vstd` -> `rt`, `<vstd/pad.h>`) where output for global item `g = worker_id * items_per_worker + local_idx` (or interleaved stride) depends solely on `(seed, g)`.
  - Each of `W = 4` workers owns:
    1. A disjoint backing buffer + `VERIOBJC_SCOPED_STACK` arena (zero shared allocator state).
    2. A `valign_cacheline`-padded output slot from Task `7e.2` (zero false sharing, zero locks/atomics on the compute loop).
  - Unit & E2E verification (`TestVstdPartition.cpp` + `examples/lowlatency/parallel_partitioned_determinism.m`): run 1-thread serial reduction and 4-pthread partitioned run (`pthread` already linked in `unit_rt_tests`) -> assert **bit-identical `VOBJ v1` output bytes** across 100 runs, with `0` mutex/atomic symbols in the steady worker object (`nm` audit). Feeds `7b.4` directly as **Candidate `7c.4`** evidence.

### Task `7e.6` *(Optional — Strictly Friction-Log-Gated)*: `<vstd/expr.h>`
- **Rule:** **Skip by default.** Build `7e.6` *only* if `7b.1` / `7b.2` logs a concrete `LG-xxx` entry showing `vspan`/`vsimd` loop composition suffers real temporary-copy or ergonomics pain on the feed-handler pipeline.

---

## 🏎️ 5. Track 1 (Part II) Walkthrough — Block `7b` (HFT Feed-Handler Reference Demonstration)

*(Note: **zero `compiler/` edits** are permitted anywhere in Block `7b`. Update `tests/integration/run_examples_smoke_test.sh` in `7b.1` so `"$REPO_ROOT"/examples/lowlatency/*.m` is compiled with `-O2 -Werror` and `nm`-audited on every CTest run!)*

### Task `7b.1`: Reference Application & `examples/lowlatency/` `v1` Suite
1. **Flagship Pipeline (`examples/lowlatency/pipeline.m` + shared pipeline header `examples/lowlatency/feed_book_pipeline.h`):**
   - **Boot Phase (`veriobjc_cold`):**
     - Calibrates clock (`7a.1` `sys0_clock_cal_init`).
     - Reserves opaque capabilities (`7a.2` `sys0_boot_reserve_cores`, `sys0_boot_reserve_arena`, `sys0_boot_map_from_arena` over freestanding backing).
     - Initializes `vblocklist`-backed limit order book (`7e.1`), inbound wire `vdma_ring` (`3.11`), outbound `vdma_ring`, cold-side `vbatch_exchange` (`7e.4`), `vtimer_wheel` (`7a.3` stale-quote expiry timers), `vjournal` (`7a.5`/`7e.3`), and `vrunloop` (`7a.4`).
   - **Steady Path (`veriobjc_nolatency` — zero OS/heap/dynamic-dispatch):**
     - Pollable 0 (`poll_market_data_rx`): drains bounded wire frames via `vrunloop_drain_dma_ring`, parses flat ITCH-shaped add/modify/cancel/trade messages (`vvariant`/`vmatch` + `vresult`), updates price levels in `vblocklist` (`VERIOBJC_SCOPED_STACK` scratch for per-step work), emits top-of-book ticks to outbound DMA ring via `vjournal_submit_dma`, and posts audit/persistence batches via `vbatch_submit_steady`.
     - Pollable 1 (`poll_quote_timers`): expires stale orders via `vrunloop_poll_timers`.
     - Pollable 2 (`poll_batch_acks`): drains cold-worker completions via `vbatch_poll_completions_steady`.
   - **Cold Drain Side (`veriobjc_cold`):** drains `vbatch_cold_drain_batch` outside the hot loop.
2. **Belief-Test Examples (`examples/lowlatency/*.m`, `plan.md` §7b roadmap):**
   - `blocklist_orderbook.m` (growth past multiple blocks with pointer-survival + mark/rewind + `VOBJ v1` fuzz round-trip).
   - `arena_trace_sweep.m` (forward op-trace record on `VERIOBJC_SCOPED_STACK` + backward adjoint-style sweep + single-store reset).
   - `false_sharing_bench.m` (unpadded vs `valign_cacheline` partitioned counters through `<host/bench_harness.h>`).
   - `pipeline_batch_drain.m` (+ banned pair `examples/banned/valid_objc_pipeline_cold_drain_in_steady.m`).
   - `pipeline_checkpoint_replay.m` (mid-run `7e.3` checkpoint mark -> rewind -> bit-exact replay against `fixtures/journal_v1/checkpoint/`).
   - `parallel_partitioned_determinism.m` (4-worker disjoint `VERIOBJC_SCOPED_STACK` arenas == serial bit-exact output).
   - `model_product_static_dispatch.m` (`@sealed`/`@final` template-method decoupling with `0` `objc_msgSend` / `llvm-objdump -d` verification).
   - Every file carries its 1-line motivating provenance comment (100% original VeriObjC design, zero external code) and an entry in `examples/README.md`.

### Task `7b.2`: Friction Log Completion (`docs/veriobjc-lowlatency-frictions.md`)
- Audit every workaround or sharp edge hit across `7a`, `7e`, and `7b.1`.
- Ensure every `LG-xxx` entry uses the exact Part C vocabulary (`Found while`, `Symptom`, `Workaround`, `Candidate`, `Recommendation`, `Status`).
- Record explicit verdict on **`7e.6` (`<vstd/expr.h>`)**: build only if an `LG-xxx` entry demonstrates concrete need; otherwise mark `7e.6` `Skipped (no friction evidence)` in `plan.md`.

### Task `7b.3`: Measurement & Audit Artifacts (`docs/phase-7b-gate-evidence.md` + `fixtures/journal_v1/`)
- Commit reproducible host measurement & verification artifacts:
  1. **Cycle & Latency Gate Artifacts:** Raw p50/p99/p99.9 + teardown cycle records from `<host/bench_harness.h>` and `<host/latency_gate.h>` on `pipeline.m`, `false_sharing_bench.m`, and `parallel_partitioned_determinism.m` (recorded with CPU/compiler metadata, claiming nothing beyond the recorded artifact).
  2. **Survivor Report Audit:** `--effects-report`, `--branch-report`, and `--mono-report` outputs on `pipeline.m` verified clean (`0` steady-path effect survivors) via `rt_survivor_diff_audit` (`<host/survivor_report.h>`).
  3. **Audit Trifecta:** `nm` (`0` heap/libc-alloc/`objc_msgSend`/OS-wait symbols in steady functions), `llvm-objdump -d` hot-loop inspection, and `llvm-cov-23` 100% coverage on all new `7e` headers.
  4. **Pipeline Replay Golden:** Commit `fixtures/journal_v1/accept/hft_pipeline_v1.{bin,json}` + `hft_pipeline_v1_state.{bin,json}` proving end-to-end `run ➔ journal ➔ checkpoint ➔ bit-exact replay`.

### Task `7b.4`: Block `7c` Justification Memo (`docs/phase-7c-justification-memo.md`)
- Write the formal decision table using the exact Part C schema:

| Candidate | Evidence (Committed Artifact Paths) | Friction Rows | Stability Tier (`7d.2`) | Verdict (`promote \| defer \| reject`) | Revisit Condition |
| :--- | :--- | :--- | :---: | :---: | :--- |
| `7c.1` Effect-carrying function types | `docs/phase-7b-gate-evidence.md`, `vstd/include/vstd/runloop.h` | `LG-002` (+ any `7b` rows) | *(from `7d.2`)* | *(decided from evidence)* | ... |
| `7c.2` `@steady` module-level phase gate | `docs/phase-7b-gate-evidence.md`, `examples/lowlatency/pipeline.m` | `LG-001` (+ any `7b` rows) | *(from `7d.2`)* | *(decided from evidence)* | ... |
| `7c.3` Bounded-loop (`lmax`) & `@spin` checks | `docs/phase-7b-gate-evidence.md`, `vstd/include/vstd/{timer,runloop}.h` | *(any `7b` rows; else empty ➔ `defer`)* | *(from `7d.2`)* | *(fail-closed: no friction/evidence = `defer`)* | Also cross-checked with Task `8.0.1` refinement demotion |
| `7c.4` Compiler-attested determinism | `fixtures/journal_v1/`, `examples/lowlatency/parallel_partitioned_determinism.m` | *(any `7b` rows)* | *(from `7d.2`)* | *(decided from `7b.3` + `7e.5` evidence)* | ... |

- **Hard Gate Rule:** Only candidates receiving **`promote`** in `docs/phase-7c-justification-memo.md` (backed by committed `7b.3` artifacts AND a `≥ Stable` substrate grade from `7d.2`) advance to a Block `7c` execution guide.

---

## ⚠️ 6. Cross-Track Traps Checklist (Read Before Every Commit)

1. **`host` ↛ `vstd` Layer Boundary (`check_vstd_cohesion.sh`):** Any wire struct or enum shared between `<vstd/*.h>` and `<host/*.h>` (such as `7e.3` checkpoint records) MUST live in `rt/include/veriobjc_runtime.h`, never via `#include <vstd/...>` inside `host/`.
2. **`vstd` ↛ POSIX Header Leakage:** Never `#include <pthread.h>`, `<unistd.h>`, or `<stdio.h>` in `<vstd/*.h>` (`7e.4` `<vstd/batch.h>`, `7e.5` `<vstd/partition.h>`). Hosted thread/sleep runners belong in `host/include/host/*.h` or `#ifdef VERIOBJC_EXAMPLE_MAIN` / `unit_rt_tests`.
3. **Padding-Free Snapshot & Trace Structs:** Every struct serialized to `VOBJ v1` or compared via `memcmp` (`7e.3` checkpoints, `7b.1` order-book state) must have explicit padding fields and a `_Static_assert(sizeof(T) == sum_of_fields, ...)` (lesson from `7a.4`'s `vrunloop_step_result`!).
4. **Zero `pipefail` + `echo | grep -q` Races in Shell Gates:** In `7d.3`, `7d.4`, and `7d.5` bash scripts under `set -euo pipefail`, always use here-strings (`grep -q ... <<< "$VAR"`) or temp files — never `echo "$VAR" | grep -q` (lesson from `6.0.7` and `7a.5c`!).
5. **Subdirectory Smoke-Test Coverage:** Remember `examples/lowlatency/*.m` lives one directory deeper than `examples/*.m` — verify `run_examples_smoke_test.sh` actually iterates and `nm`-audits `examples/lowlatency/*.m`!