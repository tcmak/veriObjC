# VeriObjC Stability Matrix & Release Governance Policy

> **Status:** Normative (`Task 7d.2` & `Task 7d.6`)  
> **Machine-Readable Manifest:** [`docs/spec/stability.json`](./spec/stability.json) *(valid JSON and valid YAML 1.2; parsed with Python 3 stdlib only)*  
> **Automated CI Gate:** [`scripts/check_stability_tiers.py`](../scripts/check_stability_tiers.py) / [`tests/integration/check_stability_tiers.sh`](../tests/integration/check_stability_tiers.sh) (`stability_tiers_tests`)

VeriObjC separates **what is already byte-frozen or contract-stable** from **what is actively dogfooded or draft** so contributors, downstream bare-metal targets, and automated verifiers never mistake an experimental API for a permanent ABI commitment—or accidentally wire a `Stable` primitive on top of an `Experimental` one.

---

## 1. The Four Governance Tiers & Promise Rules

Tiers are strictly ordered from strongest to weakest:

$$\text{Frozen} \; (3) \;>\; \text{Stable} \; (2) \;>\; \text{Experimental} \; (1) \;>\; \text{Provisional} \; (0)$$

| Tier | Rank | Compatibility Promise & Breakage Rule | Migration & CI Requirement |
| :--- | :---: | :--- | :--- |
| **`Frozen`** | `3` | **Bit-exact wire & symbol ABI lock.** Struct layouts, endianness, checksum polynomials, magic constants, and exported archive symbols (`rt/abi/libveriobjc_rt_v1.symbols`) never change incompatibly within `v1`. | Any incompatible revision **must** introduce a parallel versioned symbol/format (`VERIOBJC_TAPE_VERSION = 2`, `veriobjc_rt_abi_version = 2`, `fixtures/vobj_v2/`) while retaining `v1` golden validation. |
| **`Stable`** | `2` | **Source, semantic & diagnostic contract.** Function signatures, ownership/effect rules, `veriobjc-cc` flags, and registered `checks.json` diagnostic substrings remain backward-compatible across `0.1.x` commits. | Breaking a `Stable` API or demoting its tier fails `check_stability_tiers.py --diff` unless `abi_version` is bumped and a migration note is recorded in §6 of this document. |
| **`Experimental`** | `1` | **Shipped, 100% tested, surface-mutable.** Covered by the full Audit Trifecta (`llvm-cov` 100%, `nm`, `llvm-objdump`) and CI gates, but parameter shapes, macro spellings, or wire tags may be refined as real pipelines (`Block 7b`) or hardware targets exercise them. | Clearly labeled *experimental* in [`README.md`](../README.md) and header docblocks. Eligible to graduate to `Stable` once empirical gate artifacts (`7b.3`) are committed. |
| **`Provisional`** | `0` | **Design / roadmap candidate.** Specified in `plan.md` or execution guides (`Block 7e`, `Block 7c`, `Phase 8`, deferred `vosh`/`vpm`) prior to implementation or promotion gate passage. | **Zero shipped `Frozen`, `Stable`, or `Experimental` headers may reference `Provisional` symbols.** |

---

## 2. Per-Symbol Granularity & The "No Upward Dependency Inversion" Rule

### 2.1 Why Tiers Attach to Symbols (Not Coarse Files Alone)

Several foundational headers intentionally host symbols of different maturity so VeriObjC's strict layer table (`rt` $\leftarrow$ `vstd` / `sys0` $\leftarrow$ `hw`) stays minimal without header explosion:

- **`rt/include/veriobjc_runtime.h`** hosts **`Frozen`** wire/ABI anchors (`veriobjc_tape_header`, `veriobjc_to_bytes`, `veriobjc_from_bytes`, `veriobjc_rel{8,16,32}`, `veriobjc_rt_abi_version`), **`Stable`** core allocators/dispatch/clock strong types (`veriobjc_stack`, `veriobjc_pool`, `veriobjc_gen_pool`, `vticks`, `vns`), and **`Experimental`** hardware-stream / `Journal v1` wire helpers (`veriobjc_hw_kernel`, `vstream_def`, `veriobjc_journal_record_v1`).
- **`<sys0/mem.h>`** hosts **`Stable`** freestanding memory primitives (`sys0_memset`, `sys0_memcpy`, `sys0_memcpy_nt`, `sys0_memcmp`) alongside **`Experimental`** Task `7a.2` boot capabilities (`vcore_set`, `varena_cap`).
- **`<sys0/mmu.h>`** hosts **`Stable`** MMU page/PTE/region descriptors (`sys0_wb_region_t`, `sys0_dma_region_t`, `sys0_mmu_encode_pte`) alongside **`Experimental`** `vmap_cap` boot capabilities.
- **`<sys0/time.h>`** hosts **`Stable`** cycle-counter fences (`sys0_rdtsc`, `sys0_lfence`) alongside **`Experimental`** Task `7a.1` `@cold` calibration & virtual clock APIs (`sys0_clock_cal_init`, `sys0_ticks_to_ns`).

Grading at **per-symbol granularity** allows `<hw/loopback.h>` (`Stable`) to `#include <sys0/mem.h>` and call `sys0_memset`/`sys0_memcpy` (`Stable`) without false positives—while still failing closed the instant `<hw/loopback.h>` touches `varena_cap` (`Experimental`)!

### 2.2 Two-Level CI Enforcement ("No Upward Vegetables" — Task `7d.6`)

[`scripts/check_stability_tiers.py`](../scripts/check_stability_tiers.py) enforces strict downward-only dependency monotonicity on every build:

1. **Header `#include` Closure (`clang -H`):** A header exporting any `Frozen` or `Stable` symbol may **never** `#include` (directly or transitively) a repository header whose *highest* exported symbol tier is `< Stable` (e.g., `<vstd/span.h>` including `<vstd/timer.h>` fails CI immediately).
2. **Per-Symbol Token Consumption:** Within and across all headers (including mixed-tier headers), a top-level macro, typedef, struct, enum, or `static inline` function at tier $T$ may **never** reference a repository symbol at tier $T_{\text{dep}} < T$:
   - `Frozen` symbols may consume **only** `Frozen` symbols.
   - `Stable` symbols may consume **only** `Frozen` or `Stable` symbols (never `Experimental` or `Provisional`).
   - `Experimental` symbols may consume `Frozen`, `Stable`, or `Experimental` symbols (never `Provisional`).

---

## 3. Subsystem Stability Matrix (`0.1.0` Baseline)

### 3.1 Runtime, Standard Library, Hardware & Host Headers (`40` Public Headers)

| Layer | Header(s) | Default Tier | Per-Symbol Overrides | Notes & Corpus |
| :--- | :--- | :---: | :--- | :--- |
| `rt` | `rt/include/veriobjc_runtime.h` | `Stable` | `28` `Frozen` (`VOBJ v1`, `RelPtr`, `veriobjc_rt_abi_version`); `12` `Experimental` (`veriStream`) | `veriObjC(...)`, `vticks`, `vns`, and `Journal v1` / checkpoint wire helpers are **`Stable`** |
| `rt` | `<rt/dispatch.h>` | `Stable` | — | Closed-world static dispatch & selector hash macros |
| `vstd` | `<vstd/atomic.h>`, `<vstd/channel.h>`, `<vstd/contracts.h>`, `<vstd/execution.h>`, `<vstd/hash.h>`, `<vstd/io.h>`, `<vstd/map.h>`, `<vstd/result.h>`, `<vstd/simd.h>`, `<vstd/span.h>`, `<vstd/stack.h>`, `<vstd/string.h>`, `<vstd/strong.h>`, `<vstd/variant.h>`, `<vstd/vector.h>` | `Stable` | — | Core Phase 3 verifiable standard library (`15` headers) |
| `vstd` | `<vstd/timer.h>`, `<vstd/runloop.h>`, `<vstd/journal.h>`, `<vstd/blocklist.h>`, `<vstd/pad.h>`, `<vstd/batch.h>`, `<vstd/partition.h>` | `Stable` | — | Blocks `7a` + `7e` low-latency kit (`7` headers; graduated via [`docs/phase-7b-gate-evidence.md`](./phase-7b-gate-evidence.md)) |
| `vstd` | `<vstd/stream.h>`, `<vstd/ternary.h>`, `<vstd/clock_sealed.h>`, `<vstd/runloop_sealed.h>` | `Experimental` | — | Compile-time streaming wires, `ContextCap` KV arena, 2-bit ternary CPU fallback, closed-world `@sealed` `VClock` / `vtimer_spin_until_clock`, and `vrunloop_sealed_def` object runloop |
| `sys0` | `<sys0/boot.h>`, `<sys0/mem.h>`, `<sys0/mmu.h>`, `<sys0/time.h>` | `Stable` | — | Freestanding hardware floor + `7a.1`/`7a.2` calibration & sealed boot capabilities (`vcore_set`, `varena_cap`, `vmap_cap`) |
| `hw` | `<hw/loopback.h>` | `Stable` | — | Non-blocking driver-as-library UART/NIC loopback |
| `host` | `<host/bench_harness.h>`, `<host/latency_gate.h>`, `<host/smt_bridge.h>`, `<host/survivor_report.h>`, `<veriobjc_host_io.h>`, `<host/journal_replay.h>`, `<host/batch_worker.h>` | `Stable` | — | Hosted benchmark, Z3 `QF_BV` bridge, survivor diff, `@cold` file staging, `Journal v1` + checkpoint replay verifier, and `@cold` batch drain |

### 3.2 Dialect Checks (`docs/spec/dialect-v0/checks.json`)

- **`Stable` (`63` descriptors):** `VOBJC-DYN-001`..`019` (closed-world object/dispatch bans & fail-closed override restatement), `VOBJC-MEM-001`..`031` (stack/pool/CFG escape/move/effect/capability-field/clock-domain/`vblocklist`/`@partitioned`/closed-world `@sealed` message-send effect gates), `VOBJC-META-001`..`013` (`vgeneric`, `vconstexpr`, exhaustive `vmatch`, Z3 `QF_BV` contracts, annotation allowlist, and canonical `veriObjC(...)` surface spelling gate).
- **`Experimental` (`11` descriptors):** `VOBJC-HW-001`..`004` (`veriStream` width/`ContextCap` & `objc_hw_kernel` zero-DSP call-graph checks), `VOBJC-META-014`..`015` (`7c.1` unqualified indirect-call ban & split-polarity `fn_effect` conversion subtyping), `VOBJC-META-016` (`9.1.2c` whole-TU position-independent `vconstexpr` definition requirement), `VOBJC-META-017` (`7f.6b` same-`FileID` `@sealed` family hierarchy rule), `VOBJC-MEM-032`..`033` (`7c.2` opaque-capability aggregate-init seal & `veriObjC(steady_begin)`/`veriObjC(steady_end)` phase gate), and `VOBJC-MEM-034` (`7f.5` indirect-call stack-reference escape ban).

### 3.3 Compiler Driver Flags (`veriobjc-cc`)

`10` shipped driver flags (`--smt-verify`, `--smt-report`, `--smt-timeout-ms`, `--z3-path`, `--effects-report`, `--branch-report`, `--mono-report`, `--export-header-stdout`, `--version`, `-h`/`--help`) are **`Stable`**, and `1` audit flag (`--opaque-report`, Task `7f.6` zero-unanalyzed-construct steady-path gate) is **`Experimental`**.

### 3.4 Wire Formats & Golden Corpora

| Format | Magic / Tag | Tier | Golden Corpus | Guarantee |
| :--- | :---: | :---: | :--- | :--- |
| **`VOBJ v1`** (`struct veriobjc_tape_header` + `RelPtr`) | `0x564F424A` (`"VOBJ"`, `v1`) | **`Frozen`** | [`fixtures/vobj_v1/`](../fixtures/vobj_v1/) | 24-byte header + FNV-1a-32 checksum + `veriobjc_rel{8,16,32}` offset rules locked across releases |
| **Journal v1** (`struct veriobjc_journal_record_v1` & `veriobjc_journal_checkpoint_v1` inside `VOBJ v1`) | `0x4A4E` (`"JN"`, `v1`) | **`Stable`** | [`fixtures/journal_v1/`](../fixtures/journal_v1/) & [`fixtures/journal_v1/checkpoint/`](../fixtures/journal_v1/checkpoint/) | 64-byte chained ring record + 32-byte checkpoint payload (`7a.5`, `7e.3`, `7b.3` `hft_pipeline_v1*` goldens) |

### 3.5 Dialect Surface Spellings (`dialect_surface` in `docs/spec/stability.json` — Task `7f.3` & Block `7c`)

- **Canonical User-Facing Annotation Surface (`veriObjC(...)` — `22` `Stable` + `3` `Experimental` `hw_kernel`, `steady_begin`, `steady_end`):** Following the Task `7f.3` Clang 23 spike and maintainer decision ([`docs/annotation-spelling-inventory-and-spike.md`](./annotation-spelling-inventory-and-spike.md), `LG-009`) and Task `7c.2` spike ([`docs/steady-region-gate-spike.md`](./steady-region-gate-spike.md), `LG-019`), all user-facing annotations use **`veriObjC(...)`** (including nested `veriObjC(pre("..."), post("..."))` contracts, `veriObjC(fn_effect(...))` for `7c.1` function-pointer types, and `veriObjC(steady_begin)` / `veriObjC(steady_end)` phase regions, plus declaration keywords `vconstexpr`/`vtrait` routing through `veriObjC(...)`), enforced at compile time by `VOBJC-META-013`.
- **Internal Container & Capability Structural Tags (`17` `AnnotateAttr` tags):** Emitted solely inside official kit headers (`12` `Stable` in `vstd/`, `4` `Experimental` in `<vstd/stream.h>`, and `1` `Experimental` `objc_opaque_cap` in `<sys0/mem.h>` / `<sys0/mmu.h>`).
- **Function-Effect Type Qualifiers (`7` `Experimental` entries in `dialect_surface.fn_effect_type_qualifiers`):** `veriObjC(fn_effect(...))` plus the six migrated callback typedef qualifiers across `<vstd/runloop.h>`, `<sys0/time.h>`, `<vstd/timer.h>`, `<vstd/batch.h>`, and `<host/journal_replay.h>`.

---

## 4. Promotion Gates (How Items Move Up Tiers)

1. **`Provisional` $\rightarrow$ `Experimental`:** Requires Red $\rightarrow$ Green unit + plugin + dual-direction ban-corpus tests, 100% `llvm-cov` region/function/branch coverage, `check_vstd_cohesion.sh` compliance, and registration in both `checks.json` and `stability.json`.
2. **`Experimental` $\rightarrow$ `Stable`:** Requires dogfooding on a composed end-to-end workload (e.g., Block `7b` HFT feed-handler pipeline artifacts in `7b.3`), **including at least one object-style (`@sealed` / `@final`) workload** (such as [`examples/lowlatency/pipeline_oo.m`](../examples/lowlatency/pipeline_oo.m), added per Task `7f.4` Step 4 so the object model is exercised alongside C/macro substrates), with zero open soundness defects. **Block `7c` entry gate (`plan.md` §7c):** no language-property hardening candidate (`7c.1`–`7c.4`) may enter planning unless its justification memo row (`7b.4`) is `promote` **and** its underlying substrate holds a `>= Stable` grade here.
   - **Normative Friction-Log Graduation & Demotion Rule (`Task 7f.5`):**
     - **Open soundness-class `LG-*` entries strictly block graduation** from `Experimental` $\rightarrow$ `Stable` for any header, check, or surface spelling whose contract has an unclosed soundness gap (i.e., unsafe or effect-violating code accepted without diagnostic). If a soundness-class `LG-*` entry is discovered against an *already-`Stable`* item, it must either be closed with Red $\rightarrow$ Green plugin + ban-corpus tests within the active hardening wave (as `7c.1` + `7c.2` + `7f.5` closed `LG-001`..`LG-004` and indirect-call escape `VOBJC-MEM-034`, as `7f.6` closed `LG-012` and `LG-018` alongside recursive-helper SCC caching, `arr[i]` move aliasing, and `veriobjc_sealed_alloc` size/tag checks, and as `7f.6b` closes `LG-016` prior to `7f.9` / Phase 8) **or** the affected symbol/header must be explicitly demoted to `Experimental` with an `abi_version` bump and §6 migration entry.
     - **Open fail-closed ergonomic/over-rejection entries** (e.g., `LG-013` construction non-null witness checks, `LG-014` runtime fail-closed abstract bases, `LG-015` anonymous class extensions; note `LG-005` and `LG-011` were promoted and closed in `Task 7f.6`), **codegen-optimization entries** (`LG-006` residual runtime bounds branches), and **future attestation-tier candidates** (`LG-007` `7c.4` compiler-attested determinism) do **not** compromise soundness and therefore do **not** block `Stable` status while their fail-closed workarounds are tested.
3. **`Stable` $\rightarrow$ `Frozen`:** Reserved for persisted/cross-process binary boundaries (`libveriobjc_rt.a` symbol surface, `VOBJ` / `Journal` wire envelopes) backed by positive + negative byte-level golden corpora.

---

## 5. CI Verification & Tier-Diff Archival

```bash
# Full repository completeness + clang -H + per-symbol tier-inversion audit
python3 scripts/check_stability_tiers.py

# Compare a candidate manifest against a baseline (Task 6.3 report archival integration)
python3 scripts/check_stability_tiers.py --diff baseline_stability.json docs/spec/stability.json

# Run full CTest gate (includes 6 negative self-tests in /tmp shadow trees)
ctest --test-dir build -R stability_tiers_tests --output-on-failure
```

---

## 6. Compatibility & Migration Log

- **`0.1.0` (`ABI_VERSION: 1`):** Initial governance baseline established (`Tasks 7d.2` & `7d.6`). Zero demotions.
- **`0.1.0+7b` (`ABI_VERSION: 1`, Post-`7b.3` Graduation):** Graduated the dogfooded Blocks `7a` + `7e` low-latency substrates (`<sys0/{time,mem,mmu}.h>`, `<vstd/{timer,runloop,journal,blocklist,pad,batch,partition}.h>`, `<host/{journal_replay,batch_worker}.h>`, `Journal v1` wire envelope, and `VOBJC-MEM-026`..`030`) from `Experimental` $\rightarrow$ **`Stable`** on the strength of [`docs/phase-7b-gate-evidence.md`](./phase-7b-gate-evidence.md) (`0` demotions).
- **`0.1.0+7f.2` (`ABI_VERSION: 2`, Freestanding `mem*` Surface):** Added `-fno-builtin` `memcpy`, `memset`, `memmove`, and `memcmp` to `libveriobjc_rt.a` (`rt/src/veriobjc_mem.c` + `rt/abi/libveriobjc_rt_v1.symbols`), incrementing `veriobjc_rt_abi_version` `1` $\rightarrow$ `2` per the Task `7d.4` symbol-freeze rule (`0` demotions).
- **`0.1.0+7f.8` (`ABI_VERSION: 2`, Multi-TU Byte-Framed `v1.5` Re-Audit):** Re-audited all `Stable` Block `7a` + `7e` low-latency kit headers, `<sys0/*>`, `<host/*>`, and `VOBJC-DYN-001`..`019` / `VOBJC-MEM-001`..`031` against the 10-TU, variable-length little-endian byte-framed `1,200`-message OO workload (`pipeline_oo.m` + `hft_pipeline_oo_v15*`) after closing all soundness-class `7f` friction items (`LG-001`..`LG-005`, `LG-009`..`LG-012`, `LG-016`..`LG-019`). All `Stable` promotions hold (`0` demotions); `<vstd/clock_sealed.h>`, `<vstd/runloop_sealed.h>`, `VOBJC-META-014`..`017`, and `VOBJC-MEM-032`..`034` remain `Experimental` pending Phase 8 / `7b.5` (`v2`).
- **`0.1.0+7f.3a` (`ABI_VERSION: 2`, Dialect Surface Section):** Added `dialect_surface` to `docs/spec/stability.json` (enforced by `check_stability_tiers.py` + Self-Test G against `PluginMain.cpp` and `AstBanChecks.cpp`), grading all `23` user-facing annotation surface spellings **`Experimental`** until the `7f.3` canonical-spelling decision and repository sweep close.
- **`0.1.0+7f.3` (`ABI_VERSION: 2`, Canonical `veriObjC(...)` Surface Graduation):** Recorded the `Option A+: veriObjC(...)` spelling decision (`LG-009`), swept headers/examples/tests/diagnostics onto `veriObjC(...)`, added `VOBJC-META-013` (`Stable`) rejecting non-canonical spellings and private `_VERIOBJC_*` references outside `rt/include/veriobjc_runtime.h`, and graduated the `22` non-hardware `dialect_surface.annotations` from `Experimental` $\rightarrow$ **`Stable`** (`hw_kernel` remains `Experimental`).
- **`0.1.0+7c/7f.5` (`ABI_VERSION: 2`, Indirect-Call & `@steady` Soundness Closure + `Stable` Tier Reconciliation):** Closed `LG-001`..`LG-004` and `LG-019` ahead of `7f.5` tier reconciliation via `7c.1` (`VOBJC-META-014`/`015` + `veriObjC(fn_effect(...))` qualifiers on `<vstd/runloop.h>`, `<sys0/time.h>`, `<vstd/timer.h>`, `<vstd/batch.h>`, and `<host/journal_replay.h>`), `7c.2` (`VOBJC-MEM-032` `objc_opaque_cap` `InitListExpr` seal + `VOBJC-MEM-033` per-`FileID` `veriObjC(steady_begin)`/`veriObjC(steady_end)` phase gate), and `7f.5` (`VOBJC-MEM-034` indirect-call stack-reference escape ban), all graded `Experimental` alongside `VOBJC-META-016` (`9.1.2c`). Because `LG-001`..`LG-004` closed first, zero `Stable` callback- or capability-bearing headers required demotion (`0` demotions); remaining `7f.4`-surfaced plugin checks `LG-012`, `LG-016`, and `LG-018` close immediately next in `Tasks 7f.6`/`7f.6b` under §4's Friction-Log Graduation & Demotion Rule.
- **`0.1.0+7f.6` (`ABI_VERSION: 2`, Unrun Probe Shapes, `LG-005`/`LG-011`/`LG-012`/`LG-018` Closure & `--opaque-report` Debt Gate):** Closed mutually recursive helper summary SCC caching order-dependence (`VOBJC-MEM-001`), array-element (`arr[i]`) move/pool-free aliasing (`VOBJC-MEM-005`), `veriobjc_sealed_alloc` literal/wrong-class `sizeof` & 16-bit FNV-1a type-tag validation (`VOBJC-DYN-018`), `clang::CFG` `vresult` guard-clause dominance (`VOBJC-MEM-014`, `LG-005`), `ObjCIvarRefExpr` + closed-world `ObjCMessageExpr` escape summaries & arena-provenance reconciliation (`VOBJC-MEM-001`, `LG-011`/`LG-012`), and kit-header `Preprocessor::getMacroDefinitionAtLoc` macro provenance (`VOBJC-META-013`, `LG-018`), proven order-invariant under `9.1.1`/`9.1.2`, and added `--opaque-report` (`Experimental`, gated at `Opaque: 0 (fully-analyzed)` across flagship steady methods; `0` demotions).
- **`0.1.0+7f.6b` (`ABI_VERSION: 2`, Header-Closed Multi-TU `@sealed`/`@final` Lowering & `LG-016` Closure):** Added `VOBJC-META-017` (`Experimental`, enforcing same-`FileID` `@sealed` hierarchies with a compiler-derived zero-method marker exemption), promoted `.m` `@sealed`/`@final` `_i_*`/`_c_*` bodies to `ExternalLinkage` (and header-inline `@implementation` bodies to `LinkOnceODRLinkage`), synthesized ODR-identical `LinkOnceODRLinkage` `__veriobjc_dispatch_<Base>__<sel>` tables across TUs, added `VStepClock` to `Experimental` `<vstd/clock_sealed.h>` and `vrunloop_sealed_decl`/`vrunloop_sealed_impl` to `Experimental` `<vstd/runloop_sealed.h>`, retired `examples/lowlatency/classes/hft_oo_unity.m`, and compiled all 10 `classes/Hft*.m` flagship files as separate `.o` translation units (`0` demotions).
