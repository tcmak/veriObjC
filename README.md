# ⚡ VeriObjC — Verifiable Objective-C

**A hardened, formally verifiable dialect of Objective-C for systems that cannot blink: bare metal, kernels, FPGAs, and ultra-low-latency engines.**

> **Status: Proof of Concept.** VeriObjC is an active research project, not a production language. Zero production hours.

---

## 📌 The Problem

Objective-C is a strict superset of C with an elegant object model — and it has been chained to a dynamic runtime (`libobjc`) for forty years. That runtime brings heap allocation, refcount churn, reflection, and non-deterministic dispatch: fine for desktops, disqualifying for bare metal, kernels, and latency-critical paths.

The usual escape is to drop to C and lose the object model, or to move to C++/Rust and lose the syntax and conventions you already have. VeriObjC takes a third path:

**Keep the Objective-C you know. Delete the runtime. Prove the rest.**

---

## 🎯 The Thesis

VeriObjC is a *closed-world* language: the compiler sees the entire program, so it can resolve at compile time what `libobjc` resolves at runtime — and prove properties that open-world languages cannot.

| Requirement | Standard Objective-C | VeriObjC | Runtime overhead |
| :--- | :--- | :--- | :--- |
| Method dispatch | Dynamic `objc_msgSend` search | Compile-time sealed jump matrix | **Zero** |
| Memory tracking | ARC refcount traffic | Compile-time linear ownership graph | **Zero** |
| Heap discipline | General `malloc`/`free` | Compiler-assigned data stacks + `vpool` | **Zero** (scope exit = one store) |
| Reference stability | Array realloc invalidates pointers | Grow-only stacks: references never move | **Zero** |
| Error handling | Exceptions / `NSError **` | `Result` + multi-frame `return err from f` | **Minimal** (no unwinder) |
| Closures | Heap-allocated `^` blocks | Non-escaping function blocks | **Zero** |
| Serialization | Frameworks + pointer fixups | Self-relative links; verified `from_bytes` | **Zero** (data layout *is* the format) |
| Correctness | Empirical testing | Z3 `QF_BV` SMT proofs on bounded `@pre`/`@post` paths | **Zero** (compile time) |

The catch: VeriObjC **cannot host runtime-loaded plugins, reflection, or an open class world** — the closed world *is* the product. If you need dynamism, VeriObjC is the wrong tool, by design.

---

## 🛠️ How It Works

```
[ VeriObjC source ] ──> [ veriobjc-cc (Clang 23 + Plugin) ] ──> [ Z3 QF_BV proof ] ──> [ Freestanding binary ]
                            (AST bans, CFG ownership,              (bounded-path           (zero libobjc, linked
                             IR static dispatch, reports)           @pre/@post contracts)    with libveriobjc_rt.a)
```

1. **Subtraction first.** A Clang AST plugin (`libVeriObjCPlugin.so`) rejects every runtime-dependent feature at compile time, with a named diagnostic for each ban.
2. **Then lowering.** An LLVM IR pass rewrites message sends on `@sealed`/`@final` hierarchies into direct calls and tag-switched dispatch tables — zero `objc_msgSend`, zero `-lobjc`.
3. **Then proof.** Bounded-path `@pre`/`@post` contract verification via Z3 (`--smt-verify` / `--smt-report`) over exact C bit-widths *before* the binary runs, emitting concrete counterexample witnesses on violation and failing closed on timeout.
4. **Then a micro-runtime.** A freestanding `libobjc` replacement (`libveriobjc_rt.a` + inline headers) in auditable C: no locks, no string tables, no `libobjc` dependency, no libc.

**Toolchain decision record** (why four languages): the Clang plugin API forces C++; the micro-runtime and `vstd` are C (freestanding, dogfooding the language's own memory rules); the package manager `vpm` is Go (bootstrap-independent); type-rule prototyping is OCaml/Haskell (throwaway).

---

## 🚀 Quickstart (Build, Install & Prove)

Bootstrap the reference Linux toolchain (Clang/LLVM 23, Z3 ≥ 4.8.12, CppUTest), run the 16 CTest suites, and install the relocatable `veriobjc-cc` SDK:

```bash
# 1. Bootstrap prerequisites (Ubuntu/Debian)
bash scripts/install.sh

# 2. Configure, build, and verify all 16 test suites
CC=clang-23 CXX=clang++-23 cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
ctest --test-dir build --output-on-failure

# 3. Install the self-contained SDK (veriobjc-cc, plugin, runtime archive, headers)
cmake --install build --prefix ~/.local
```

With `~/.local/bin` on `PATH`, `veriobjc-cc` compiles VeriObjC sources directly without manual `-Xclang` plugin flags or `-lobjc`:

```bash
# Compile & run a zero-heap, zero-objc_msgSend @sealed hierarchy
veriobjc-cc -O2 -Werror examples/sealed_mixed_scope.m -o /tmp/sealed_demo
/tmp/sealed_demo

# Discharge @pre/@post bit-vector contracts at compile time via Z3 QF_BV
veriobjc-cc --smt-verify --smt-report -fsyntax-only examples/vcontracts_bounds_proof.m

# Interoperate with freestanding C99 single-header libraries via -isystem + @cold staging
veriobjc-cc -O2 -Werror -isystem tests/plugin/isystem_ext \
  examples/isystem_c99_frame_stage.m -o /tmp/c99_interop_demo
```

---

## 💡 A Taste of the Language

A market-data parser (idealized conceptual sketch showing `@scoped` and `return err from`; see [`examples/`](examples/) for runnable sources). Scratch lives on a grow-only data stack — the reference captured by the first `push` stays valid a million pushes later, and the whole buffer is freed with **one store** at scope exit. Errors return across multiple frames with `return err from parse`, statically checked, no unwinder:

```objc
veriObjC(sealed)
@interface MarketDataParser : VeriObject
- (uint32_t)parseInto:(vpool<InstrumentRef> *)out
                 from:(vstring_view)wire veriObjC(nolatency);   // zero-copy view of DMA buffer
@end

@implementation MarketDataParser
- (uint32_t)parseInto:(vpool<InstrumentRef> *)out from:(vstring_view)wire veriObjC(nolatency) {
    @scoped {                                        // in code: VERIOBJC_SCOPED_STACK(&stack)
        auto fields = vstack_array<Field>::over(DMA_Hardware_Pool);
        for (auto &f : fields) {                     // lowered to a flat pointer loop
            if (!frame_ok(f)) {
                return err("bad frame") from parse;  // in code: veriobjc_return_err_from(...)
            }
            [out push:f];                           // built-in-place: no temporaries
        }
        return out->count;
    }
}
@end
```

> **Notation Legend (`@cold` in prose vs. `veriObjC(...)` in code):** Prose and tables use `@`-prefixed shorthand (`@cold`, `@nolatency`, `@pure`, `@io`, `@steady`, `@sealed`, `@final`, `@flat`, `@pre`/`@post`) for conceptual properties. In compilable C/Objective-C source, **every** annotation uses **`veriObjC(...)`** (`veriObjC(cold, effect_io)`, `veriObjC(sealed, final)`, `veriObjC(pure, pre("..."), post("..."))`, `veriObjC(fn_effect(nolatency))`, `veriObjC(steady_begin);` / `veriObjC(steady_end);`), paired with header-safe declaration keywords (`vconstexpr`, `vtrait`, which enforce `static inline`) and `VERIOBJC_SCOPED_STACK` (`VOBJC-META-013`). On Objective-C methods (`@interface` and `@implementation`), always place `veriObjC(...)` in **trailing** position; prefix placement before `-`/`+` fails loud.

Full runnable examples in [`examples/`](examples/) include `@sealed` mixed-size scope dispatch (`sealed_mixed_scope.m`), canonical `veriObjC(...)` annotations (`canonical_veriobjc_annotations.m`), Z3 bounds proofs (`vcontracts_bounds_proof.m`), `@cold` static file staging (`host_staged_file_loader.m`), `-isystem` freestanding C99 interop (`isystem_c99_frame_stage.m`), fixed-point audio processing, and matmul-free ternary inference (`veriObjC(hw_kernel)` — [`Experimental` tier](docs/stability.md) compile-time AST/call-graph zero-DSP contract check; emits freestanding C/ObjC machine code rather than Verilog/RTL, consuming external MMIO/CSR headers via `veriobjc-cc -isystem`).

---

## 🚫 What Gets Banned (and How You Know)

VeriObjC's design lives in its *impossible list*: 74 registered checks (`docs/spec/dialect-v0/checks.json`) rejected at compile time, each with a named diagnostic and dedicated negative + stock-ObjC rejection tests — **a ban that isn't tested isn't a ban**.

| Category | Count | Highlights |
| :--- | :--- | :--- |
| Dynamic & nominal dispatch | 19 | `id`, `NSObject`, categories, KVC/KVO, swizzling, nil messaging, GCD/`pthread_create` spawns, `@try`/`@catch`, unsealed inheritance, raw casts to `@sealed`/`@final`, un-restated/widened override effect contracts (`VOBJC-DYN-019`) |
| Memory & ownership | 34 | Escaping data-stack refs (incl. recursive helper SCCs, `self->ivar` & `@sealed` method sinks, and indirect function-pointer calls `VOBJC-MEM-034`), use-after-move (incl. struct/field and `arr[i]` slot aliases), `clang::CFG` `vresult` guard-clause dominance, `vblocklist` capacity/rewind-invalidation/LIFO marks, unpadded `@partitioned` cache-line sharing, FFI stack-ref export, non-flat channel payloads, heap/blocking in `@nolatency`, closed-world `@sealed` message-send effect violations (`VOBJC-MEM-031`), forged opaque-capability aggregate initializers (`VOBJC-MEM-032`), `veriObjC(steady_begin)`/`veriObjC(steady_end)` phase-barrier & mutable-global leaks (`VOBJC-MEM-033`) |
| Metaprogramming & attributes | 17 | Unconstrained generics, SFINAE-style probing, un-fueled or bodyless `vconstexpr` (`VOBJC-META-016`), non-exhaustive `vmatch`, Z3 `QF_BV` contract counterexamples, unknown `annotate("veriobjc_*")` spellings, non-canonical raw `objc_*` / private `_VERIOBJC_*` spellings & spoofed kit macros (`VOBJC-META-013`), unqualified indirect calls in `@nolatency`/`@pure` (`VOBJC-META-014`), split-polarity `fn_effect` conversion subtyping (`VOBJC-META-015`), out-of-header `@sealed` subclasses (`VOBJC-META-017`) |
| Hardware streams & 0-DSP | 4 | Width-mismatched `zip`, `ContextCap` overflow, direct/transitive runtime multiply/divide or opaque indirect/`extern` calls in `veriObjC(hw_kernel)` |

The **Valid-ObjC Rejection Corpus** (`examples/banned/`) is dual-direction gated in CI: every file must compile `-Werror` clean under stock Clang *and* be rejected by the plugin with the exact named diagnostic. A file that isn't valid Objective-C proves nothing.

---

## 🧪 Verification & Measurement Discipline

- **Bounded-path proofs, honestly stated.** `@pre`/`@post` contracts on bounded pure/FFI functions are discharged at compile time by Z3 (`>= 4.8.12`) over exact C two's-complement bit-vectors (`QF_BV`) via `--smt-verify` and `--smt-report` (`Z3_UNSAT_PROVEN`, `Z3_SAT_COUNTEREXAMPLE` with concrete witness values, or fail-closed `Z3_UNKNOWN_TIMEOUT`). We target bounded-path verification — *not* mathematical totality (undecidable) and *not* Rust's whole-language soundness (a different, per-function, open-world guarantee).
- **Effects are typed.** `@alloc`/`@io`/`@blocking`/`@fence`/`@shared-retain` and `@cold` init quarantines are part of every signature; an effectful or `@cold` call inside a `@nolatency` path is a compile error.
- **Reports are CI artifacts.** `--effects-report`, `--branch-report`, `--opaque-report`, and `--mono-report` are audited per build: steady paths are gated at zero unanalyzed constructs (`Opaque: 0 (fully-analyzed)`), and a hot loop that *gains* an effect or an unproven branch fails review even when all tests pass.
- **No number, no claim.** Latency budgets are versioned artifacts; benchmarks publish losses alongside wins, matching the measurement discipline common among HFT firms.

---

## 📊 Project Status

| Area | State |
| :--- | :--- |
| **Phases 0–2** (toolchain, micro-runtime, Clang plugin + LLVM IR pass: bans, `clang::CFG` move/escape dataflow, transitive zero-DSP call-graph check, standalone `@sealed` tag-switched polymorphism without `-lobjc`, `vgeneric`, `vconstexpr`, `vregex`, `veriStream` AST elaboration, ban corpus) | ✅ Implemented — 100% region/function/branch coverage on `rt/`, audited via `llvm-cov`, `nm`, and `llvm-objdump` |
| **Phase 3** (`vstd/`, `sys0/`, `hw/`, `<vstd/contracts.h>`, `<vstd/simd.h>`, `<vstd/io.h>`, header-closure & minimal-binary cohesion gate) | ✅ Implemented — verified by `unit_rt_tests`, `plugin_tests`, `ban_corpus_tests`, and `vstd_cohesion_tests` |
| **Phase 4** (cycle benchmark harness, survivor report diff engine, latency budget gate, Z3 `QF_BV` SMT contract verification) | ✅ Implemented — bench harness, survivor diff, latency gate, and real `z3 -smt2 -in` `QF_BV` contract discharge (`--smt-verify`, `--smt-report`, `--smt-timeout-ms`, `--z3-path`) pass unit and plugin tests (`TestSmtContractBridge.cpp`, `test_valid_smt_z3_proof.m`, `test_banned_smt_z3_counterexample.m`) |
| **Phase 5** (examples smoke suite, end-to-end freestanding `@sealed` polymorphism & mixed-size `vspan` scope composition without `-lobjc`, `VOBJ` snapshot persistence, pure-CPU ternary fallback, transitive ternary zero-multiplication check) | ✅ Implemented — Tasks 5.1–5.3, Task 5.5 mixed-size `@sealed` upcast dispatch + single-store scope reset + escape policing (`e2e_sealed_polymorphism_tests`, `examples/sealed_mixed_scope.m`), `VOBJ` v1 golden corpus (`fixtures/vobj_v1/`), and pure-CPU round-half-up ternary fallback (`<vstd/ternary.h>`) pass *(Task 5.4 RTL synthesis/co-sim is out of scope for standalone `veriObjC`)* |
| **Phase 6** (`veriobjc-cc` SDK driver, `vosh` scripting runner & `vpm` package manager) | ✅ / ⏸️ **Block 6.0 complete (`6.0.1`–`6.0.10`)**: `cmake --install` relocatable SDK & `veriobjc-cc` driver (`veriobjc_cc_sdk_tests`), `.objc_*` COMDAT guard, `libveriobjc_rt.a` archive hygiene, unknown `annotate(...)` rejection, `@cold` static staging file loader (`<veriobjc_host_io.h>`), `-isystem` C99 interop, deterministic `check_vstd_cohesion.sh` gate, transitive helper-sink & field-alias CFG checks, fail-closed `veriObjC(hw_kernel)` 0-DSP call graph, and `@sealed`/`@final` raw-cast ban; *`6.0` (`vosh`) and `6.1` (`vpm`) deferred* |
| **Phase 7a** (Low-Latency Library Kit) | ✅ **Block 7a complete (`7a.1`–`7a.5`, `7a.7`; `7a.6` deferred with `vpm`)**: boot calibration & typed clock domains (`<sys0/time.h>` + literal-100% hardware tick probe), opaque boot capability types (`vcore_set`, `varena_cap`, `vmap_cap` in `<sys0/mem.h>` / `<sys0/mmu.h>` with `SYS0_CAP_BOOT_SEAL`, `@cold @io` reservation, freestanding `veriobjc_stack` fallback, `LG-001`), constant-bounds hierarchical timing wheel & deadlines (`<vstd/timer.h>`, `vticks`/`vns` hoisted to `rt/`, `vtimer_spin_until`), step-based runloop & bounded pollables (`<vstd/runloop.h>`, `LG-002`), and content-addressed ring traffic journal + bit-exact `VOBJ v1` replay (`<vstd/journal.h>`, `<host/journal_replay.h>`, `fixtures/journal_v1/`); literal `100.00%` region/function/branch coverage across all 9 headers audited in [`docs/phase-7a-review-audit.md`](docs/phase-7a-review-audit.md) |
| **Phase 7d / 7c / 7f** (Dialect Spec, Stability, Hardening & Pre-Phase-8 Gates) | ✅ **Blocks 7d (`7d.1`–`7d.6`), 7c (`7c.1`–`7c.2`), & 7f (`7f.1`–`7f.9`) + `9.1.1`–`9.1.3` & `9.3.3` complete (`16/16` CTest suites)**: `VeriObjC Dialect Specification v0` ([`docs/spec/dialect-v0/`](docs/spec/dialect-v0/) with `74` machine-readable descriptors in `checks.json` + generated `generated-checks-table.md`), unified `veriObjC(...)` canonical annotation surface with kit-header macro-definition provenance (`VOBJC-META-013`, `LG-009`/`LG-018`), effect-carrying function-pointer types (`VOBJC-META-014`/`015`, `LG-002`/`LG-003`), `@steady` phase barrier & static opaque-capability seal (`VOBJC-MEM-032`/`033`, `LG-001`/`LG-004`/`LG-019`), indirect-call & recursive/ivar/arena stack-escape & `clang::CFG` `vresult` dominance closure (`VOBJC-MEM-034`, `LG-005`/`LG-011`/`LG-012`), `--opaque-report` steady-path debt gate, header-closed multi-TU `@sealed`/`@final` lowering (`VOBJC-META-017`, `LG-016`), `-O2` hot-loop instruction budget gate (`hotloop_insn_budget_tests`), valid-mutant (`9.1.1`), metamorphic differential (`9.1.2`), plugin totality fuzzing (`9.1.3`, `plugin_totality_fuzz_tests`), & ThreadSanitizer (`9.3.3`, `tsan_concurrency_tests`) CI gates, automated diagnostic/orphan compliance gate (`diag_registry_tests`), `libveriobjc_rt.a` frozen ABI `v2` symbol gate (`rt_symbols_tests`), per-symbol + `dialect_surface` stability matrix (`stability_tiers_tests`), and bare-metal `-ffreestanding -nostdlibinc -mno-sse -nostdlib` ELF CI gate (`bare_metal_freestanding_tests`) |
| **Phase 7e** (Computational-Finance Low-Latency Additions) | ✅ **Block 7e complete (`7e.1`–`7e.5` `Stable`; `7e.6` skipped per `LG-008`)**: pointer-stable growable blocklist (`<vstd/blocklist.h>` + static capacity, across-rewind pointer/`vspan` invalidation, and LIFO mark order checks `VOBJC-MEM-027`..`029`), 64B cache-line false-sharing discipline (`<vstd/pad.h>`, `veriObjC(partitioned)` / `veriobjc_partitioned` check `VOBJC-MEM-030`, [`fixtures/bench_7e2_false_sharing.txt`](fixtures/bench_7e2_false_sharing.txt)), $O(\text{events since mark})$ checkpointed journal replay (`vjournal_mark_checkpoint`, `rt_journal_replay_from_checkpoint_vobj`, [`fixtures/journal_v1/checkpoint/`](fixtures/journal_v1/checkpoint/)), bidirectional SPSC cold-side batch executor (`<vstd/batch.h>`, `<host/batch_worker.h>`), and lock-free partitioned parallel determinism (`<vstd/partition.h>`) |
| **Phase 7b** (HFT Feed-Handler Reference Demonstration — `v1` / `v1.5` Baseline) | ✅ **Waves B1, B2 & `7f.8`/`7f.9` complete (`7b.1`–`7b.4`; `7b.5` `v2` re-baseline scheduled post-Phase-8)**: multi-TU byte-framed `1,200`-message object-style flagship ([`examples/lowlatency/pipeline_oo.m`](examples/lowlatency/pipeline_oo.m) + 10 `classes/Hft*.m` TUs, [`fixtures/journal_v1/accept/hft_pipeline_oo_v15.json`](fixtures/journal_v1/accept/hft_pipeline_oo_v15.json)), frozen C-callback-surface canary ([`examples/lowlatency/pipeline.m`](examples/lowlatency/pipeline.m)), 8 belief/bench programs, friction log `LG-001`..`LG-019` ([`docs/veriobjc-lowlatency-frictions.md`](docs/veriobjc-lowlatency-frictions.md)), gate evidence ([`docs/phase-7b-gate-evidence.md`](docs/phase-7b-gate-evidence.md), `10,000`-sample [`fixtures/bench_7b3_lowlatency_v1_vm_provisional.txt`](fixtures/bench_7b3_lowlatency_v1_vm_provisional.txt) via [`scripts/record_bench_v1.sh`](scripts/record_bench_v1.sh), [`fixtures/hotloop_insn_budget_v1.json`](fixtures/hotloop_insn_budget_v1.json)), and frozen `v1-vs-v1` comparison ([`docs/phase-7f4-object-vs-callback-comparison.md`](docs/phase-7f4-object-vs-callback-comparison.md)); ready for Phase `8` (`8.0.1`) |
| **Toolchain** | Clang / LLVM 23.1.5, Z3 ≥ 4.8.12 (compile-time host verifier), CppUTest, CMake |
| **Production usage** | None. This is a research bet that the *impossible list* is worth the closed world. |

---

## 📚 Documentation

| Document | Contents |
| :--- | :--- |
| [`docs/veriobjc-specification.md`](docs/veriobjc-specification.md) | Architectural specification: pipeline, memory model, syntax inventions |
| [`docs/spec/dialect-v0/README.md`](docs/spec/dialect-v0/README.md) | Normative Dialect Specification v0 + generated [`generated-checks-table.md`](docs/spec/dialect-v0/generated-checks-table.md) (`67` CI-enforced check descriptors) |
| [`docs/stability.md`](docs/stability.md) | Stability Matrix & Release Governance Policy (`Frozen / Stable / Experimental / Provisional`) + per-symbol [`docs/spec/stability.json`](docs/spec/stability.json) |
| [`docs/writing-for-bare-metal.md`](docs/writing-for-bare-metal.md) | User guide for freestanding & kernel targets (`-ffreestanding -nostdlibinc -mno-sse -nostdlib`, `sys0/`, `@cold` capabilities, zero-`libc`/`libobjc` linking) |
| [`docs/veriobjc-poc-execution-plan.md`](docs/veriobjc-poc-execution-plan.md) | PoC execution plan, language decision record, acceptance criteria |
| [`docs/veriobjc-ban-list.md`](docs/veriobjc-ban-list.md) | Ban Registry (54 bans, diagnostics, tests) + rejection corpus rules |
| [`docs/veriobjc-foundational-library.md`](docs/veriobjc-foundational-library.md) | `vstd` design: strings, stacks, variants, channels, atomics, FFI matrix |
| [`docs/veriobjc-advanced-substrate.md`](docs/veriobjc-advanced-substrate.md) | vmeta metaprogramming, vregex, experimental `veriStream` / `objc_hw_kernel` compile-time streaming & zero-DSP contracts (no RTL emission) |
| [`docs/veriobjc-type-system-and-metaprogramming-vmeta.md`](docs/veriobjc-type-system-and-metaprogramming-vmeta.md) | Nominal local type inference (`auto`), constrained `vgeneric`, `vconstexpr`, `vregex` |
| [`docs/veriobjc-master-library-mapping-matrix.md`](docs/veriobjc-master-library-mapping-matrix.md) | Master library mapping matrix across standard, low-level, and hardware tiers |
| [`docs/veriobjc-examples.md`](docs/veriobjc-examples.md) | Architectural design walkthroughs and domain examples |
| [`docs/veriobjc-proof-of-concept.md`](docs/veriobjc-proof-of-concept.md) | Proof-of-concept design and baseline verification targets |
| [`docs/veriobjc-language-comparison.md`](docs/veriobjc-language-comparison.md) | Honest dimension-by-dimension comparison vs ObjC/C++/Rust/Zig/Go |
| [`docs/veriobjc-vgeneric-frictions.md`](docs/veriobjc-vgeneric-frictions.md) | Constrained `vgeneric` dogfooding friction log (`VG-001`–`VG-006`) |
| [`docs/veriobjc-lowlatency-frictions.md`](docs/veriobjc-lowlatency-frictions.md) | Phase 7 low-latency library kit & object-style friction log (`LG-001`–`LG-018`, feeding Blocks 7c & 7f) |
| [`docs/phase-3-review-audit.md`](docs/phase-3-review-audit.md) | Phase 3 `vstd` wave-boundary Audit Trifecta record |
| [`docs/phase-7a-review-audit.md`](docs/phase-7a-review-audit.md) | Block 7a (`7a.1`–`7a.5`) wave-boundary Audit Trifecta, `--effects-report`, & replay corpus record |
| [`execution_guide-fixed-before-p8.md`](execution_guide-fixed-before-p8.md) | Active Block `7f` post-review hardening execution guide gating Phase 8 (`old_execution_guides/` archives completed Phase 3, Block `7a`/`7b`/`7d`/`7e`, `7f.4` OO refactoring, and Block `7c` guides) |
| [`plan.md`](plan.md) | Master TDD execution checklist (this repo's living build log) |

---

## 🙏 Influences

- **[Goose](https://aardappel.github.io/goose/)** — the reference language for the stack-first memory model, built-in-place construction, flat-value channels, `return err from`, self-relative links, and function blocks. VeriObjC adopts these mechanisms and adapts them to the Objective-C object model.
- **Rust** — ownership discipline and `Result`-style errors (VeriObjC demands a closed world in exchange for stronger bounded-path claims).
- **Zig** — explicit allocators, "no hidden control flow", fueled compile-time evaluation.
- **C++** — layout control, contracts (P2900), `constexpr` instinct (without templates-as-TMP).

## 🔗 See Also

- [`INSTALL.md`](INSTALL.md) — toolchain bootstrap on a fresh machine
- [`BUILDING.md`](BUILDING.md) — toolchain setup (Clang 23, CppUTest, CMake) and `veriobjc-cc` CLI guide
- [`CONTRIBUTING.md`](CONTRIBUTING.md) — TDD workflow: no task merges without its red test first
- [`examples/README.md`](examples/README.md) — guide to positive examples and the Valid-ObjC Rejection Corpus
- [`docs/coming-to-veriobjc-a-guide-by-programming-background.md`](docs/coming-to-veriobjc-a-guide-by-programming-background.md) — "Coming to VeriObjC" from ObjC, C++, Rust, or Go
