# 📚 VeriObjC Examples & Rejection Corpus Guide

This directory contains two complementary sets of programs:

1. **Positive Showcase Examples (`examples/*.m`, `examples/*.c`)** — Freestanding, zero-allocation, closed-world VeriObjC and micro-runtime examples demonstrating how high-level Objective-C ergonomics compile down to deterministic C/machine code with **0 `objc_msgSend` calls**, **0 `_NSConcreteStackBlock` closures**, **0 DWARF unwinding tables**, and **0 `libc`/OS heap dependencies**.
2. **Valid-ObjC Rejection Corpus (`examples/banned/valid_objc_*.m`)** — Idiomatic stock Objective-C files that compile cleanly (`-Werror`) under plain Clang 23, but are **statically rejected** by the VeriObjC compiler plugin (`libVeriObjCPlugin.so`) with a specific diagnostic.

> **Canonical Annotation & Method-Placement Rule (`Task 7f.3` / `VOBJC-META-013`):**
> - Prose descriptions use `@`-prefixed conceptual names (`@cold`, `@nolatency`, `@pure`, `@sealed`, `@final`, `@flat`, `@pre`/`@post`), whereas all compilable source code uses the single canonical **`veriObjC(...)`** macro (`veriObjC(cold, effect_io, effect_blocking)`, `veriObjC(sealed, final)`, `veriObjC(export, pure, pre("..."), post("..."))`, `veriObjC(fn_effect(nolatency))`), alongside declaration keywords `vconstexpr` and `vtrait` (which enforce header-safe `static inline` linkage). Private `_VERIOBJC_*` macros and raw `__attribute__((objc_*))` / `annotate("objc_*")` spellings are rejected outside `rt/include/veriobjc_runtime.h`.
> - **Objective-C methods (`@interface` and `@implementation`):** Always place `veriObjC(...)` in **trailing** position (`- (uint32_t)transformTick:(uint32_t)px veriObjC(nolatency);`); prefix placement before `-`/`+` fails loud at compile time.

> **House Idiom: Structs vs. Classes (`Task 7f.4` — [`docs/phase-7f4-object-vs-callback-comparison.md`](../docs/phase-7f4-object-vs-callback-comparison.md)):**
> - **The Struct-or-Class Test:** A struct becomes a class (`@sealed` / `@final` with `@private` ivars) when **any** of the following holds:
>   1. It has an init function **plus two or more functions** that must keep its fields mutually consistent (`HftOrderBook`, `HftLedger`, `HftAuditChannel`, `HftFeedPipeline`, `HftReplayer`, `AuditLogBatchCoordinator`, `SteadyCapConsumer`, `LatencyProbe`);
>   2. It would otherwise be passed through a type-erased **`void *ctx`** callback (`VClock` / `VVirtualClock` / `PollStepClock`, `HftPollable`, `EnginePollable`); or
>   3. **Several callbacks or closed-world variants** would share or specialize it (`HftPollable` $\rightarrow$ `HftQuoteTimerPollable`, `HftMarketDataRxPollable`, `HftBatchAckPollable`; `TickDynamicsModel` / `PayoffProduct`).
>   Otherwise it is **data and stays a struct** — and conversely, **no hollow classes**: every class in `examples/` either protects at least one `@private` ivar or participates in a `@sealed` hierarchy (stateless checks stay plain functions, as in `fix_protocol_dfa_router.m`).
> - **Use `veriObjC(flat)` structs for data with a fixed layout:** wire frames, DMA/SPSC ring messages, journal records, SIMD/hardware stream lanes, `VOBJ v1` snapshots, and contiguous container elements (`hft_book_order` inside `vblocklist`) — paying **`0` bytes** of object header and **`0` pointer hops** per element.
> - **Use `veriObjC(sealed)` / `veriObjC(sealed, final)` classes (`@private` ivars, trailing `veriObjC(...)` methods) for stateful invariants or closed-world variants of behaviour:** `@final` methods lower to direct/inlined calls and `@sealed` sends lower to 16-bit `type_tag` switches (`8B` header once per boot-allocated object, `0` `objc_msgSend`, full `VOBJC-MEM-031` / `VOBJC-DYN-019` effect checking without `void *ctx` callback erasure).
> - **Three-way method error protocol (`B8`):** Steady/domain **mutations return `vresult`** (with named domain error codes and zero sentinel integers, propagating inner pollable errors intact through runloop/pipeline steps); pure/state **queries return values** directly; **output-parameter writers** (and `@cold` setup/restore initializers) **return `bool`** (never `void` with silent null-pointer returns).
> - **Boot allocation & per-class file layout (`LG-011`, `LG-016`):** Allocate long-lived `@sealed`/`@final` objects on the capability-bound boot arena in the owning `@cold` frame via a caller-frame `@cold` factory (`hft_oo_create_pipeline`, see `LG-011`). Keep `.h` headers strictly `@interface`-only (`hft_oo_types.h` + one `<Class>.h` per class) and place each `@implementation` in its own per-class `.m` file (`classes/<Class>.m`), `#include`d from one unity `.m` (`classes/hft_oo_unity.m`) until Task `7f.6b` closes `LG-016` (header-closed multi-TU `@sealed`/`@final` lowering).
> - **Complete Classification of All `46` Positive Examples Under the Struct-or-Class Test:**
>   - **Stateful Classes & `@sealed` Hierarchies (`20` examples):** `audio_pipeline.m`, `batch_cold_drain.m`, `canonical_veriobjc_annotations.m`, `capability_boot_to_steady.m`, `clock_domain_calibration.m`, `constrained_generic_vault.m`, `linear_channel_router.m`, `non_escaping_block_pipeline.m`, `runloop_step_pollables.m`, `sealed_mixed_scope.m`, `sealed_pollable_effect_dispatch.m`, `sealed_synth_hierarchy.m`, `simd_range_filter.m`, `ternary_glu_block.m`, `timer_wheel_deadlines.m` (`PollStepClock : VClock` clock object over flat `vtimer_wheel`), `vvector_inplace_batch.m` (`OrderBatchItem : VVectorItem` + `VVector<T>`), `lowlatency/model_product_static_dispatch.m`, `lowlatency/pipeline_batch_drain.m`, `lowlatency/pipeline_checkpoint_replay.m`, and `lowlatency/pipeline_oo.m` *(plus `lowlatency/pipeline.m`, kept as the frozen callback baseline until Tasks `7f.8`/`7f.9`)*.
>   - **Intentional Data-Struct & Plain-Function Examples (`25` examples — leave as structs/functions on purpose):**
>     - *Low-latency data/tape/determinism benchmarks (`5`):* `lowlatency/blocklist_orderbook.m`, `lowlatency/arena_trace_sweep.m`, `lowlatency/false_sharing_bench.m`, `lowlatency/parallel_partitioned_determinism.m`, and `partitioned_parallel_determinism.m`.
>     - *Single-primitive journal, parser, DAG, DFA & staging demos (`9`):* `journal_ring_replay.m`, `journal_checkpoint_replay.m`, `static_dag_soa_pipeline.m`, `multiframe_packet_parser.m`, `fix_protocol_dfa_router.m`, `cfg_branch_move_router.m`, `host_staged_file_loader.m`, `isystem_c99_frame_stage.m`, and `pad_partitioned_counters.m`.
>     - *Single-primitive `vstd` & minimal-binary kit demos (`11`):* `blocklist_mark_rewind.m`, `hello_world.m`, `hello_uart.m`, `vchannel_atomic_telemetry.m`, `vconstexpr_tick_table.m`, `vcontracts_bounds_proof.m`, `vexecution_irq_pipeline.m`, `vflat_and_hash_lookup.m`, `vio_loopback_ring.m`, `vresult_checked_parse.m`, `vsimd_packet_checksum.m`, `vstack_array_growth.m`, `vstring_view_intro.m`, `vstrong_order_types.m`, `vternary_stream_block.m`, and `vvariant_order_events.m` *(plus the `3` freestanding C micro-runtime examples `kernel_dma_batch.c`, `order_book_snapshot.c`, and `sys0_freestanding_floor.c`)*.

---

## 🚀 1. Positive Showcase Examples (`examples/`)

### A. Compiler-Lowered Objective-C Examples (`examples/*.m`)

| Example File | Demonstrated Language Features & Compiler Rules | Key Verification Guarantee |
| :--- | :--- | :--- |
| [`audio_pipeline.m`](./audio_pipeline.m) | **Freestanding `@owned` Root Classes & Scoped Data Stacks:** Allocates `BiquadFilter` on a lexical data stack (`VERIOBJC_SCOPED_STACK`, `veriobjc_alloc_init`) and processes audio samples without `NSObject` or `malloc`. | `nm` confirms `0` calls to `objc_msgSend` (`[filter processSample:]` is rewritten to `__veriobjc_direct_BiquadFilter__processSample_`); scope exit resets stack pointer in a single store. |
| [`sealed_synth_hierarchy.m`](./sealed_synth_hierarchy.m) | **Closed-World `@sealed` Hierarchies, Polymorphic Base-Pointer Dispatch & Standalone Linking (Task C2.3):** Demonstrates `veriObjC(sealed)` base classes (`AudioNode`) and protocols (`AudioProcessorProtocol`) with mixed-size `veriObjC(sealed, final)` leaf classes (`SineOscillator`, `SubBassOscillator`) instantiated in a lexical arena via `veriobjc_alloc_sealed` (`<rt/dispatch.h>`). | Compiles, links **without `-lobjc`**, and runs standalone: `@final` sends lower to direct calls, `AudioNode *` sends lower to 16-bit tag-switched `__veriobjc_dispatch_AudioNode__processNextSample_`, and `nm` confirms `0` `objc_msgSend`, `objc_msg_lookup`, `__objc_exec_class`, or `malloc`/`free` symbols. |
| [`linear_channel_router.m`](./linear_channel_router.m) | **Linear Ownership (`move` / `veriObjC(consumed)`), Escape Analysis & Flat Channels (`veriObjC(flat)`):** Allocates a packet in a generational pool, transfers ownership linearly via `veriobjc_move` into a consuming method, and transmits a pointer-free `TelemetryEnvelope` over a lock-free SPSC channel (`veriobjc_channel_send`). | Enforces compile-time use-after-move/double-free prevention, lexical stack root escape safety, and recursive flat-struct verification (`veriObjC(flat)`). |
| [`simd_range_filter.m`](./simd_range_filter.m) | **Zero-Overhead Range-Based For Loops (`for (T x in container)`):** Iterates over a fixed-capacity `SimdSampleBlock` (`int32_t lanes[16]`) using Objective-C fast-enumeration syntax. | Compiler plugin rewrites `ObjCForCollectionStmt` directly into a raw pointer loop (`__veriobjc_it`, `__veriobjc_end`), eliminating `NSFastEnumeration` and `objc_enumerationMutation` so LLVM auto-vectorizes the loop. |
| [`multiframe_packet_parser.m`](./multiframe_packet_parser.m) | **Zero-Table Multi-Frame Error Returns (`return err from f`):** Deep helper functions (`validate_magic_byte`, `parse_header_layer`) abort directly out of an enclosing frame (`parse_network_frame`) via `veriobjc_return_err_from`. | Plugin statically verifies call-graph containment from every raise site to the named target frame; compiles with `0` DWARF `.eh_frame` tables and `0` unwinder calls (`__cxa_throw` / `objc_exception_throw`). |
| [`non_escaping_block_pipeline.m`](./non_escaping_block_pipeline.m) | **Non-Escaping Function Blocks (`^ret(args){...}`):** Passes a capturing Objective-C block closure (`gain` + `bias`) through a sample pipeline and invokes an inline block literal. | Plugin monomorphizes each block into a `static` C function (`__veriobjc_mono_block_*`) with captured variables threaded as explicit value parameters — `0` `_NSConcreteStackBlock` or `_NSConcreteGlobalBlock` symbols emitted. |
| [`constrained_generic_vault.m`](./constrained_generic_vault.m) | **Definition-Site Checked Constrained Generics (`vgeneric`):** Declares `TelemetryVault<T : TelemetryPayload *>` where the type parameter `T` is constrained to a sealed hierarchy (`TelemetryPayload` / `ImuTelemetry`). | Plugin verifies the sealed constraint bound at the `@interface` definition site and devirtualizes all method calls on `T` without type erasure or `id` boxing. |
| [`vconstexpr_tick_table.m`](./vconstexpr_tick_table.m) | **Fueled Compile-Time Evaluation (`vconstexpr`):** Computes recursive tick-scaling factors (`compute_tick_scale`, ` accumulate_schedule_budget`) at compile time under a strict step/depth fuel budget (`MAX_STEPS = 4096`, `MAX_DEPTH = 64`). | Plugin evaluates `vconstexpr` calls in the AST with memoization and folds them directly into `IntegerLiteral` constants before code generation. |
| [`fix_protocol_dfa_router.m`](./fix_protocol_dfa_router.m) | **Compile-Time Regular Expressions (`vregex`) to `.rodata` DFA:** Stateless `@pure @nolatency` functions (`is_valid_instrument_symbol`, `is_valid_fix_header`, `validate_incoming_fix_frame`) matching FIX protocol tags (`"[A-Z]+[0-9]*"` and `"8=FIX(42\|44\|50)"`) using `vregex_match`. | Plugin compiles each regex via Thompson NFA -> Powerset Construction -> Hopcroft Minimization into `static const` transition tables in `.rodata` (`__veriobjc_dfa_trans_*`) walked in branchless $O(1)$ time per byte (`veriobjc_dfa_match`). |
| [`ternary_glu_block.m`](./ternary_glu_block.m) | **Hardware Stream Elaboration (`veriStream`) & Zero-Multiplication Ternary Datapath:** Implements a 512-lane ternary `{−1, 0, +1}` GLU block (`TernaryGLUBlock`) with `vstream_def`, `veriobjc_clog2(512)` latency contract verification (`9` stages), `veriobjc_from_bytes` weight provenance verification, and `veriobjc_ternary_dot_512` CMUX + popcount reduction. | Verified under `veriobjc-check` (`veriObjC(hw_kernel)`) to contain zero direct runtime multiplications and zero dynamic dispatch symbols. |
| [`static_dag_soa_pipeline.m`](./static_dag_soa_pipeline.m) | **Effect System, FFI `@export`, `@reflect`/SoA, `vvariant`/`vmatch`, `vtrait`, Static Task DAGs (`vasync`) & Built-in-Place Construction:** Showcases Section 2.8 capabilities including `@nolatency`/`@pure`/`@cold` effect verification, `@export` header generation, `vsoa_def3` struct-of-arrays, exhaustive `vmatch`, deduplicated monomorphization, compile-time DAG critical-path WCET folding, stack-allocated `vasync`, and `veriobjc_push_inplace`. | Verified under `--effects-report`, `--mono-report`, and `--export-header-stdout` with `0` dynamic dispatch symbols and `0` heap allocations. |
| [`vstring_view_intro.m`](./vstring_view_intro.m) | **Task 3.1 (`<vstd/string.h>`, `<vstd/span.h>`):** Zero-copy `vstring_view`, bounded `vfixed_string_def`, and contiguous DMA slice `vspan_def` (`vspan_from_array`, `vspan_at`). | `clang-23 -I./rt/include -I./vstd/include -c examples/vstring_view_intro.m` — `0` allocations, `0` dynamic symbols. |
| [`vstrong_order_types.m`](./vstrong_order_types.m) | **Task 3.6 (`<vstd/strong.h>`):** Nominal `vstrong_def` newtypes (`TickPrice`, `LotSize`, `SequenceId`) with explicit construction/unwrap and `auto` preservation. | `clang-23 -I./rt/include -I./vstd/include -c examples/vstrong_order_types.m` — `0` implicit conversions. |
| [`vresult_checked_parse.m`](./vresult_checked_parse.m) | **Task 3.7 (`<vstd/result.h>`):** Branch-proven `vresult_def` error unions (`vresult_ok`, `vresult_err`) with static `.is_ok` guard verification before `.value` access. | `clang-23 -I./rt/include -I./vstd/include -c examples/vresult_checked_parse.m` — `0` stack unwinding tables. |
| [`vstack_array_growth.m`](./vstack_array_growth.m) | **Task 3.2 (`<vstd/stack.h>`):** Grow-only `vstack_array_def` over a scoped data stack with stable element pointers and single-store scope reset. | `clang-23 -I./rt/include -I./vstd/include -c examples/vstack_array_growth.m` — single-resizable-per-stack verified. |
| [`vvector_inplace_batch.m`](./vvector_inplace_batch.m) | **Task 3.3, 3.3b & C2.1b (`<vstd/vector.h>`):** AST-checked `VVector_decl` / `VVector(T, N)` C11 macro containers (supporting arbitrary capacities `N` by value without source-text rewriting) alongside constrained `vgeneric` `VVector<T : VVectorItem *>`, direct slot assignment in `vvector_push`, and `vvector_push_inplace` slot construction. | `clang-23 -I./rt/include -I./vstd/include -c examples/vvector_inplace_batch.m` — `0` heap allocations, `0` intermediate copies. |
| [`vflat_and_hash_lookup.m`](./vflat_and_hash_lookup.m) | **Task 3.4 (`<vstd/map.h>`, `<vstd/hash.h>`):** Cache-aligned sorted `vflat_map_def` (binary search) and open-addressing `vhash_flat_def` (power-of-two probing with 75% load ceiling). | `clang-23 -I./rt/include -I./vstd/include -c examples/vflat_and_hash_lookup.m` — `0` pointer chasing, `0` rehash allocations. |
| [`vvariant_order_events.m`](./vvariant_order_events.m) | **Task 3.5 (`<vstd/variant.h>`):** Closed algebraic sum type `vvariant_def` with exhaustive compile-time checked `vmatch` jump-table dispatch. | `clang-23 -I./rt/include -I./vstd/include -c examples/vvariant_order_events.m` — exact tag + max union layout. |
| [`vchannel_atomic_telemetry.m`](./vchannel_atomic_telemetry.m) | **Task 3.8 (`<vstd/channel.h>`, `<vstd/atomic.h>`):** Lock-free SPSC flat-value ring channel (`vspsc_channel_def`) and scoped linear atomic guard (`vatomic_def` / `vatomic_acquire`). | `clang-23 -I./rt/include -I./vstd/include -c examples/vchannel_atomic_telemetry.m` — SPSC single-producer and scoped release verified. |
| [`vternary_stream_block.m`](./vternary_stream_block.m) | **Task 3.9 (`<vstd/stream.h>`, `<vstd/ternary.h>`):** Packed 2-bit ternary weights verified via `vternary_verify_weights_from_bytes`, token shift delay (`vstream_token_shift_def`), GLU mux gate, round-half-up shift RMSNorm, and pre-banked KV arena (`vstream_kv_arena_def`). | `clang-23 -I./rt/include -I./vstd/include -c examples/vternary_stream_block.m` — `0` multipliers, `ContextCap` verified. |
| [`vio_loopback_ring.m`](./vio_loopback_ring.m) | **Task 3.11 (`<vstd/io.h>`):** Non-blocking DMA descriptor ring (`vdma_ring_def`) and in-process loopback roundtrip (`vio_loopback_roundtrip`). | `clang-23 -I./rt/include -I./vstd/include -c examples/vio_loopback_ring.m` — `0` blocking POSIX I/O calls, ring capacity verified. |
| [`vexecution_irq_pipeline.m`](./vexecution_irq_pipeline.m) | **Task 3.12 (`<vstd/execution.h>`):** P2300-style stack sender pipeline (`vsender_just_i32`, `vsender_then_i32`) and interrupt-woken `vasync` future (`vasync_task_def`, `vasync_irq_wake`). | `clang-23 -I./rt/include -I./vstd/include -c examples/vexecution_irq_pipeline.m` — `0` polling rings, static DAG WCET verified. |
| [`vsimd_packet_checksum.m`](./vsimd_packet_checksum.m) | **Task 3.13 (`<vstd/simd.h>`):** Hardware-aware portable SIMD vectorization (`vsimd_i32x4`) on `@nolatency` paths without raw vendor intrinsics. | `clang-23 -I./rt/include -I./vstd/include -c examples/vsimd_packet_checksum.m` — byte-exact match with scalar reference. |
| [`vcontracts_bounds_proof.m`](./vcontracts_bounds_proof.m) | **Tasks 3.14 & 4.4 (`<vstd/contracts.h>` + Z3 `QF_BV` Prover):** Pure (`@pure`) contract predicates (`vcontract_in_range_i64`), 64-bit price clamping (`clamp_limit_price`), and 32-bit unsigned DMA cacheline rounding (`round_up_dma_frame_64`) formally proven `UNSAT_PROVEN` by real Z3. | `clang-23 ... --smt-verify --smt-report -I./rt/include -I./vstd/include -fsyntax-only examples/vcontracts_bounds_proof.m` — `Status: UNSAT_PROVEN` (`0` surviving effects). |
| [`hello_world.m`](./hello_world.m) | **Task 3.15 Hosted Minimal-Binary Proof:** Zero `<vstd/*.h>` imports; `extern fn printf` declared `@io @cold`; links against `rt/` alone. | `clang-23 -I./rt/include -c examples/hello_world.m` — `0` `vstd` headers included (`clang -H`). |
| [`hello_uart.m`](./hello_uart.m) | **Task 3.15 Bare-Metal Minimal-Binary Proof (`<vstd/io.h>`, `<sys0/boot.h>`, `<hw/loopback.h>`):** Imports only the I/O + boot + hardware loopback closure with zero container or math headers linked. | `clang-23 -I./rt/include -I./vstd/include -I./sys0/include -I./hw/include -c examples/hello_uart.m` — minimal closure verified. |
| [`cfg_branch_move_router.m`](./cfg_branch_move_router.m) | **Task C2.2 (`clang::CFG` Move/Escape Lattice & Transitive Zero-DSP Call-Graph Check):** Branch-symmetric `veriobjc_move` across `if`/`else` without post-join use, scoped `&scratch[0]` subobject addressing within lifetime, and multiplier-free `veriObjC(hw_kernel)` helper call chains. | `clang-23 -I./rt/include -c examples/cfg_branch_move_router.m` — `0` heap allocations, `0` multipliers across helper call graph. |
| [`sealed_mixed_scope.m`](./sealed_mixed_scope.m) | **Task 5.5 (`<rt/dispatch.h>`, `<vstd/span.h>`): Mixed-Size `@sealed` Hierarchy + `vspan` Superclass-Pointer Batch + One-Store Scope Reset:** Allocates three concrete `@sealed @final` subclasses with differing ivar sizes (`8B`, `16B`, `32B`) on one `VERIOBJC_SCOPED_STACK`, stores them in a `vspan` of `PacketStageNode *` base pointers, and dispatches overridden methods across the heterogeneous slice. | Links standalone **without `-lobjc`** and runs end-to-end (`0` `objc_msgSend` / `__objc_exec_class` / `malloc` symbols; single-store `movq` scope reset). |
| [`host_staged_file_loader.m`](./host_staged_file_loader.m) | **Task 6.0.5 (`<veriobjc_host_io.h>`, `<vstd/span.h>`): `@cold` Static Staging File Loader:** Reads a bounded host file into caller-supplied `static uint8_t` staging memory inside `veriObjC(cold)` init (`0` `malloc`/`free`), proves `.is_ok`, and hands a zero-copy `vspan` slice to a `@pure @nolatency` compute function. | `clang-23 -I./rt/include -I./vstd/include -I./host/include -c examples/host_staged_file_loader.m` — `0` heap allocations, `@cold` quarantine verified. |
| [`isystem_c99_frame_stage.m`](./isystem_c99_frame_stage.m) | **Task 6.0.6 (`-isystem` Freestanding C99 Header Interop + `VERIOBJC_SCOPED_STACK`):** Includes `<synth_c99_frame.h>` via `-isystem` (statement-expression endian macros, C casts, `static inline` frame unpacker), allocates the C99 cursor struct on `VERIOBJC_SCOPED_STACK` in `veriObjC(cold)` init without false-positive escape errors, and hands the validated `vspan` slice to `@pure @nolatency`. | `clang-23 ... -isystem ./tests/plugin/isystem_ext -c examples/isystem_c99_frame_stage.m` — `0` heap allocations, pointee provenance verified. |
| [`clock_domain_calibration.m`](./clock_domain_calibration.m) | **Task 7a.1 (`<sys0/time.h>`, `<vstd/clock_sealed.h>`): Typed Clock Domains, Boot Calibration & `@sealed` `VClock`:** `vticks` (hardware ticks) and `vns` (nanoseconds) as `vstrong_def` nominal types with cross-domain mixing rejected at compile time; `@cold` boot calibration pinning cycles→ns conversion; deterministic `VVirtualClock` (`0` `void *ctx` tick callbacks). | `clang-23 -I./rt/include -I./vstd/include -I./sys0/include -c examples/clock_domain_calibration.m` — `0` heap allocations, `0` dynamic dispatch symbols, `0` wall-clock reads. |
| [`capability_boot_to_steady.m`](./capability_boot_to_steady.m) | **Task 7a.2 & Step 10 (`<sys0/mem.h>`, `<sys0/mmu.h>`): Opaque Boot Capabilities (`vcore_set`, `varena_cap`, `vmap_cap`) Captured in `@final` `SteadyCapConsumer`:** `@cold @io` boot reservation producing opaque capabilities sealed with `SYS0_CAP_BOOT_SEAL` and captured as `@private` ivars on `SteadyCapConsumer`; `0`-argument steady `-[SteadyCapConsumer runBatch]` (`veriObjC(nolatency)`) binds `veriobjc_stack` (`VERIOBJC_SCOPED_STACK`); unsealed/forged capabilities fail closed. | `clang-23 -I./rt/include -I./sys0/include -c examples/capability_boot_to_steady.m` — `0` heap allocations, `0` dynamic dispatch symbols, `0` direct payload accesses. |
| [`timer_wheel_deadlines.m`](./timer_wheel_deadlines.m) | **Task 7a.3 (`<vstd/timer.h>`, `<vstd/clock_sealed.h>`): Hierarchical Timing Wheel, Deadlines & `@sealed` Clock Spin:** Constant-bounds hierarchical timing wheel over `vticks` strong types with `vdeadline_after` / `vdeadline_expired` deadline objects, `vtimer_wheel_schedule` / `vtimer_wheel_advance` / `vtimer_wheel_cancel` with named `vtimer_status_t` diagnostics for overflow/underflow/regression, and `vtimer_spin_until_clock` bounded non-blocking spin over `@sealed` `VClock` (`0` `void *ctx` tick callbacks). | `clang-23 -I./rt/include -I./vstd/include -c examples/timer_wheel_deadlines.m` — `0` heap allocations, `0` dynamic dispatch symbols, `0` blocking I/O calls. |
| [`runloop_step_pollables.m`](./runloop_step_pollables.m) | **Task 7a.4 & Step 9 (`<vstd/runloop.h>`, `<vstd/runloop_sealed.h>`): Step-Based Object Runloop & Self-Contained `@sealed` Pollables:** Deterministic busy-poll `vrunloop_sealed_def` engine stepping three `@final` `EnginePollable` subclasses (`FeedCmdPollable`, `WireRxPollable`, `HeartbeatTimerPollable`), each owning its own channel/ring/wheel and counter (`0` shared `engine_ctx`, `0` `void *ctx` callbacks). | `clang-23 -I./rt/include -I./vstd/include -c examples/runloop_step_pollables.m` — `0` heap allocations, `0` dynamic dispatch symbols, `0` OS/blocking calls. |
| [`journal_ring_replay.m`](./journal_ring_replay.m) | **Task 7a.5 (`<vstd/journal.h>`): Content-Addressed Ring Traffic Journal & `VOBJ v1` Replay Framing:** Fixed-capacity 64-byte cache-line journal recording `vspsc_channel` (`vjournal_send_spsc`) and `vdma_ring` (`vjournal_submit_dma`) traffic with chained FNV-1a-32 integrity hashes, `VOBJ v1` snapshot framing (`vjournal_to_bytes`), and `vjournal_validate_bytes` verification. | `clang-23 -I./rt/include -I./vstd/include -c examples/journal_ring_replay.m` — `0` heap allocations, `0` dynamic dispatch symbols, `0` OS I/O on steady path. |
| [`blocklist_mark_rewind.m`](./blocklist_mark_rewind.m) | **Task 7e.1 (`<vstd/blocklist.h>`, `<vstd/span.h>`): Pointer-Stable Segmented Blocklist & O(1) LIFO Mark/Rewind:** Bumps fixed-capacity power-of-two blocks from `veriobjc_stack` without relocating existing elements, slices blocks via `vspan`, and rewinds logical + arena state in one store. | `clang-23 -I./rt/include -I./vstd/include -c examples/blocklist_mark_rewind.m` — `0` heap allocations, `0` dynamic dispatch symbols, pointer survival & LIFO rewind verified. |
| [`pad_partitioned_counters.m`](./pad_partitioned_counters.m) | **Task 7e.2 (`<vstd/pad.h>`): False-Sharing Discipline (`valign_cacheline`, `vcacheline_slot_def`, `veriobjc_partitioned`):** Enforces 64-byte cache-line alignment and stride on cross-thread partitioned tables at compile time. | `clang-23 -I./rt/include -I./vstd/include -c examples/pad_partitioned_counters.m` — `0` heap allocations, `0` false-sharing cache-line overlaps. |
| [`journal_checkpoint_replay.m`](./journal_checkpoint_replay.m) | **Task 7e.3 (`<vstd/journal.h>`): Checkpointed Journal Marking (`vjournal_mark_checkpoint`):** Emits a mid-run `VOBJ v1` state snapshot and binds a 32-byte `VERIOBJC_JOURNAL_SRC_CHECKPOINT` descriptor into the FNV-1a journal chain for $O(\text{events since mark})$ host replay. | `clang-23 -I./rt/include -I./vstd/include -c examples/journal_checkpoint_replay.m` — `0` heap allocations, `0` OS I/O on steady path. |
| [`batch_cold_drain.m`](./batch_cold_drain.m) | **Tasks 7e.4 & 7f.4 Step 4 (`<vstd/batch.h>`, `<rt/dispatch.h>`): `@final` Cold-Side Batch Coordinator Over Lock-Free SPSC Channels:** `AuditLogBatchCoordinator` (`veriObjC(sealed, final)`) encapsulates `LogBatchEx4` in `@private` ivars over flat `log_req_t`/`log_ack_t` structs, exposing `veriObjC(nolatency)` `-postSteadySeq:notional:` / `-collectSteadyAcks:outCount:` methods and quarantined `veriObjC(cold, effect_io, effect_blocking)` `-drainColdMaxItems:outProcessed:`. | Links standalone **without `-lobjc`** and runs end-to-end (`0` `objc_msgSend`, `0` heap allocations, `0` blocking ops on steady path). |
| [`partitioned_parallel_determinism.m`](./partitioned_parallel_determinism.m) | **Task 7e.5 (`<vstd/partition.h>`, `<vstd/pad.h>`): Lock-Free Parallel Determinism by Input Partitioning:** Counter-based skip-ahead PRNG (`vdet_rng_at`), disjoint `VERIOBJC_SCOPED_STACK` arenas, and 64B-padded `vpartition_table_def` slots producing bit-exact `VOBJ v1` output independent of worker scheduling. | `clang-23 -I./rt/include -I./vstd/include -c examples/partitioned_parallel_determinism.m` — `0` locks, `0` heap allocations, bit-exact serial == parallel output. |
| [`canonical_veriobjc_annotations.m`](./canonical_veriobjc_annotations.m) | **Task 7f.3 (`veriObjC(...)` Unified Surface, Trailing ObjC Methods, Nested Contracts & `fn_effect`):** Combines `veriObjC(cold, effect_io, effect_blocking)`, `veriObjC(sealed)` / `veriObjC(sealed, final)` with trailing method placement, `veriObjC(export, pure, pre("..."), post("..."))` Z3 proof, `veriObjC(fn_effect(pure, nolatency))` function-pointer typedef, and `vconstexpr`/`vtrait` declaration keywords. | `clang-23 ... --smt-verify -I./rt/include -I./vstd/include -c examples/canonical_veriobjc_annotations.m` — `UNSAT_PROVEN`, `0` dynamic dispatch or heap symbols. |
| [`sealed_pollable_effect_dispatch.m`](./sealed_pollable_effect_dispatch.m) | **Task 7f.4 Step 0 (`<rt/dispatch.h>`, `<vstd/span.h>`): Closed-World `@sealed` Method Effect Verification & Override Restatement (`VOBJC-DYN-019`, `VOBJC-MEM-031`):** Dispatches `-pollAtTick:budget: veriObjC(nolatency)` across a `vspan` of `DemoPollable *` base pointers (`DemoTimerPollable`, `DemoBatchAckPollable`) with fail-closed override restatement and `@cold` setup quarantine (`-seedCold: veriObjC(cold)`). | Links standalone **without `-lobjc`** and runs end-to-end (`0` `objc_msgSend`, `0` steady survivors in `--effects-report`). |
| [`fn_effect_kit_callbacks.m`](./fn_effect_kit_callbacks.m) | **Task 7c.1 (`veriObjC(fn_effect(...))`, `<sys0/time.h>`, `<vstd/timer.h>`, `<vstd/runloop.h>`, `<vstd/batch.h>`, `<host/journal_replay.h>`): Effect-Carrying Function-Pointer Types & Split-Polarity Subtyping (`VOBJC-META-014`, `VOBJC-META-015`, `LG-002`/`LG-003`):** Exercises guarantee contravariance (`@pure` $\rightarrow$ `sys0_tick_source_fn` `fn_effect(nolatency)`) and permission covariance (`@nolatency` $\rightarrow$ `vbatch_handler_fn` `fn_effect(cold, effect_io, effect_blocking)` and `@cold` $\rightarrow$ `rt_journal_replay_step_fn` `fn_effect(cold, effect_io)`) with zero runtime overhead. | Compiles & runs identically under `veriobjc-cc -O2` and stock `clang-23 -O2 -Werror` (`0` heap allocations, `0` dynamic dispatch symbols). |

### A.2 Block 7b Reference Low-Latency Pipeline & Belief-Test Suite (`examples/lowlatency/*.m`)

| Example File | Demonstrated Belief & Composed Kit Pieces (`7a` + `7e`) | Key Verification Guarantee |
| :--- | :--- | :--- |
| [`lowlatency/pipeline.m`](./lowlatency/pipeline.m) | **Task 7b.1 Frozen Callback Baseline (`feed_book_pipeline.h` — retained until Tasks `7f.8`/`7f.9` golden regeneration):** `@cold @io` clock calibration (`7a.1`) + sealed capabilities (`7a.2`) $\rightarrow$ `@nolatency` `vrunloop_step` (`7a.4`) over wire `vdma_ring` (`3.11`), `vblocklist` limit order book (`7e.1`), `vtimer_wheel` TTL expiry (`7a.3`), `vjournal` + `VOBJ v1` mid-run checkpoint (`7a.5`/`7e.3`), and `vbatch_exchange` (`7e.4`). | Standalone link without `-lobjc`; `nm` confirms `0` `objc_msgSend`/`malloc`; full & checkpointed replay verified bit-exact. |
| [`lowlatency/pipeline_oo.m`](./lowlatency/pipeline_oo.m) | **Task 7f.4 Object-Style Flagship Slice (`hft_oo_types.h`, per-class `Hft*.h` `@interface` headers, `classes/Hft*.m` `@implementation` files + `classes/hft_oo_unity.m`, `feed_book_pipeline_oo.h`, `feed_book_pipeline_compat_v1.h`, `pipeline_platform_shims.h`):** `@final` `HftFeedPipeline` (booted via `hft_oo_create_pipeline`), `HftPollableRunloop`, `HftLedger`, `HftAuditChannel`, `HftReplayer`, and single `HftOrderBook` (owning both `vblocklist` & `vtimer_wheel`, slot reclamation across `>64` cycles, full 64-bit `order_id` snapshots, 3-source journal-first `HftLedger` ordering, and shared live + replay execution) + `@sealed` `HftPollable` hierarchy (`0` `void *ctx` poll callbacks, `0` pointers into pipeline fields, `<vstd/runloop.h>` untouched). | Standalone link without `-lobjc` + bare-metal freestanding ELF link (`0` undefined symbols); bit-exact replay of `hft_pipeline_v1*` goldens + 9-order, 65-cycle reclamation, `2^32` ID, wheel-refusal & journal-failure live-vs-replay match. |
| [`lowlatency/blocklist_orderbook.m`](./lowlatency/blocklist_orderbook.m) | **Belief #1 (`7e.1` `<vstd/blocklist.h>`, `<vstd/span.h>`):** Multi-block order-book growth with pointer-survival audit, intraday `vblocklist_mark`/`vblocklist_rewind` scrollback, and byte-fuzzed `VOBJ v1` snapshot round-trip. | `0` element relocations across 4 blocks, 1-store arena rewind, `100%` single-byte mutation rejection. |
| [`lowlatency/arena_trace_sweep.m`](./lowlatency/arena_trace_sweep.m) | **Belief #2 (`7e.1` + `VERIOBJC_SCOPED_STACK`):** Write-once fixed-point forward op trace on `vblocklist` + reverse adjoint sensitivity sweep on scoped stack scratch + one-store rewind. | `@pure @nolatency`, `0` heap allocations, exact Q8 sensitivities (`1024`, `192`). |
| [`lowlatency/false_sharing_bench.m`](./lowlatency/false_sharing_bench.m) | **Belief #3 (`7e.2` `<vstd/pad.h>` + `<host/bench_harness.h>`/`<host/latency_gate.h>`):** 4-lane unpadded vs 64-byte `vcacheline_slot_def` (`veriobjc_partitioned`) counter benchmark + `rt_latency_gate_check`. | `vpad_is_cacheline_aligned` verified; `RT_LATENCY_GATE_OK` (`v1` baseline). |
| [`lowlatency/pipeline_batch_drain.m`](./lowlatency/pipeline_batch_drain.m) | **Belief #4 (`7e.4` `<vstd/batch.h>` over `HftFeedPipeline` & `VVirtualClock`):** Hot `@nolatency` trade step submitting SPSC batch work on `HftFeedPipeline` (`hft_oo_create_pipeline`) paired with quarantined `@cold @io @blocking` `-drainColdAuditWithWait:outDrained:` (`struct hft_oo_cold_wait_config`), pure `-coldPersistedLots`, and return SPSC acks. | `0` blocking ops on steady path; hosted == bare-metal journal & metrics verified; paired with [`valid_objc_pipeline_cold_drain_in_steady.m`](./banned/valid_objc_pipeline_cold_drain_in_steady.m). |
| [`lowlatency/pipeline_checkpoint_replay.m`](./lowlatency/pipeline_checkpoint_replay.m) | **Belief #5 (`7e.3` Checkpointed Journal Replay over `HftFeedPipeline` & `HftReplayer`):** Two mid-run `VOBJ v1` marks across 3 `VVirtualClock` epochs on `HftFeedPipeline`, replayed through a single reused `HftReplayer`; verifies strictly decreasing `records_replayed` (`O(since mark)`) and fail-closed rejection on tampered checkpoints. | Full, Checkpoint #1, and Checkpoint #2 replays produce bit-identical final `VOBJ v1` state in hosted & bare-metal freestanding builds. |
| [`lowlatency/parallel_partitioned_determinism.m`](./lowlatency/parallel_partitioned_determinism.m) | **Belief #6 (`7e.5` `<vstd/partition.h>`):** 4-lane disjoint `VERIOBJC_SCOPED_STACK` arenas + `vdet_rng_at` skip-ahead inputs; verifies scrambled worker scheduling (`2,0,3,1`) produces bit-identical `VOBJ v1` bytes to forward (`0,1,2,3`) and matches serial sum. | `0` locks/mutexes (`nm`-audited); `RT_LATENCY_GATE_OK` (`v1` baseline). |
| [`lowlatency/model_product_static_dispatch.m`](./lowlatency/model_product_static_dispatch.m) | **Belief #7 (`Task 2.3` `@sealed`/`@final` Static Dispatch):** Decouples `@sealed` `TickDynamicsModel` (`DriftTickModel`, `MeanRevertTickModel`) from `@sealed` `PayoffProduct` (`VanillaCallProduct`, `DigitalCapProduct`) on one `VERIOBJC_SCOPED_STACK`. | Links standalone without `-lobjc`; `0` `objc_msgSend` (`@__veriobjc_dispatch_*` tag-switches). |

### B. Freestanding C Micro-Runtime & `sys0/` Examples (`examples/*.c`)

| Example File | Demonstrated Runtime Subsystem | Key Verification Guarantee |
| :--- | :--- | :--- |
| [`kernel_dma_batch.c`](./kernel_dma_batch.c) | **Freestanding Arena, Fixed-Block Pool & Generational Pool:** Runs a 64-descriptor network DMA batch using `veriobjc_stack`, `veriobjc_pool`, and `veriobjc_gen_pool` (`handle = {index, generation}`) with $-O(1)$ slot recycling and temporal ABA/use-after-free detection. | Compiles with `-ffreestanding -nostdlib` and `0` undefined external symbols (`nm` shows zero `U` entries). |
| [`order_book_snapshot.c`](./order_book_snapshot.c) | **Zero-Copy Tape Serialization (`to_bytes` / `from_bytes`) & Self-Relative Pointers (`vrelptr<T>`):** Builds a limit order book linked via 32-bit signed self-relative offsets (`veriobjc_relptr32_set`/`get`), serializes it into a position-independent snapshot tape with FNV-1a integrity hashing, and relocates it via byte copy without pointer fixups. | `veriobjc_from_bytes` validates magic, version, alignment, bounds, and FNV-1a checksum in $O(N)$ before returning a typed zero-copy view. |
| [`sys0_freestanding_floor.c`](./sys0_freestanding_floor.c) | **Task 3.10 (`<sys0/mem.h>`, `<sys0/time.h>`, `<sys0/mmu.h>`, `<sys0/boot.h>`):** Non-temporal cache-bypass stores (`sys0_memcpy_nt`), hardware cycle counter (`sys0_rdtsc`, `sys0_lfence`), distinct WB/WC/DMA MMU region types, and per-core boot TLS descriptors. | `clang-23 -ffreestanding -nostdlib -I./rt/include -I./sys0/include -c examples/sys0_freestanding_floor.c` — `0` undefined external symbols (`nm`). |

---

## 🚫 2. Valid-ObjC Rejection Corpus (`examples/banned/`)

Every file in `examples/banned/` is **100% valid, idiomatic stock Objective-C** (compiling `-Werror` clean under plain `clang-23`), paired 1-to-1 with a row in [`docs/veriobjc-ban-list.md`](../docs/veriobjc-ban-list.md) that VeriObjC refuses at compile time:

| Corpus File | Banned Objective-C Construct | Expected VeriObjC Plugin Diagnostic Key Phrase | VeriObjC Replacement |
| :--- | :--- | :--- | :--- |
| [`valid_objc_id_usage.m`](./banned/valid_objc_id_usage.m) | Untyped generic `id` object pointer | `"Banned use of generic 'id' type"` | Concrete nominal types or sealed protocols |
| [`valid_objc_nsobject_inheritance.m`](./banned/valid_objc_nsobject_inheritance.m) | Inheriting from `NSObject` | `"Banned inheritance from 'NSObject'"` | Freestanding `@owned` root classes |
| [`valid_objc_untyped_messaging.m`](./banned/valid_objc_untyped_messaging.m) | Messaging an untyped `Class` / `id` receiver | `"Dynamic message dispatch requires an explicitly typed receiver"` | Closed-world nominal devirtualization |
| [`valid_objc_nil_messaging.m`](./banned/valid_objc_nil_messaging.m) | Silent nil-messaging on a `_Nullable` pointer | `"Banned nil messaging on unproven pointer"` | `vvariant` for optional absence; proven non-null pointers |
| [`valid_objc_runtime_reflection.m`](./banned/valid_objc_runtime_reflection.m) | `objc_getClass` / `NSClassFromString` reflection | `"Banned Apple runtime reflection"` | Compile-time `@reflect()` structural metadata |
| [`valid_objc_category_swizzle.m`](./banned/valid_objc_category_swizzle.m) | `method_exchangeImplementations` swizzling | `"Banned runtime method surgery"` | Immutable link-time hashed dispatch tables |
| [`valid_objc_category.m`](./banned/valid_objc_category.m) | Open-world Objective-C categories (`@interface C (Cat)`) | `"Banned categories"` | Static method overloads and sealed protocols |
| [`valid_objc_kvc_roundtrip.m`](./banned/valid_objc_kvc_roundtrip.m) | Key-Value Coding (`setValue:forKey:`) | `"Banned key-value coding/observation"` | Compile-time `@reflect` field offsets |
| [`valid_objc_dynamic_property.m`](./banned/valid_objc_dynamic_property.m) | `@dynamic` runtime-synthesized properties | `"Banned dynamic property synthesis"` | Statically checked, packed `@owned` ivars |
| [`valid_objc_perform_selector.m`](./banned/valid_objc_perform_selector.m) | Deferred selector dispatch (`performSelector:`) | `"Banned deferred dynamic dispatch"` | Direct calls or static task DAG |
| [`valid_objc_lightweight_generics.m`](./banned/valid_objc_lightweight_generics.m) | Type-erased lightweight generics (`NSArray<NSString *>`) | `"Banned erased generic hints"` | Monomorphized constrained `vgeneric` |
| [`valid_objc_gcd_pipeline.m`](./banned/valid_objc_gcd_pipeline.m) | Runtime thread/queue spawning (`dispatch_async`) | `"Banned runtime scheduling on constrained paths"` | Static core topology and fixed `vasync` DAGs |
| [`valid_objc_try_catch.m`](./banned/valid_objc_try_catch.m) | DWARF exception unwinding (`@try` / `@catch`) | `"Banned exception unwinding"` | Zero-table `veriobjc_return_err_from` |
| [`valid_objc_escaping_block.m`](./banned/valid_objc_escaping_block.m) | Returning/storing an escaping block closure | `"Banned escaping function block"` | Non-escaping blocks monomorphized at call site |
| [`valid_objc_alloc_mixing.m`](./banned/valid_objc_alloc_mixing.m) | Mixing C heap `free()` with VeriObjC memory | `"Banned allocator mixing"` | Scoped data stacks and generational `vpool` handles |
| [`valid_objc_blocking_io.m`](./banned/valid_objc_blocking_io.m) | Blocking POSIX `read()` in a `@nolatency` loop | `"Banned blocking I/O in @nolatency context"` | Non-blocking DMA lines and ring-buffered `vasync` |
| [`valid_objc_shared_nolatency.m`](./banned/valid_objc_shared_nolatency.m) | Retaining `@shared` refcounted object outside `@cold` | `"@shared retain permitted only in @cold"` | Scoped data stacks, `vpool`, or `vweak` handles |
| [`valid_objc_view_escapes_root.m`](./banned/valid_objc_view_escapes_root.m) | Task 3.1: `vstring_view` escaping its inner `@scoped` data-stack root | `"Escaping data-stack reference"` | Keep views within their root scope or copy into a `vpool` slot |
| [`valid_objc_unchecked_vresult.m`](./banned/valid_objc_unchecked_vresult.m) | Task 3.7: Reading `vresult.value` without proving `.is_ok` in a branch | `"Unchecked vresult access"` | Guard `.value` access inside `if (res.is_ok)` |
| [`valid_objc_two_stack_arrays.m`](./banned/valid_objc_two_stack_arrays.m) | Task 3.2: Two live growable `vstack_array` instances on one data stack | `"Second live vstack_array"` | Use separate compiler-assigned data stacks per active growable array |
| [`valid_objc_vvector_overflow.m`](./banned/valid_objc_vvector_overflow.m) | Task 3.3: Pushing elements beyond a `VVector<T>`'s static capacity `N` | `"vvector push exceeds static capacity"` | Size `VVector<T>` for the static worst-case bound |
| [`valid_objc_vvector_unsealed_arg.m`](./banned/valid_objc_vvector_unsealed_arg.m) | Task 3.3b: Specializing `VVector<T>` with an unsealed type argument | `"Invalid vgeneric type argument"` | Mark concrete `VVectorItem` subclasses `veriObjC(sealed)` |
| [`valid_objc_vhash_load_ceiling.m`](./banned/valid_objc_vhash_load_ceiling.m) | Task 3.4: Inserting beyond `vhash_flat`'s 75% static load-factor ceiling | `"vhash_flat load-factor ceiling exceeded"` | Size `vhash_flat_def` power-of-two capacity so load <= 75% |
| [`valid_objc_vvariant_added_case.m`](./banned/valid_objc_vvariant_added_case.m) | Task 3.5: Non-exhaustive `vmatch` after adding a new case to a `vvariant` enum | `"Non-exhaustive vmatch on vvariant"` | Explicitly handle every enum case in `vmatch` |
| [`valid_objc_spsc_two_producers.m`](./banned/valid_objc_spsc_two_producers.m) | Task 3.8: Two distinct producer functions writing to one SPSC channel | `"SPSC invariant violated on channel"` | Dedicate one SPSC channel per producer-consumer pair |
| [`valid_objc_unacquired_vatomic.m`](./banned/valid_objc_unacquired_vatomic.m) | Task 3.8: Accessing `vatomic` payload directly without `vatomic_acquire` | `"Direct vatomic payload access without linear acquire guard"` | Acquire a scoped linear guard via `vatomic_acquire` |
| [`valid_objc_kv_arena_overflow.m`](./banned/valid_objc_kv_arena_overflow.m) | Task 3.9: Appending to a KV cache arena at a static index `>= ContextCap` | `"Context cap exceeded — compile error"` | Bound token indices strictly below `ContextCap` |
| [`valid_objc_dma_ring_overflow.m`](./banned/valid_objc_dma_ring_overflow.m) | Task 3.11: Submitting more frames than a DMA ring's static capacity | `"DMA ring capacity exceeded"` | Size `vdma_ring_def` capacity for the static burst bound or poll between bursts |
| [`valid_objc_vasync_poll_ring.m`](./banned/valid_objc_vasync_poll_ring.m) | Task 3.12: Busy-wait polling loop on `vasync_task_is_ready` | `"Banned polling ring in vasync pipeline"` | Wake `vasync` tasks exclusively via hardware interrupt hooks (`vasync_irq_wake`) |
| [`valid_objc_raw_simd_intrinsic.m`](./banned/valid_objc_raw_simd_intrinsic.m) | Task 3.13: Calling raw vendor SIMD intrinsics (`_mm_*`) in `@nolatency` code | `"Raw SIMD intrinsic in @nolatency code is banned"` | Use portable `<vstd/simd.h>` operations (`vsimd_i32x4`) |
| [`valid_objc_escape_via_out_param.m`](./banned/valid_objc_escape_via_out_param.m) | Task C2.2: Storing a `@scoped` data-stack allocation through an out-parameter pointer (`*out_slot = scratch`) | `"Escaping data-stack reference"` | Copy flat values out or allocate long-lived slots in an outer `vpool` |
| [`valid_objc_unsealed_inheritance.m`](./banned/valid_objc_unsealed_inheritance.m) | Task C2.3: Open-world subclassing of a base `@interface` without `veriObjC(sealed)` | `"Polymorphic class"` | Mark polymorphic base and intermediate classes `veriObjC(sealed)` and leaf classes `veriObjC(sealed, final)` |
| [`valid_objc_sealed_upcast_escape.m`](./banned/valid_objc_sealed_upcast_escape.m) | Task 5.5: Escaping mixed-size `@sealed` superclass pointers out of an inner `VERIOBJC_SCOPED_STACK` via `vspan_init` | `"Escaping data-stack reference"` | Keep `vspan` slices of `@sealed` arena objects within their lexical `VERIOBJC_SCOPED_STACK` lifetime |
| [`valid_objc_contract_counterexample.m`](./banned/valid_objc_contract_counterexample.m) | Task 4.4: Off-by-one slot index clamp (`slot_idx == 64`) violating `veriObjC(post("result >= 0 && result < 64"))` under `--smt-verify` | `"Z3_SAT_COUNTEREXAMPLE"` | Fix the upper guard (`slot_idx >= 64`) so Z3 proves `UNSAT_PROVEN` across all 32-bit inputs |
| [`valid_objc_unknown_veriobjc_annotate.m`](./banned/valid_objc_unknown_veriobjc_annotate.m) | Task 6.0.4: Raw `__attribute__((annotate("veriobjc_cold")))` typo bypassing canonical effect/context macros | `"Unknown VeriObjC annotation"` | Use canonical `veriObjC(...)` annotations (`veriObjC(cold)`, `veriObjC(pure)`, `veriObjC(nolatency)`, `veriObjC(export)`) |
| [`valid_objc_host_io_outside_cold.m`](./banned/valid_objc_host_io_outside_cold.m) | Task 6.0.5: Calling `@cold` `veriobjc_host_load_file_staged` from a non-`@cold` function | `"@cold function 'veriobjc_host_load_file_staged' cannot be called from non-@cold function"` | Quarantine hosted file staging inside explicit `veriObjC(cold)` bootstrap functions |
| [`valid_objc_isystem_extern_in_nolatency.m`](./banned/valid_objc_isystem_extern_in_nolatency.m) | Task 6.0.6: Calling an unannotated `extern` C99 function from an `-isystem` header inside `@nolatency` | `"defaults to @cold and cannot be called from a @nolatency context"` | Call external C99 helpers inside `veriObjC(cold)` init and pass validated slices/values into `@nolatency` |
| [`valid_objc_escape_via_helper_global.m`](./banned/valid_objc_escape_via_helper_global.m) | Task 6.0.8: Passing a `VERIOBJC_SCOPED_STACK` allocation into a helper function that stashes it in static/global storage | `"Escaping data-stack reference"` | Keep stack-scoped allocations inside their lexical arena or copy flat values out |
| [`valid_objc_use_after_move_field_alias.m`](./banned/valid_objc_use_after_move_field_alias.m) | Task 6.0.8: Reading through `&pkt.qty` after consuming `pkt` via `veriobjc_move(pkt)` | `"Use of consumed linear variable"` | Finish borrowing struct/field aliases before moving the owning struct or field |
| [`valid_objc_hw_kernel_fnptr_call.m`](./banned/valid_objc_hw_kernel_fnptr_call.m) | Task 6.0.9: Indirect function-pointer call inside a `veriObjC(hw_kernel)` hiding unproven DSP ops | `"closed-world 0-DSP verification requires statically visible callee bodies"` | Replace indirect calls with direct functions or `@sealed` methods with statically visible bodies |
| [`valid_objc_hw_kernel_extern_call.m`](./banned/valid_objc_hw_kernel_extern_call.m) | Task 6.0.9: Calling a bodyless `extern` function from a `veriObjC(hw_kernel)` | `"closed-world 0-DSP verification requires statically visible callee bodies"` | Provide `static inline` / in-TU definitions or `vconstexpr` compile-time constants for all `veriObjC(hw_kernel)` callees |
| [`valid_objc_raw_cast_to_sealed.m`](./banned/valid_objc_raw_cast_to_sealed.m) | Task 6.0.10: Forging a `@sealed` / `@final` object pointer by casting a raw byte buffer (`(RawCastSealedStage *)raw_storage`) without `veriobjc_sealed_header` | `"Banned raw or unchecked pointer cast to @sealed/@final class"` | Construct `@sealed` / `@final` objects exclusively via `veriobjc_alloc_sealed(Cls, stack)` |
| [`valid_objc_clock_cal_in_nolatency.m`](./banned/valid_objc_clock_cal_in_nolatency.m) | Task 7a.1: Calling `@cold` calibration function `sys0_clock_cal_init` directly from a `@nolatency` hot path | `"@cold function 'sys0_clock_cal_init' cannot be called from non-@cold function"` | Quarantine boot-time clock calibration inside `veriObjC(cold)` init functions and consume the read-only `sys0_clock_cal` record in steady state |
| [`valid_objc_capability_direct_access.m`](./banned/valid_objc_capability_direct_access.m) | Task 7a.2: Accessing `.payload_DoNotAccessDirectly` directly on `vcore_set` / `varena_cap` / `vmap_cap` | `"Direct vatomic payload access without linear acquire guard"` | Consume capabilities solely through `<sys0/mem.h>` / `<sys0/mmu.h>` steady accessors (`sys0_core_set_*`, `sys0_arena_cap_bind_stack`, `sys0_map_cap_*`; see LG-001) |
| [`valid_objc_capability_forged_init.m`](./banned/valid_objc_capability_forged_init.m) | Task 7a.2: Calling `@cold @io` capability constructor `sys0_boot_reserve_arena` from a `@nolatency` context | `"@cold function 'sys0_boot_reserve_arena' cannot be called from non-@cold function"` | Reserve hardware capabilities strictly inside `veriObjC(cold)` boot init and pass opaque values to `@nolatency` code |
| [`valid_objc_timer_blocking_in_nolatency.m`](./banned/valid_objc_timer_blocking_in_nolatency.m) | Task 7a.3: Calling POSIX `usleep()` inside a `@nolatency` deadline wait instead of bounded `vtimer_spin_until` | `"Banned blocking I/O in @nolatency context"` | Use `vtimer_spin_until()` with an injected virtual tick source for bounded, non-blocking deadline waits |
| [`valid_objc_runloop_blocking_in_step.m`](./banned/valid_objc_runloop_blocking_in_step.m) | Task 7a.4: Calling blocking POSIX `read()` inside a `@nolatency` runloop `step()` pollable (`<vstd/runloop.h>`) | `"Banned blocking I/O in @nolatency context"` | Use non-blocking `vrunloop_drain_dma_ring` / `vrunloop_drain_spsc` inside `veriObjC(nolatency)` pollables |
| [`valid_objc_journal_host_load_in_nolatency.m`](./banned/valid_objc_journal_host_load_in_nolatency.m) | Task 7a.5: Calling `@cold` host journal file staging (`veriobjc_host_load_file_staged`) inside `@nolatency` steady code | `"@cold function 'veriobjc_host_load_file_staged' cannot be called from non-@cold function"` | Quarantine journal fixture file loading inside `veriObjC(cold)` init or host replay tools (`<host/journal_replay.h>`) |
| [`valid_objc_blocklist_capacity_overflow.m`](./banned/valid_objc_blocklist_capacity_overflow.m) | Task 7e.1: Pushing elements beyond a `vblocklist`'s static `BlockCap * MaxBlocks` capacity | `"vblocklist push exceeds static capacity"` | Size `vblocklist_def` capacity for the worst-case bound or rewind scratch marks |
| [`valid_objc_blocklist_ptr_across_rewind.m`](./banned/valid_objc_blocklist_ptr_across_rewind.m) | Task 7e.1: Dereferencing an element pointer or `vspan` view derived from `vblocklist` after `vblocklist_rewind` | `"Dangling vblocklist pointer used after vblocklist_rewind"` | Finish reading blocklist pointers/views before `vblocklist_rewind` or re-acquire after rewind |
| [`valid_objc_blocklist_rewind_past_newer_mark.m`](./banned/valid_objc_blocklist_rewind_past_newer_mark.m) | Task 7e.1: Rewinding an outer `vblocklist_mark_t` while a newer inner mark is still active | `"vblocklist rewind violates LIFO mark order"` | Rewind `vblocklist` marks in strict nested LIFO order |
| [`valid_objc_unpadded_partitioned_struct.m`](./banned/valid_objc_unpadded_partitioned_struct.m) | Task 7e.2: Unpadded per-worker array elements sharing a 64-byte cache line in a `veriobjc_partitioned` struct | `"Cross-thread @partitioned struct"` | Wrap per-worker slots in `vcacheline_slot_def` or mark fields `valign_cacheline` (`<vstd/pad.h>`) |
| [`valid_objc_checkpoint_replay_in_nolatency.m`](./banned/valid_objc_checkpoint_replay_in_nolatency.m) | Task 7e.3: Calling `@cold` host checkpoint replay (`rt_journal_replay_from_checkpoint_vobj`) inside a `@nolatency` function | `"@cold function 'rt_journal_replay_from_checkpoint_vobj' cannot be called from non-@cold function"` | Keep steady-state marking in `vjournal_mark_checkpoint` (`<vstd/journal.h>`) and run checkpoint replay in `@cold` / host audit tools |
| [`valid_objc_batch_wait_in_steady.m`](./banned/valid_objc_batch_wait_in_steady.m) | Task 7e.4: Calling `@cold @io @blocking` `vbatch_cold_drain_batch` directly from a `@nolatency` steady function | `"@cold function 'vbatch_cold_drain_batch_raw_' cannot be called from non-@cold function"` | Use non-blocking `vbatch_submit_steady` / `vbatch_poll_completions_steady` on the steady path and drain inside a `@cold` worker |
| [`valid_objc_partition_dynamic_spawn.m`](./banned/valid_objc_partition_dynamic_spawn.m) | Task 7e.5: Spawning threads dynamically (`pthread_create`) inside a VeriObjC path instead of boot-pinned partitioned workers | `"Banned runtime scheduling on constrained paths"` | Pin worker threads outside steady kernels and partition inputs via `<vstd/partition.h>` |
| [`valid_objc_pipeline_cold_drain_in_steady.m`](./banned/valid_objc_pipeline_cold_drain_in_steady.m) | Task 7b.1: Calling the pipeline's `@cold` batch-drain worker directly inside a steady `@nolatency` feed-handler step | `"@cold function 'corpus_pipeline_cold_drain' cannot be called from non-@cold function"` | Submit work via `vbatch_submit_steady` on the steady path and run `vbatch_cold_drain_batch` strictly on the `@cold` side |
| [`valid_objc_noncanonical_annotation_spelling.m`](./banned/valid_objc_noncanonical_annotation_spelling.m) | Task 7f.3 (`VOBJC-META-013`): Bypassing `veriObjC(...)` with raw `__attribute__((annotate("objc_nolatency")))` or direct private `_VERIOBJC_ATTR_cold` plumbing | `"Non-canonical VeriObjC annotation spelling"` | Write all user-facing annotations via `veriObjC(...)` (`veriObjC(nolatency)`, `veriObjC(cold)`) and never reference `_VERIOBJC_*` directly |
| [`valid_objc_override_missing_effect_annotation.m`](./banned/valid_objc_override_missing_effect_annotation.m) | Task 7f.4 Step 0 (`VOBJC-DYN-019`): Subclass overriding a `veriObjC(nolatency)` base method without explicitly restating `veriObjC(nolatency)` | `"Method override contract mismatch"` | Explicitly restate base/protocol `veriObjC(...)` effect/phase constraints on every subclass override without widening effects |
| [`valid_objc_sealed_dispatch_blocking_in_nolatency.m`](./banned/valid_objc_sealed_dispatch_blocking_in_nolatency.m) | Task 7f.4 Step 0 (`VOBJC-MEM-031`): Sending `[p poll]` on a `@sealed` base pointer inside `veriObjC(nolatency)` when one concrete subclass's `-poll` calls blocking `read()` | `"Sealed message send"` | Keep every concrete `@sealed` override effect-compatible with steady callers and quarantine `@blocking`/`@cold` methods to `veriObjC(cold)` |
| [`valid_objc_orderbook_unchecked_add_vresult.m`](./banned/valid_objc_orderbook_unchecked_add_vresult.m) | Task 7f.4 Step 2 (`VOBJC-MEM-014`): Ignoring full-book rejection by reading `.value` on `-[OrderBook addOrderId:...]`'s returned `vresult` without a `vresult_is_ok(...)` branch guard | `"Unchecked vresult access"` | Check `if (vresult_is_ok(add_res))` before unwrapping or journaling an accepted order mutation |
| [`valid_objc_unqualified_indirect_call_in_nolatency.m`](./banned/valid_objc_unqualified_indirect_call_in_nolatency.m) | Task 7c.1 (`VOBJC-META-014`, `LG-002`): Calling through an unqualified function-pointer typedef inside a `veriObjC(nolatency)` steady path | `"Unqualified indirect call via"` | Qualify function-pointer typedefs/parameters with `veriObjC(fn_effect(nolatency))` (or `fn_effect(pure, nolatency)`) |
| [`valid_objc_runloop_cold_callback_registration.m`](./banned/valid_objc_runloop_cold_callback_registration.m) | Task 7c.1 (`VOBJC-META-015`, `LG-002`/`LG-003`): Registering a `veriObjC(cold, effect_io)` callback into `vrunloop_register` (`vrunloop_poll_fn` qualified `veriObjC(fn_effect(nolatency))`) | `"Incompatible function-effect conversion"` | Register `veriObjC(nolatency)` (or `veriObjC(pure, nolatency)`) pollables into `vrunloop_register` and quarantine `@cold @io` work to `vbatch_cold_drain_batch` |

---

## 🛠️ 3. How to Build, Inspect, and Run the Examples

### Prerequisite: Build the Toolchain Plugin
From the repository root, build `build/libVeriObjCPlugin.so` and the unit test binary:
```bash
cmake -B build
cmake --build build -j$(nproc)
```

---

### A. Run the Automated Example & Ban Corpus Suites
You can run all positive examples and the dual-direction ban corpus via CTest or directly via their runner scripts:

```bash
# 1. Run all positive examples (compiles every .m and .c example and audits symbols via nm)
./tests/integration/run_examples_smoke_test.sh build/libVeriObjCPlugin.so .

# 2. Run the dual-direction Ban Corpus suite (verifies stock Clang 23 PASS + VeriObjC Plugin FAIL)
./tests/integration/run_ban_corpus_test.sh build/libVeriObjCPlugin.so .

# 3. Or run all test suites together via CTest
ctest --test-dir build --output-on-failure
```

---

### B. Compile & Run Individual Positive Examples Manually

#### 0. Compile, Link Standalone (Zero `-lobjc`), and Run `sealed_synth_hierarchy.m`
```bash
clang-23 -std=gnu23 -O2 -Wall -Wextra -Werror -Wno-objc-root-class -fblocks \
         -Xclang -load -Xclang build/libVeriObjCPlugin.so \
         -Xclang -add-plugin -Xclang veriobjc-check \
         -fpass-plugin=build/libVeriObjCPlugin.so \
         -I./rt/include \
         examples/sealed_synth_hierarchy.m \
         -o build/sealed_synth_hierarchy

./build/sealed_synth_hierarchy
nm build/sealed_synth_hierarchy | grep -E "objc_msgSend|objc_msg_lookup|__objc_exec_class" || echo "0 ObjC runtime symbols"
```

#### 1. Compile an Objective-C Example with the VeriObjC Plugin
```bash
clang-23 -std=gnu23 -O2 -Wall -Wextra -Werror -Wno-objc-root-class -fblocks \
         -Xclang -load -Xclang build/libVeriObjCPlugin.so \
         -Xclang -add-plugin -Xclang veriobjc-check \
         -I./rt/include \
         -c examples/simd_range_filter.m \
         -o build/simd_range_filter.o
```

Audit the emitted object file with `nm` to verify **0 dynamic Objective-C or block runtime symbols**:
```bash
nm build/simd_range_filter.o
```

#### 2. Compile a Hardware Stream Kernel (`veriStream`) with `veriobjc-check`
Compile `ternary_glu_block.m` with `veriobjc-check` to enforce `veriObjC(hw_kernel)` zero-multiplication checking, `vstream_latency_contract`, and `vstream_check_context` at compile time:
```bash
clang-23 -std=gnu23 -O2 -Wall -Wextra -Werror -Wno-objc-root-class -fblocks \
         -Xclang -load -Xclang build/libVeriObjCPlugin.so \
         -Xclang -add-plugin -Xclang veriobjc-check \
         -I./rt/include -I./vstd/include \
         -c examples/ternary_glu_block.m \
         -o build/ternary_glu_block.o
```

#### 3. Inspect `.rodata` DFA Tables on the Regex Router Example
```bash
clang-23 -std=gnu23 -O2 -Wall -Wextra -Werror -Wno-objc-root-class -fblocks \
         -Xclang -load -Xclang build/libVeriObjCPlugin.so \
         -Xclang -add-plugin -Xclang veriobjc-check \
         -I./rt/include \
         -c examples/fix_protocol_dfa_router.m \
         -o build/fix_protocol_dfa_router.o

nm build/fix_protocol_dfa_router.o | grep "__veriobjc_dfa_trans_"
```

#### 4. Compile Freestanding C Micro-Runtime Examples (Zero OS / Zero Libc)
```bash
clang-23 -std=gnu23 -O2 -Wall -Wextra -Werror -ffreestanding -nostdlib \
         -I./rt/include \
         -c examples/kernel_dma_batch.c \
         -o build/kernel_dma_batch.o

# Confirm 0 undefined external symbols:
nm build/kernel_dma_batch.o | grep "U " || echo "0 undefined symbols (100% freestanding)"
```

#### 5. Formally Prove `@pre` / `@post` Contracts with Z3 (`--smt-verify`)
```bash
# Prove valid contracts in examples/vcontracts_bounds_proof.m (reports UNSAT_PROVEN):
clang-23 -std=gnu23 -fblocks \
         -Xclang -load -Xclang build/libVeriObjCPlugin.so \
         -Xclang -add-plugin -Xclang veriobjc-check \
         -Xclang -plugin-arg-veriobjc-check -Xclang --smt-verify \
         -Xclang -plugin-arg-veriobjc-check -Xclang --smt-report \
         -I./rt/include -I./vstd/include \
         -fsyntax-only examples/vcontracts_bounds_proof.m

# Observe Z3 catch the off-by-one bug in valid_objc_contract_counterexample.m with a concrete witness:
clang-23 -std=gnu23 -fblocks \
         -Xclang -load -Xclang build/libVeriObjCPlugin.so \
         -Xclang -add-plugin -Xclang veriobjc-check \
         -Xclang -plugin-arg-veriobjc-check -Xclang --smt-verify \
         -I./rt/include -I./vstd/include \
         -fsyntax-only examples/banned/valid_objc_contract_counterexample.m
```

---

### C. Test a Banned Corpus File in Both Directions

Every file in `examples/banned/valid_objc_*.m` can be tested manually to see the contrast between stock Objective-C and VeriObjC:

```bash
# Direction 1: Stock Clang 23 compiles cleanly with 0 warnings/errors
clang-23 -std=gnu23 -fblocks -fobjc-exceptions -Werror -fsyntax-only \
         examples/banned/valid_objc_nil_messaging.m

# Direction 2: VeriObjC Plugin rejects the file with a deterministic diagnostic
clang-23 -std=gnu23 -fblocks -fobjc-exceptions \
         -Xclang -load -Xclang build/libVeriObjCPlugin.so \
         -Xclang -add-plugin -Xclang veriobjc-check \
         -fsyntax-only examples/banned/valid_objc_nil_messaging.m
```
Expected output from Direction 2:
```text
examples/banned/valid_objc_nil_messaging.m:11:12: error: VeriObjC Violation: Banned nil messaging on unproven pointer; prove non-null or use vvariant.
   11 |     return [probe readCounter];
      |            ^~~~~~~~~~~~~~~~~~~
1 error generated.
```
