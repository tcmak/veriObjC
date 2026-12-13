# 📊 Phase 7b Gate Evidence & Reference Pipeline Audit (`v1` Baseline)

This document records the empirical **Block `7b` (`Task 7b.3`)** measurement, survivor, disassembly, coverage, and golden-replay artifacts for the HFT-shaped feed-handler reference demonstration ([`examples/lowlatency/pipeline.m`](../examples/lowlatency/pipeline.m) and the 7 belief-test programs in [`examples/lowlatency/`](../examples/lowlatency/)), assembled strictly over the shipped **Block `7a` + Block `7e`** library kit with **zero `compiler/` edits** (`git diff 26df1de^..HEAD -- compiler/` is empty).

Per the two-pass measurement model in [`plan.md`](../plan.md#L336-L341), this artifact establishes the **pre-refinement `v1` baseline** that:
1. Gates **Block `7c`** (`docs/phase-7c-justification-memo.md`, Task `7b.4`) and `Experimental` $\rightarrow$ `Stable` graduation in [`docs/stability.md`](./stability.md).
2. Serves as the immutable baseline diffed by **Task `7b.5` (`v2`)** after Phase 8 (`veriobjc_where` / `veriobjc_index`) lands.

---

## 1. Raw Cycle & Latency Gate Artifacts (`fixtures/bench_7b3_lowlatency_v1.txt`)

Recorded via `<host/bench_harness.h>` (`rt_bench_read_cycles`, `rt_bench_compute_stats`, `rt_bench_format_m6_line`) and verified via `<host/latency_gate.h>` (`rt_latency_gate_check` = `RT_LATENCY_GATE_OK`) under `clang-23 -std=gnu23 -O2` on `x86_64` Linux. Per Standing Rule 6 (*Zero Certification Theater*), numbers below are raw recorded cycle distributions for baseline diffing only—no comparative performance claims are made:

| `bench_id` | Source Example | Shape (`M×N×K`) | `p50` (cycles) | `p99` (cycles) | `p99.9` (cycles) | `teardown` (cycles) | Gate Verdict |
| :--- | :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| `lowlatency_7b_hft_pipeline_8step_v1` | [`pipeline.m`](../examples/lowlatency/pipeline.m) | `8×3×32` | `3198` | `4802` | `4802` | `18` | `PASS` (`RT_LATENCY_GATE_OK`) |
| `lowlatency_7b_false_sharing_unpadded_v1` | [`false_sharing_bench.m`](../examples/lowlatency/false_sharing_bench.m) | `4×1×8192` | `38766` | `38896` | `38896` | `1` | *(baseline reference)* |
| `lowlatency_7b_false_sharing_padded_64b_v1` | [`false_sharing_bench.m`](../examples/lowlatency/false_sharing_bench.m) | `4×1×8192` | `38756` | `61592` | `61592` | `1` | `PASS` (`RT_LATENCY_GATE_OK`) |
| `lowlatency_7b_partitioned_4lane_512p_v1` | [`parallel_partitioned_determinism.m`](../examples/lowlatency/parallel_partitioned_determinism.m) | `4×1×512` | `4616` | `4804` | `4804` | `1` | `PASS` (`RT_LATENCY_GATE_OK`) |

*(See also the multi-threaded contended false-sharing probe in [`fixtures/bench_7e2_false_sharing.txt`](../fixtures/bench_7e2_false_sharing.txt) recorded in Task `7e.2`.)*

### 1.1 Task `7f.9` Pre-Phase-8 Hardened Re-Record & Provisional / Bare-Metal Claim Gate (`Decision A3`)

Reproduced in 1 command via [`scripts/record_bench_v1.sh`](../scripts/record_bench_v1.sh) across **`10,000` samples per benchmark** (`RT_BENCH_MIN_SAMPLES_P999 = 10000`, 4 concurrent spin-barrier worker threads via `rt_bench_run_contended_lanes`, measurement-derived `rt_latency_derive_cpu_budget`, zero `dsp_mode` / `dollar_cents` filler) and verified on every CTest run in [`TestBenchHarness.cpp`](../tests/unit_rt/TestBenchHarness.cpp):

- **VM / Container / Un-Isolated Artifact ([`fixtures/bench_7b3_lowlatency_v1_vm_provisional.txt`](../fixtures/bench_7b3_lowlatency_v1_vm_provisional.txt)):** Recorded with `environment=vm-container core_isolation=none samples=10000` and `cycle_claim=recorded-only`.
- **Isolated Bare-Metal Slot ([`fixtures/bench_7b3_lowlatency_v1.txt`](../fixtures/bench_7b3_lowlatency_v1.txt)):** `scripts/record_bench_v1.sh` writes to `bench_7b3_lowlatency_v1.txt` **only** when `environment=bare-metal` **and** `core_isolation != none` (`isolcpus=...`), preventing accidental VM pollution.
- **Normative Claim Gate (`Decision A3`):** Phase 8 and Task `7b.5` (`v2`) may cite deterministic `-O2` `llvm-objdump -d` instruction and memory-operand counts from [`fixtures/hotloop_insn_budget_v1.json`](../fixtures/hotloop_insn_budget_v1.json) freely, **never** cycle deltas from `bench_7b3_lowlatency_v1_vm_provisional.txt` until an isolated bare-metal `bench_7b3_lowlatency_v1.txt` recording supersedes it.

---

## 2. Survivor Report Audit (`--effects-report`, `--branch-report`, `--mono-report`)

Compiled via `veriobjc-cc -O2 -Werror --effects-report --branch-report --mono-report -c`:

### 2.1 Flagship Pipeline (`examples/lowlatency/pipeline.m` + `feed_book_pipeline.h`)

| Function | Phase / Role | `--effects-report` Survivors | `--branch-report` (`Proven / Hinted / Unproven`) |
| :--- | :---: | :--- | :---: |
| `hft_decode_wire_frame` | `@pure @nolatency` | **`0` (effect-free)** | `0 / 0 / 10` |
| `hft_pipeline_compute_snapshot` | `@nolatency` | **`0` (effect-free)** | `0 / 0 / 8` |
| `hft_pipeline_build_persisted_state_` | `@nolatency` | **`0` (effect-free)** | `0 / 0 / 1` |
| `hft_find_active_order_` | `@nolatency` | **`0` (effect-free)** | `0 / 0 / 1` |
| `hft_poll_quote_timers` | `@nolatency` (Pollable 0) | **`0` (effect-free)** | `0 / 0 / 3` |
| `hft_poll_market_data_rx` | `@nolatency` (Pollable 1) | **`0` (effect-free)** | `0 / 0 / 15` |
| `hft_poll_batch_acks` | `@nolatency` (Pollable 2) | **`0` (effect-free)** | `0 / 0 / 2` |
| `hft_pipeline_enqueue_wire` | `@nolatency` | **`0` (effect-free)** | `0 / 0 / 1` |
| `hft_pipeline_step_steady` | `@nolatency` | **`0` (effect-free)** | `0 / 0 / 1` |
| `hft_pipeline_hot_step` | `@nolatency` | **`0` (effect-free)** | `0 / 0 / 1` |
| `hft_pipeline_serialize_state_vobj` | `@nolatency` | **`0` (effect-free)** | `0 / 0 / 1` |
| `hft_pipeline_mark_checkpoint_steady` | `@nolatency` | **`0` (effect-free)** | `0 / 0 / 3` |
| `hft_pipeline_export_journal_vobj` | `@nolatency` | **`0` (effect-free)** | `0 / 0 / 2` |
| `hft_pipeline_boot_init` | `@cold @io` | `3` `@io` (`sys0_boot_reserve_{cores,arena}`, `sys0_boot_map_from_arena`) | quarantined in `@cold` |
| `hft_pipeline_cold_drain_once` | `@cold @io @blocking` | `1` `@blocking` (`vbatch_cold_drain_batch_raw_`) | quarantined in `@cold` |

Live `--effects-report` / `--branch-report` compiler output is committed in [`fixtures/survivor_7b_pipeline_v1.txt`](../fixtures/survivor_7b_pipeline_v1.txt), diffed live in `run_examples_smoke_test.sh` (with injected-survivor regression self-test) and audited via `rt_survivor_diff_audit` (`<host/survivor_report.h>`) in [`TestLowLatencyPipeline.cpp`](../tests/unit_rt/TestLowLatencyPipeline.cpp).

### 2.2 Standalone Belief-Test Suite (`examples/lowlatency/*.m`)

| Example | Steady `--effects-report` | Steady `Unproven` Branches (`v1` Baseline for `7b.5`) | `nm -u` Undefined External Symbols |
| :--- | :--- | :---: | :--- |
| [`arena_trace_sweep.m`](../examples/lowlatency/arena_trace_sweep.m) | `0` (effect-free) | `5` (`run_arena_trace_reverse_sweep`) | ***(empty — 0 symbols)*** |
| [`blocklist_orderbook.m`](../examples/lowlatency/blocklist_orderbook.m) | `0` (effect-free) | `11` (`run_blocklist_orderbook_belief`) | ***(empty — 0 symbols)*** |
| [`false_sharing_bench.m`](../examples/lowlatency/false_sharing_bench.m) | `0` (effect-free) | `0` (`step_padded_lanes`) | ***(empty — 0 symbols)*** |
| [`model_product_static_dispatch.m`](../examples/lowlatency/model_product_static_dispatch.m) | `0` (effect-free) | `1` (`price_portfolio_step`) | ***(empty — 0 symbols)*** |
| [`parallel_partitioned_determinism.m`](../examples/lowlatency/parallel_partitioned_determinism.m) | `0` (effect-free) | `3` (`execute_partitioned_worker_lane`) | ***(empty — 0 symbols)*** |
| [`pipeline_batch_drain.m`](../examples/lowlatency/pipeline_batch_drain.m) | `0` (`steady_feed_trade_and_poll`) | `1` (`steady_feed_trade_and_poll`) | Hosted `.o`: `memcpy`, `memset`, `@cold`-only `nanosleep`/`sched_yield`; Bare-metal linked ELF (`7f.2`): **`0` undefined symbols** (link-level) |
| [`pipeline_checkpoint_replay.m`](../examples/lowlatency/pipeline_checkpoint_replay.m) | `0` (all steady helpers) | matches `pipeline.m` | Hosted `.o`: `memcpy`, `memset`, `@cold`-only `snprintf`; Bare-metal linked ELF (`7f.2`): **`0` undefined symbols** (link-level) |

---

## 3. Audit Trifecta — `nm`, `llvm-objdump-23 -d` & Literal-100% `llvm-cov-23`

1. **`nm` Symbol & Bare-Metal Link Audit (`run_examples_smoke_test.sh` & `check_bare_metal_freestanding.sh`):**
   - Across all 8 `examples/lowlatency/*.m` object files and standalone linked binaries (linked **without `-lobjc`**): **`0`** `objc_msgSend`, `objc_msg_lookup`, `__objc_exec_class`, `_OBJC_CLASS_*`, `_NSConcreteStackBlock`, `malloc`, or `free` symbols.
   - **Task `7f.2` Bare-Metal Link Scope (Honest Link-Level Statement):** [`pipeline_batch_drain.m`](../examples/lowlatency/pipeline_batch_drain.m) and [`pipeline_checkpoint_replay.m`](../examples/lowlatency/pipeline_checkpoint_replay.m) route all host/OS edge operations through the single shim boundary [`pipeline_platform_shims.h`](../examples/lowlatency/pipeline_platform_shims.h) (`-DVERIOBJC_BAREMETAL_BUILD=1` vs hosted `host/*`) with zero `#if` inside effect-checked logic. Both objects compile under `-ffreestanding -nostdlibinc -mno-sse` and link into the static `-nostdlib -Wl,-e,_start` bare-metal ELF against `libveriobjc_rt.a` (`ABI_VERSION: 2`) with **`0` undefined symbols** and **`0` `%xmm` instructions**. This bare-metal verification of the two pipeline examples is **link-level** (the pipeline entrypoints are anchored in the static link, not executed on bare-metal hardware; golden `.bin`/`.json` files continue to come from the hosted build, and [`TestRtFreestandingMem.cpp`](../tests/unit_rt/TestRtFreestandingMem.cpp) mechanically asserts that hosted and bare-metal shim runs emit byte-identical `VOBJ v1` journals).
2. **`llvm-objdump-23 -d` Disassembly Audit:**
   - **`price_portfolio_step` (`model_product_static_dispatch.m`):** `VeriObjCStaticDispatchPass` rewrites `[model evolveAtHorizon:shock:]` and `[*prod_slot evaluateTerminalSpot:]` into 16-bit tag-switched functions (`@__veriobjc_dispatch_TickDynamicsModel__evolveAtHorizon_shock_`, `@__veriobjc_dispatch_PayoffProduct__evaluateTerminalSpot_`), which LLVM `-O2` inlines directly into `price_portfolio_step` (`0` `callq` instructions in the entire `0xb7`-byte function body!).
   - **`hft_pipeline_hot_step` (`pipeline.m`):** Compiles to flat register bounds checks (`testq %rdi, %rdi`, ring `(head - tail) < 16`, monotonic tick compare) and bounded pollable iteration with zero heap or unwinder frames.
3. **Aggregate `llvm-cov-23` Coverage Across All 14 `rt/` + `7a` + `7e` Headers (`unit_rt_tests`):**
   - **`1,481 / 1,481` regions (`100.00%`)**
   - **`161 / 161` functions (`100.00%`)**
   - **`894 / 894` branches (`100.00%`)**
   - Every single header (`veriobjc_runtime.h`, `rt/dispatch.h`, `sys0/{time,mem,mmu}.h`, `vstd/{timer,runloop,journal,blocklist,pad,batch,partition}.h`, `host/{journal_replay,batch_worker}.h`) stands at literal **`100.00%`** region, function, and branch coverage.

---

## 4. End-to-End Pipeline Replay Golden Corpus (`fixtures/journal_v1/accept/`)

Committed in `fixtures/journal_v1/accept/` and verified on every CTest run by `GoldenPipelineFixturesAndSurvivorGateVerifyBitExact` in [`TestLowLatencyPipeline.cpp`](../tests/unit_rt/TestLowLatencyPipeline.cpp):

| Golden Artifact | Role | Bytes | Records / Tag | Checksum / Final Chain Hash | Verification |
| :--- | :--- | :---: | :---: | :---: | :--- |
| [`hft_pipeline_v1.bin`](../fixtures/journal_v1/accept/hft_pipeline_v1.bin) / [`.json`](../fixtures/journal_v1/accept/hft_pipeline_v1.json) | Full pipeline journal (`wire_rx`, `tob_dma_tx`, `checkpoint`, `timer_expire`, `batch_ack`) | `856` | `13` records (`0x4a4e`) | `tape=0x85dd4089`, `chain=0xc0683666` | `RT_JOURNAL_REPLAY_OK` + **856/856** single-byte mutations rejected |
| [`hft_pipeline_v1_ckpt.bin`](../fixtures/journal_v1/accept/hft_pipeline_v1_ckpt.bin) / [`.json`](../fixtures/journal_v1/accept/hft_pipeline_v1_ckpt.json) | Mid-run `VOBJ v1` checkpoint at `checkpoint_seq = 6` (`t = 1020`) | `192` | `1 × 168B` (`0x4842`) | `0xb6f48bfc` (bound in record `#6`) | `rt_journal_replay_from_checkpoint_vobj` replays only `6` post-mark records (`< 13`) $\rightarrow$ bit-exact match |
| [`hft_pipeline_v1_state.bin`](../fixtures/journal_v1/accept/hft_pipeline_v1_state.bin) / [`.json`](../fixtures/journal_v1/accept/hft_pipeline_v1_state.json) | Expected final `VOBJ v1` pipeline state (`t = 1060`) | `192` | `1 × 168B` (`0x4842`) | `0x79cb0012` | Identical output from live execution, full replay (`7a.5`), and checkpoint replay (`7e.3`) |

### 4.1 Task `7f.8` Multi-TU Byte-Framed Object Flagship Golden Corpus (`v1.5`, `Decision A2`)

While [`hft_pipeline_v1*`](../fixtures/journal_v1/accept/hft_pipeline_v1.json) and [`examples/lowlatency/pipeline.m`](../examples/lowlatency/pipeline.m) remain frozen as the C-callback-surface (`fn_effect`) canary, `Task 7f.8` upgrades the multi-TU object-style flagship ([`examples/lowlatency/pipeline_oo.m`](../examples/lowlatency/pipeline_oo.m) + 10 separate `examples/lowlatency/classes/Hft*.m` TUs) to variable-length little-endian byte wire framing (`16B` CANCEL, `24B` MODIFY/TRADE, `32B` ADD with truncated/oversized/unknown-kind rejection), duplicate-ID rejection, and a deterministic seeded `1,200`-message session verified bit-exact by `Task7f8SeededThousandMessageByteFeedMatchesCommittedGoldensBitExact` in [`TestLowLatencyPipeline.cpp`](../tests/unit_rt/TestLowLatencyPipeline.cpp):

| Golden Artifact (`v1.5` OO Flagship) | Role | Bytes | Records / Tag | Checksum / Final Chain Hash | Verification |
| :--- | :--- | :---: | :---: | :---: | :--- |
| [`hft_pipeline_oo_v15.bin`](../fixtures/journal_v1/accept/hft_pipeline_oo_v15.bin) / [`.json`](../fixtures/journal_v1/accept/hft_pipeline_oo_v15.json) | 1,200-message byte-framed OO pipeline journal (`wire_rx` LE packets, `tob_dma_tx`, `checkpoint`, `timer_expire`, `batch_ack`) | `134,360` | `2,099` records (`0x4a4e`) | `tape=0x50b7de9b`, `chain=0xdef08516` | `RT_JOURNAL_REPLAY_OK` via `HftReplayer` + corruption rejection |
| [`hft_pipeline_oo_v15_ckpt.bin`](../fixtures/journal_v1/accept/hft_pipeline_oo_v15_ckpt.bin) / [`.json`](../fixtures/journal_v1/accept/hft_pipeline_oo_v15_ckpt.json) | Mid-run 64-slot `VOBJ v1` checkpoint after 600 wire messages (`checkpoint_seq = 1078`) | `1,632` | `1 × 1,608B` (`0x484f`) | `0xb339a6c9` (bound in record `#1078`) | `rt_journal_replay_from_checkpoint_vobj` replays post-mark tail `< 2,099` $\rightarrow$ bit-exact match + corruption rejection |
| [`hft_pipeline_oo_v15_state.bin`](../fixtures/journal_v1/accept/hft_pipeline_oo_v15_state.bin) / [`.json`](../fixtures/journal_v1/accept/hft_pipeline_oo_v15_state.json) | Expected final 64-slot `VOBJ v1` OO state (`>= 9` live orders, duplicate-ID + capacity + unknown rejections, `>= 10` TTL expiries, `>= 20` acked batches) | `1,632` | `1 × 1,608B` (`0x484f`) | `0x705ec5dc` | Identical output from live `1,200`-msg execution, full replay, and checkpoint replay |

---

## 5. Task `7f.4` & `7f.8` Addendum — Object-Style vs. Callback Flagship Comparison

[`examples/lowlatency/feed_book_pipeline_oo.h`](../examples/lowlatency/feed_book_pipeline_oo.h) and [`examples/lowlatency/pipeline_oo.m`](../examples/lowlatency/pipeline_oo.m) (+ 10 separate `examples/lowlatency/classes/Hft*.m` TUs; `hft_oo_unity.m` deleted in `7f.6b` and `feed_book_pipeline_compat_v1.h` retired in `7f.8`) implement the multi-TU object-style flagship using `@sealed` `HftPollable` subclasses and `@final` `HftOrderBook`, `HftLedger`, `HftAuditChannel`, `HftPollableRunloop`, `HftFeedPipeline`, and `HftReplayer` classes (`0` indirect calls in the `-O2` hot loop pinned in [`fixtures/hotloop_insn_budget_v1.json`](../fixtures/hotloop_insn_budget_v1.json), `1` shared `HftOrderBook` driving both live execution and offline replay, and `0` undefined symbols in `bare_metal_steady_elf`). See the frozen `v1-vs-v1` matched-workload comparison table and house-idiom decision in **[`docs/phase-7f4-object-vs-callback-comparison.md`](./phase-7f4-object-vs-callback-comparison.md)**.
