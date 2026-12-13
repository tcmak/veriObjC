# 🔍 Phase 7a Wave-Boundary Review & Evidence Audit (`docs/phase-7a-review-audit.md`)

This document records the wave-boundary verification evidence closing **Block 7a — Low-Latency Library Kit (`Tasks 7a.1–7a.5`)** per [`AGENTS.md`](../AGENTS.md) §3.2, [`plan.md`](../plan.md) (Phase 7 wave-boundary rule), and [`phase-7-kickoff-7a-execution-guide-trigger-map-evidence-templates.md`](../old_execution_guides/phase-7-kickoff-7a-execution-guide-trigger-map-evidence-templates.md) Parts A–C.

*(Scope note: **Task 7a.6** (`vpm init --template=lowlatency`) is explicitly deferred alongside **Tasks 6.0 (`vosh`)** and **6.1 (`vpm`)** by maintainer decision; all five core library deliverables `7a.1`–`7a.5` are shipped and verified.)*

---

## 1. Standing Rules Compliance (`Rules 8–11`)

| Rule | Requirement | Evidence | Status |
| :--- | :--- | :--- | :---: |
| **Rule 8 (Zero Compiler Changes)** | Zero edits to `compiler/` across all of Block `7a`; plugin sharp edges recorded in [`docs/veriobjc-lowlatency-frictions.md`](./veriobjc-lowlatency-frictions.md). | `git log --stat 8ff1e62^..HEAD -- compiler/` is completely empty (`0` files touched); `LG-001` (`7a.2` → `7c.2`) and `LG-002` (`7a.4` → `7c.1`) logged. | ✅ |
| **Rule 9 (Capability Hygiene)** | `vcore_set`, `varena_cap`, `vmap_cap` produced only by `@cold @io` boot functions, sealed with `SYS0_CAP_BOOT_SEAL`, direct field access rejected at compile time, freestanding `veriobjc_stack` fallback shipped. | `<sys0/mem.h>`, `<sys0/mmu.h>`, `TestSys0Caps.cpp`, `test_banned_capability_{direct_access,forged_init}.m`, `valid_objc_capability_{direct_access,forged_init}.m`. | ✅ |
| **Rule 10 (Virtual Clock Rule)** | Zero wall-clock or hardware `rdtsc` reads in any `7a` unit test; time enters strictly via injected virtual tick sources. | Verified across `TestSys0Time.cpp`, `TestSys0Caps.cpp`, `TestVstdTimer.cpp`, `TestVstdRunloop.cpp`, and `TestVstdJournal.cpp` (`rt_bench_read_cycles` used solely in host bench-artifact smoke test, claiming nothing). | ✅ |
| **Rule 11 (`sys0/` Hardware Floor)** | Zero POSIX headers, `malloc`, or sockets in `sys0/`; layer table enforced by `check_vstd_cohesion.sh`. | `ctest -R vstd_cohesion_tests` (`sys0 -> rt` only; `vstd -> rt, vstd` only; `host -> rt, host` only). | ✅ |

---

## 2. Audit Trifecta — `llvm-cov-23` Coverage Across Block 7a & Shared `rt/` Headers

Measured via `unit_rt_tests` (`llvm-cov-23 report` on Clang/LLVM 23.1.5):

| Header | Task | Regions | Functions | Branches | Notes |
| :--- | :---: | :---: | :---: | :---: | :--- |
| [`rt/include/veriobjc_runtime.h`](../rt/include/veriobjc_runtime.h) | Hoisted `vticks`/`vns` (`7a.3`) + `veriobjc_journal_record_v1` (`7a.5`) | `455/455` (**100.00%**) | `69/69` (**100.00%**) | `262/262` (**100.00%**) | `-ffreestanding -mno-sse`, `0` float/double |
| [`rt/include/rt/dispatch.h`](../rt/include/rt/dispatch.h) | Freestanding sealed dispatch | `39/39` (**100.00%**) | `4/4` (**100.00%**) | `20/20` (**100.00%**) | Unchanged `100.00%` baseline |
| [`sys0/include/sys0/time.h`](../sys0/include/sys0/time.h) | `7a.1` | `78/79` (**98.73%**) | `11/12` (**91.67%**) | `55/56` (**98.21%**) | Sole unexecuted inline is 4-line hardware `sys0_read_ticks()` (`lines 70–73` calling `sys0_rdtsc`), intentionally excluded from unit tests by **Rule 10** |
| [`sys0/include/sys0/mem.h`](../sys0/include/sys0/mem.h) | `7a.2` (`vcore_set`, `varena_cap`) | `113/113` (**100.00%**) | `15/15` (**100.00%**) | `64/64` (**100.00%**) | Includes `veriobjc_stack` freestanding fallback |
| [`sys0/include/sys0/mmu.h`](../sys0/include/sys0/mmu.h) | `7a.2` (`vmap_cap`) | `87/87` (**100.00%**) | `13/13` (**100.00%**) | `44/44` (**100.00%**) | Includes `sys0_map_cap_bind_stack` fallback |
| [`vstd/include/vstd/timer.h`](../vstd/include/vstd/timer.h) | `7a.3` | `108/108` (**100.00%**) | `9/9` (**100.00%**) | `64/64` (**100.00%**) | Radix-$2^B$ wheel, `0` `/`, `%`, or `*` on hot path |
| [`vstd/include/vstd/runloop.h`](../vstd/include/vstd/runloop.h) | `7a.4` | `109/109` (**100.00%**) | `6/6` (**100.00%**) | `70/70` (**100.00%**) | Padding-free `152B` `vrunloop_step_result` |
| [`vstd/include/vstd/journal.h`](../vstd/include/vstd/journal.h) | `7a.5` | `114/114` (**100.00%**) | `6/6` (**100.00%**) | `70/70` (**100.00%**) | `64B` cache-line records + FNV-1a chain |
| [`host/include/host/journal_replay.h`](../host/include/host/journal_replay.h) | `7a.5` | `68/68` (**100.00%**) | `1/1` (**100.00%**) | `44/44` (**100.00%**) | Bit-exact `VOBJ v1` replay verifier |
| **TOTAL (All 9 Headers)** | **`7a.1`–`7a.5`** | **`1171/1172` (99.91%)** | **`134/135` (99.26%)** | **`693/694` (99.86%)** | **100.00% on every virtual-clock-testable function** |

---

## 3. Audit Trifecta — `--effects-report` & `nm` Symbol Audit on Block 7a Examples

Compiled at `-O2 -Werror` via `veriobjc-cc --effects-report -c`:

| Example | `--effects-report` Steady-Path Survivors | `--effects-report` `@cold` Boot Survivors | `nm -u` Undefined Symbols | Heap / `objc_msgSend` / OS Syscall Symbols |
| :--- | :--- | :--- | :--- | :---: |
| [`examples/clock_domain_calibration.m`](../examples/clock_domain_calibration.m) | `0` (effect-free) | `boot_calibrate`: `0` | *(empty)* | **0** |
| [`examples/capability_boot_to_steady.m`](../examples/capability_boot_to_steady.m) | `steady_consume_batch`: `0` (effect-free) | `boot_reserve_system_caps`: `3` `@io` (`sys0_boot_reserve_cores`, `sys0_boot_reserve_arena`, `sys0_boot_map_from_arena`) | *(empty)* | **0** |
| [`examples/timer_wheel_deadlines.m`](../examples/timer_wheel_deadlines.m) | `steady_timer_step`, `steady_bounded_wait`: `0` (effect-free) | `run_timer_wheel_demo`: `0` | `U memset` (compiler zero-init intrinsic) | **0** |
| [`examples/runloop_step_pollables.m`](../examples/runloop_step_pollables.m) | `poll_feed_cmds`, `poll_wire_rx`, `poll_heartbeats`, `steady_step_once`: `0` (effect-free) | `run_runloop_example_demo`: `0` | *(empty)* | **0** |
| [`examples/journal_ring_replay.m`](../examples/journal_ring_replay.m) | `steady_record_and_emit`: `0` (effect-free) | `run_journal_example_demo`: `0` | `U memcpy`, `U memset` (compiler block-copy intrinsics) | **0** |

`nm build/libveriobjc_rt.a` exports solely `0000000000000000 R veriobjc_rt_abi_version` (`0` undefined symbols).

---

## 4. Audit Trifecta — `llvm-objdump-23 -d` Hot-Path Disassembly Spot-Checks

1. **`steady_bounded_wait` (`examples/timer_wheel_deadlines.m`):**
   - `vtimer_spin_until` with inline `example_poll_tick` lowers at `-O2` to a 5x-unrolled register-only countdown loop (`cmpq %r9, %rcx` .. `addq $0x5, %r9; cmpl $0x64, %r9d; jne`), returning `0` (`VTIMER_OK`) on expiry or `$0x7` (`VTIMER_ERR_SPIN_BUDGET_EXHAUSTED`) — **zero stack frame (`subq %rsp` = 0), zero function calls, zero `div`/`idiv`**.
2. **`steady_timer_step` (`examples/timer_wheel_deadlines.m`):**
   - Hierarchical radix-$2^B$ bucket selection and top-down cascade compile strictly to `xorq`, `shrq`, `shlq`, and `andl` bitmask operations — **`0` `div` or `idiv` instructions anywhere in `timer_wheel_deadlines.o`**.
3. **`steady_step_once` (`examples/runloop_step_pollables.m`):**
   - Zeroes the padding-free `152`-byte (`0x98`) `vrunloop_step_result` via `xorps %xmm0, %xmm0` + 8 `movups` stores, checks monotonic clock (`cmpq (%rdi), %rsi; jb`), dispatches each bounded pollable, and enforces the runtime `lmax` post-check (`cmpl (%r13), %eax` against `pollable.budget`).
4. **`steady_record_and_emit` (`examples/journal_ring_replay.m`):**
   - Indexes 64-byte journal records via a single cache-line shift (`shlq $0x6, %rbx`), zeroes the 32-byte payload window with two `movups %xmm0`, writes the flat event inline, chains `veriobjc_journal_record_hash`, and updates `head_hash` and `count` in place with zero heap or OS calls.

---

## 5. Golden Replay Corpus (`fixtures/journal_v1/`) & Part B / Part C Handoff

- **Accept Corpus (`fixtures/journal_v1/accept/`):** `spsc_dma_3event.{bin,json}`, `spsc_dma_3event_state.{bin,json}`, and `empty_0event.{bin,json}` verified bit-exact under `rt_journal_replay_and_verify_vobj` + exhaustive single-byte mutation sweep across all `216` wire bytes.
- **Reject Corpus (`fixtures/journal_v1/reject/`):** `bad_tape_magic`, `bad_tape_checksum`, `broken_chain_hash`, `seq_gap_tampered`, `clock_regression`, `bad_payload_len`, and `divergent_expected_state` (`.bin` + `.json`) each fail closed with their exact registered diagnostic code.
- **Friction Log Handoff to Block 7b (`docs/veriobjc-lowlatency-frictions.md`):**
  - `LG-001` (`open` → Candidate `7c.2`): C23 aggregate literal `{0}`/`{}` bypasses `MemberExpr` check on `payload_DoNotAccessDirectly`.
  - `LG-002` (`open` → Candidate `7c.1`): C function-pointer callbacks (`vrunloop_poll_fn`) do not carry `@nolatency`/`@cold` effects in their type.
  - Candidate `7e.6` (`<vstd/expr.h>`): `0` friction entries in `7a` (remains no-build unless `7b.1` records need).
- **CTest Gate Summary:** `7/7` CTest suites passing (`unit_rt_tests`, `plugin_tests`, `examples_smoke_tests`, `ban_corpus_tests`, `vstd_cohesion_tests`, `e2e_sealed_polymorphism_tests`, `veriobjc_cc_sdk_tests`).


---

## 6. Task 7a.7 Addendum (2026-11-30) — Hardware Tick Probe & Literal-100% Nine-Header Closeout

*(Append-only supersession per [`plan.md`](../plan.md) Task `7a.7`: sections 1–5 above are preserved verbatim as the initial `7a.1`–`7a.5` closeout record.)*

- **Sanctioned Single-File Rule 10 Exception:** Added [`tests/unit_rt/TestSys0HwTickProbe.cpp`](../tests/unit_rt/TestSys0HwTickProbe.cpp) inside `unit_rt_tests` (following the Task `4.1` `TestBenchHarness.cpp` host-consumer precedent) with an explicit file-scoped Rule 10 exception solely to execute `sys0_read_ticks()` (`<sys0/time.h>` lines `70–73`) twice and assert non-decreasing order via `vticks_ge(t1, t0)` / `!vticks_lt(t1, t0)` (zero cycle-count, latency, or drift claims per Rule 6). All deterministic `7a` unit suites (`TestSys0Time.cpp`, `TestSys0Caps.cpp`, `TestVstdTimer.cpp`, `TestVstdRunloop.cpp`, `TestVstdJournal.cpp`) remain 100% virtual-clock-only, and `TestSys0Time.cpp` additionally exercises the `{ .numer = 1, .denom = 1, .frequency_hz = 0 }` guard branch in `sys0_ns_to_ticks`.
- **Zero `compiler/` Edits & No New CTest Suite:** `git diff -- compiler/` remains empty (`0` files touched); `7/7` CTest suites pass cleanly.
- **Updated Nine-Header `llvm-cov-23` Summary (Superseding Section 2 `sys0/time.h` & `TOTAL` Rows):**

| Header | Task | Regions | Functions | Branches | Notes |
| :--- | :---: | :---: | :---: | :---: | :--- |
| [`sys0/include/sys0/time.h`](../sys0/include/sys0/time.h) | `7a.1` + `7a.7` | `79/79` (**100.00%**) | `12/12` (**100.00%**) | `56/56` (**100.00%**) | `sys0_read_ticks()` exercised in `TestSys0HwTickProbe.cpp` + `sys0_ns_to_ticks` `frequency_hz == 0` branch covered in `TestSys0Time.cpp` |
| **NEW TOTAL (All 9 Headers)** | **`7a.1`–`7a.5`, `7a.7`** | **`1172/1172` (100.00%)** | **`135/135` (100.00%)** | **`694/694` (100.00%)** | **Literal 100.00% region, function, and branch coverage across all 9 headers** |

---

## 7. Task 7f.2 Addendum (2026-12-07) — Correction on Freestanding `memcpy` / `memset` & `libveriobjc_rt.a` ABI `v2`

*(Append-only correction per [`execution_guide-fixed-before-p8.md`](../execution_guide-fixed-before-p8.md) Task `7f.2`: sections 1–6 above remain untouched.)*

- **Correction to Section 3 `nm -u` Notes (`timer_wheel_deadlines.m` & `journal_ring_replay.m`):** Section 3 parenthetically labeled `U memset` and `U memcpy` as *"compiler zero-init / block-copy intrinsics"*. More accurately, under ISO C / GCC & Clang `-ffreestanding` rules, the compiler may synthesize **external symbol calls** to `memcpy`, `memset`, `memmove`, and `memcmp` for struct assignment and aggregate zeroing, and a `-nostdlib` bare-metal link fails with undefined references unless the freestanding runtime archive defines those four symbols.
- **Resolution in Task `7f.2` (`ABI_VERSION: 2`):** Implemented `-fno-builtin` `memcpy` (undefined on overlap), `memset`, `memmove` (overlap-safe), and `memcmp` in [`rt/src/veriobjc_mem.c`](../rt/src/veriobjc_mem.c) (`100.00%` `llvm-cov-23` region/function/branch coverage in [`TestRtFreestandingMem.cpp`](../tests/unit_rt/TestRtFreestandingMem.cpp); `0` `%xmm` SSE ops and `0` self-calls verified via `llvm-objdump-23 -d`), added the four symbols to [`rt/abi/libveriobjc_rt_v1.symbols`](../rt/abi/libveriobjc_rt_v1.symbols), and bumped `veriobjc_rt_abi_version` from `1` $\rightarrow$ `2` in [`rt/src/veriobjc_runtime.c`](../rt/src/veriobjc_runtime.c) (the first live exercise of the Task `7d.4` freeze protocol).
