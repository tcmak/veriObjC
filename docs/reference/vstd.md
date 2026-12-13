<!-- GENERATED FILE: DO NOT EDIT MANUALLY -->
<!-- Regenerate via: python3 scripts/gen_vstd_reference.py -->

# `vstd/` Verifiable Standard Library Reference

Generated deterministically from the `26` headers under [`vstd/include/vstd/`](../../vstd/include/vstd/)
and cross-checked against [`docs/spec/stability.json`](../spec/stability.json) by
`tests/integration/check_vstd_reference.sh` (`Task 7u.7`).

- **Documented `vstd/` Headers:** `26`
- **Documented Public Symbols:** `211` (`100%` `stability.json` coverage)
- **Layer Isolation (`check_vstd_cohesion.sh`):** `vstd/` depends strictly on `rt/` and `vstd/` (zero `sys0/`, `hw/`, `host/`, or heap dependencies).

---

## Standing `vstd/` Conventions (`13 Dec 2026`)

### 1. Two-Tier Error-Reporting Convention

| Error Tier | Return Shape | Boundary Criterion | Representative Headers |
| :--- | :--- | :--- | :--- |
| **Tier 1 — Total Slot, View & Value Primitives** | `bool`, `_Nullable` pointer, or pure total value | Total operations with **at most one enumerable failure condition** (capacity full, ring empty, or index out of bounds), where wrapping in `vresult` adds ceremony without diagnostic information. | `<vstd/vector.h>`, `<vstd/channel.h>`, `<vstd/span.h>`, `<vstd/stack.h>`, `<vstd/map.h>`, `<vstd/hash.h>`, `<vstd/io.h>`, `<vstd/string.h>`, `<vstd/strong.h>`, `<vstd/contracts.h>`, `<vstd/simd.h>`, `<vstd/pad.h>`, `<vstd/stream.h>`, `<vstd/ternary.h>` |
| **Tier 2 — Multi-Failure & Stateful Subsystems** | `*_status_t` enum or `vresult` (`vresult_def`) | Subsystems with **multiple distinct failure modes**, capacity/horizon geometry checks, clock monotonicity checks, wire validation, or cross-phase `@cold`/`@nolatency` boundaries. Every failure mode is named and checked (`VOBJC-MEM-014` enforces `.is_ok` dominance before `.value` reads on `vresult`). | `<vstd/result.h>`, `<vstd/timer.h>`, `<vstd/runloop.h>`, `<vstd/runloop_sealed.h>`, `<vstd/journal.h>`, `<vstd/blocklist.h>`, `<vstd/batch.h>`, `<vstd/partition.h>` |

> **Grandfather Rule:** Existing `Stable` headers keep their shipped signatures until an explicit `abi_version` bump (`docs/spec/stability.json`); all new `vstd/` headers must follow the Tier 1 / Tier 2 boundary criterion above.

### 2. Macro Naming Rule (`v<name>_def(...)`)

- Every type-defining macro in `vstd/` uses lowercase `v`-prefixed `snake_case`: `v<name>_def(...)` (`vspan_def`, `vresult_def`, `vvariant_def`, `vspsc_channel_def`, `vtimer_wheel_def`, `vjournal_def`, `vblocklist_def`, `vvector_def`).
- In `<vstd/vector.h>`, **`vvector_def(...)`** (`Experimental`) is the canonical spelling going forward; **`VVector_decl(...)`** (`Stable`) is retained as a **deprecated alias** (to be retired at the first tagged release).

### 3. Single-Container Decision Rule (`<vstd/vector.h>`)

- **Which fixed-capacity vector do I use?** Use **`vvector_def`** (deprecated alias `VVector_decl`): inline storage, zero heap allocation, arbitrary C value, struct, or Objective-C pointer element types, and any static capacity `N > 0` checked by `VOBJC-MEM-016`.
- The fixed-capacity-4 `VVector<T : VVectorItem *>` Objective-C class in `<vstd/vector.h>` exists solely to exercise `vgeneric` sealed-bound constraints (`VG-001`–`VG-006`) and preserve the `Stable` `<vstd/vector.h>` ABI.

---

## Header Index

| Header | Default Tier | Error Convention | Purpose |
| :--- | :---: | :--- | :--- |
| [`<vstd/atomic.h>`](#vstdatomich) | `Stable` | `Tier 1` | Scoped acquire/release linear atomic guards (`vatomic_def`) preventing unguarded direct payload reads (`VOBJC-MEM-020`). |
| [`<vstd/batch.h>`](#vstdbatchh) | `Stable` | `Tier 2` | Paired lock-free SPSC request/response batch exchange (`vbatch_exchange_def`) bridging `@nolatency` steady paths and `@cold @io @blocking` workers. |
| [`<vstd/blocklist.h>`](#vstdblocklisth) | `Stable` | `Tier 1` | Pointer-stable segmented arena blocklist (`vblocklist_def`) with `O(1)` shift/mask indexing and CFG-checked LIFO `mark`/`rewind` (`VOBJC-MEM-027`..`029`). |
| [`<vstd/channel.h>`](#vstdchannelh) | `Stable` | `Tier 1` | Lock-free single-producer/single-consumer (`SPSC`) power-of-two ring channels for flat value payloads (`VOBJC-MEM-003`, `VOBJC-MEM-019`). |
| [`<vstd/clock_sealed.h>`](#vstdclock_sealedh) | `Experimental` | `Tier 2` | Closed-world `@sealed` clock hierarchy (`VClock`, `VVirtualClock`, `VHardwareClock`, `VStepClock`) for zero-indirect-call `vticks` queries and bounded deadline spins. |
| [`<vstd/contracts.h>`](#vstdcontractsh) | `Stable` | `Tier 1` | Pure side-effect-free contract predicate helpers (`veriObjC(pure)`) accompanying Z3-verified `veriObjC(pre("..."), post("..."))` obligations. |
| [`<vstd/execution.h>`](#vstdexecutionh) | `Stable` | `Tier 1` | Stack-allocated value senders (`vsender_i32`), interrupt-woken async tasks (`vasync_task_def`), and acyclic static task DAG WCET annotations (`VOBJC-MEM-013`, `VOBJC-MEM-022`). |
| [`<vstd/hash.h>`](#vstdhashh) | `Stable` | `Tier 1` | Open-addressing inline power-of-two flat hash table (`vhash_flat_def`) with a compile-time 75% load-factor ceiling (`VOBJC-MEM-018`). |
| [`<vstd/io.h>`](#vstdioh) | `Stable` | `Tier 1` | Non-blocking fixed-line DMA descriptor rings (`vdma_ring_def`) and in-process loopback I/O with compile-time burst checking (`VOBJC-MEM-021`). |
| [`<vstd/journal.h>`](#vstdjournalh) | `Stable` | `Tier 2` | Cache-line-sized (64-byte) append-only FNV-1a hash-chained traffic journal (`vjournal_def`) with `VOBJ v1` snapshot & checkpoint serialization. |
| [`<vstd/map.h>`](#vstdmaph) | `Stable` | `Tier 1` | Cache-aligned sorted parallel-array flat map (`vflat_map_def`) with deterministic binary-search lookup and zero pointer chasing. |
| [`<vstd/pad.h>`](#vstdpadh) | `Stable` | `Tier 1` | 64-byte cache-line alignment and false-sharing isolation primitives (`vcacheline_slot_def`, `veriobjc_partitioned`) checked by `VOBJC-MEM-030`. |
| [`<vstd/partition.h>`](#vstdpartitionh) | `Stable` | `Tier 2` | Skip-ahead counter PRNG (`vdet_rng_at`), disjoint worker index slicing, and cache-line-isolated `veriobjc_partitioned` output tables (`VOBJC-MEM-030`). |
| [`<vstd/result.h>`](#vstdresulth) | `Stable` | `Tier 2` | Flat value error unions (`vresult_def`) with CFG-enforced `.is_ok` branch dominance before `.value` reads (`VOBJC-MEM-014`). |
| [`<vstd/runloop.h>`](#vstdrunlooph) | `Stable` | `Tier 2` | Deterministic step-based event loop (`vrunloop_def`) with `veriObjC(fn_effect(nolatency))` pollable callbacks (`VOBJC-META-015`) and direct SPSC/DMA/timer drain adapters. |
| [`<vstd/runloop_sealed.h>`](#vstdrunloop_sealedh) | `Experimental` | `Tier 2` | Closed-world `@sealed` object runloop generator (`vrunloop_sealed_def`) dispatching `-[BaseClass poll:budget:]` via static 16-bit `type_tag` switches with zero `void *ctx` callbacks. |
| [`<vstd/simd.h>`](#vstdsimdh) | `Stable` | `Tier 1` | Portable 4-lane `int32_t` SIMD vector operations (`vsimd_i32x4`) replacing banned vendor intrinsics in `@nolatency` code (`VOBJC-MEM-023`). |
| [`<vstd/span.h>`](#vstdspanh) | `Stable` | `Tier 1` | Non-owning bounds-checked contiguous slice views (`vspan_def`) tracked by VeriObjC's scope-escape analysis (`VOBJC-MEM-001`, `VOBJC-MEM-028`). |
| [`<vstd/stack.h>`](#vstdstackh) | `Stable` | `Tier 1` | Grow-only contiguous arena arrays (`vstack_array_def`) bumping directly on a `veriobjc_stack` (`VOBJC-MEM-015` enforces one active array per arena). |
| [`<vstd/stream.h>`](#vstdstreamh) | `Experimental` | `Tier 1` | Fixed-width bit wires (`vbits_def`), static-lane hardware streams (`vstream_def`), 1-cycle token shift registers, and `ContextCap`-bounded KV arenas (`VOBJC-HW-001`, `VOBJC-HW-002`). |
| [`<vstd/string.h>`](#vstdstringh) | `Stable` | `Tier 1` | Non-allocating immutable string slices (`struct vstring_view`) and fixed-capacity inline text buffers (`vfixed_string_def`). |
| [`<vstd/strong.h>`](#vstdstrongh) | `Stable` | `Tier 1` | Zero-cost nominal single-field newtype wrappers (`vstrong_def` in `rt/` + `vstrong_make`/`vstrong_eq`/`vstrong_lt`) preventing accidental unit/ID mixing (`VOBJC-MEM-026`). |
| [`<vstd/ternary.h>`](#vstdternaryh) | `Experimental` | `Tier 1` | Packed 2-bit ternary (`{-1, 0, +1}`) weight codecs and zero-DSP round-half-up software fallback kernels (`VOBJC-HW-003`). |
| [`<vstd/timer.h>`](#vstdtimerh) | `Stable` | `Tier 2` | Power-of-two radix hierarchical timing wheels (`vtimer_wheel_def`), `vticks` deadlines, and bounded `@nolatency` spin waits (`vtimer_spin_until`). |
| [`<vstd/variant.h>`](#vstdvarianth) | `Stable` | `Tier 1` | Closed algebraic tagged unions (`vvariant_def`) with compile-time exhaustive `vmatch` dispatch (`VOBJC-META-009`). |
| [`<vstd/vector.h>`](#vstdvectorh) | `Stable` | `Tier 1` | Inline fixed-capacity contiguous vector containers (`vvector_def`) with compile-time push-bound checking (`VOBJC-MEM-016`) and zero-copy in-place slot construction. |

---

## `<vstd/atomic.h>`

- **Source:** [`vstd/include/vstd/atomic.h`](../../vstd/include/vstd/atomic.h)
- **Purpose:** Scoped acquire/release linear atomic guards (`vatomic_def`) preventing unguarded direct payload reads (`VOBJC-MEM-020`).
- **Stability Tier:** Stable
- **Error Convention:** Tier 1 (total primitives): `vatomic_get` returns a `_Nullable` payload pointer (`NULL` only when `atomic_ptr` was null at acquire time).

### Usage Example (CI-Compiled)

```objc
#include <veriobjc_runtime.h>
#include <vstd/atomic.h>

vatomic_def(SeqCounter, int32_t);

veriObjC(nolatency)
static int32_t bump_seq_counter(SeqCounter *ctr) {
    vatomic_acquire(guard, ctr);
    int32_t *slot = vatomic_get(&guard);
    if (!slot) {
        return -1;
    }
    *slot += 1;
    return *slot;
}
```

### Public Symbols

| Symbol | Kind | Tier | Description |
| :--- | :---: | :---: | :--- |
| `vatomic_def` | `macro` | `Stable` | Defines a flat atomic wrapper struct whose payload is statically quarantined behind `vatomic_acquire` (`VOBJC-MEM-020`). |
| `vatomic_guard_raw` | `type` | `Stable` | RAII scope-exit guard record created by `vatomic_acquire` that releases `lock_ptr` with `__ATOMIC_RELEASE`. |
| `vatomic_init` | `macro` | `Stable` | Initializes `atomic_ptr`'s lock state to unlocked (`0`) and copies `init_val` into its inline payload slot. |
| `vatomic_acquire` | `macro` | `Stable` | Acquires `atomic_ptr` with `__ATOMIC_ACQUIRE` into lexical guard `guard_var`, releasing automatically at block exit. |
| `vatomic_get` | `macro` | `Stable` | Returns the `_Nullable` `int32_t *` payload pointer held by an active `vatomic_acquire` guard. |

---

## `<vstd/batch.h>`

- **Source:** [`vstd/include/vstd/batch.h`](../../vstd/include/vstd/batch.h)
- **Purpose:** Paired lock-free SPSC request/response batch exchange (`vbatch_exchange_def`) bridging `@nolatency` steady paths and `@cold @io @blocking` workers.
- **Stability Tier:** Stable
- **Error Convention:** Tier 2 (multi-failure subsystem): operations return `vbatch_status_t` (`VBATCH_OK`, `VBATCH_ERR_INVALID_ARG`, `VBATCH_ERR_QUEUE_FULL`, `VBATCH_ERR_HANDLER_FAILED`).

### Usage Example (CI-Compiled)

```objc
#include <veriobjc_runtime.h>
#include <vstd/batch.h>

vbatch_exchange_def(AckExchange4, uint32_t, uint32_t, 4);

veriObjC(cold, effect_io, effect_blocking)
static bool echo_ack_cold(const void *req, void *resp, void *ctx) {
    (void)ctx;
    *(uint32_t *)resp = *(const uint32_t *)req + 100u;
    return true;
}

veriObjC(cold, effect_io, effect_blocking)
static uint32_t run_batch_roundtrip(AckExchange4 *ex) {
    uint32_t processed = 0u, out_ack = 0u, drained = 0u;
    (void)vbatch_exchange_init(ex);
    (void)vbatch_submit_steady(ex, 7u);
    (void)vbatch_cold_drain_batch(ex, 4u, echo_ack_cold, NULL, NULL, NULL, &processed);
    (void)vbatch_poll_completions_steady(ex, &out_ack, 1u, &drained);
    return (drained == 1u) ? out_ack : 0u;
}
```

### Public Symbols

| Symbol | Kind | Tier | Description |
| :--- | :---: | :---: | :--- |
| `vbatch_status_t` | `type` | `Stable` | Named status codes for steady submission, completion polling, and cold batch draining. |
| `vbatch_handler_fn` | `type` | `Stable` | Effect-typed (`veriObjC(fn_effect(cold, effect_io, effect_blocking))`) handler callback transforming one request into a response. |
| `vbatch_cold_wait_fn` | `type` | `Stable` | Effect-typed (`veriObjC(fn_effect(cold, effect_io, effect_blocking))`) idle-wait callback invoked when `0` requests were ready. |
| `vbatch_exchange_def` | `macro` | `Stable` | Defines a flat paired request/response SPSC exchange struct with power-of-two ring capacity `CapPow2 >= 2`. |
| `vbatch_exchange_init` | `macro` | `Stable` | Initializes both request and response SPSC channels of `ex_ptr`, returning `vbatch_status_t`. |
| `vbatch_submit_steady` | `macro` | `Stable` | Enqueues `req_val` from a `@nolatency` steady path without blocking (`VBATCH_ERR_QUEUE_FULL` if full). |
| `vbatch_poll_completions_steady` | `macro` | `Stable` | Drains up to `max_items` completed responses on the `@nolatency` steady path into `out_resps_ptr`. |
| `vbatch_cold_drain_batch` | `macro` | `Stable` | Drains up to `max_batch` requests inside `@cold` quarantine via `handler_fn` (`VOBJC-MEM-006` forbids steady calls). |

---

## `<vstd/blocklist.h>`

- **Source:** [`vstd/include/vstd/blocklist.h`](../../vstd/include/vstd/blocklist.h)
- **Purpose:** Pointer-stable segmented arena blocklist (`vblocklist_def`) with `O(1)` shift/mask indexing and CFG-checked LIFO `mark`/`rewind` (`VOBJC-MEM-027`..`029`).
- **Stability Tier:** Stable
- **Error Convention:** Tier 2 (multi-failure lifecycle + Tier 1 slot accessors): `vblocklist_init` and `vblocklist_rewind` return `vblocklist_status_t`; `vblocklist_push`/`push_slot`/`at` return `bool` or `_Nullable` slot pointers.

### Usage Example (CI-Compiled)

```objc
#include <veriobjc_runtime.h>
#include <vstd/blocklist.h>

vblocklist_def(OrderTape4x2, uint32_t, 4, 2);

static uint32_t stage_and_rewind_tape(struct veriobjc_stack *arena) {
    VERIOBJC_SCOPED_STACK(arena);
    OrderTape4x2 tape;
    if (vblocklist_init(&tape, arena) != VBLOCKLIST_OK) { return 0u; }
    vblocklist_mark_t m = vblocklist_mark(&tape);
    (void)vblocklist_push(&tape, 42u);
    uint32_t *slot = vblocklist_at(&tape, 0u);
    uint32_t val = slot ? *slot : 0u;
    (void)vblocklist_rewind(&tape, m);
    return val;
}
```

### Public Symbols

| Symbol | Kind | Tier | Description |
| :--- | :---: | :---: | :--- |
| `vblocklist_status_t` | `type` | `Stable` | Named status codes for `vblocklist` initialization, capacity/arena exhaustion, and LIFO mark validation. |
| `vblocklist_mark_t` | `type` | `Stable` | 24-byte checkpoint token capturing `count`, `allocated_blocks`, and `arena->top` for `O(1)` LIFO `vblocklist_rewind`. |
| `vblocklist_core` | `type` | `Stable` | 32-byte header state shared across all `vblocklist_def` segmented containers. |
| `vblocklist_def` | `macro` | `Stable` | Defines a segmented pointer-stable blocklist with power-of-two `BlockCap` and at most `MaxBlocks` arena segments (`VOBJC-MEM-027`). |
| `vblocklist_init` | `macro` | `Stable` | Binds `bl_ptr` to backing `arena_ptr` with zero allocated blocks, returning `vblocklist_status_t`. |
| `vblocklist_push_slot` | `macro` | `Stable` | Reserves the next element slot (bumping a new block on `arena` if needed) and returns a `_Nullable` stable pointer. |
| `vblocklist_push` | `macro` | `Stable` | Copies `val` into the next segmented slot, returning `false` if `BlockCap * MaxBlocks` or `arena` is full (`VOBJC-MEM-027`). |
| `vblocklist_at` | `macro` | `Stable` | Returns a `_Nullable` stable pointer to element `idx` via `O(1)` shift/mask lookup (`NULL` if `idx >= count`). |
| `vblocklist_block_data` | `macro` | `Stable` | Returns the `_Nullable` base pointer of contiguous segment `block_idx` (`NULL` if unallocated). |
| `vblocklist_block_len` | `macro` | `Stable` | Returns the populated element count within segment `block_idx` (`0` if unallocated). |
| `vblocklist_mark` | `macro` | `Stable` | Captures an `O(1)` LIFO checkpoint `vblocklist_mark_t` of `bl_ptr` and its backing `arena->top`. |
| `vblocklist_rewind` | `macro` | `Stable` | Rewinds `bl_ptr` and its backing `arena` to `mark_val` (`VOBJC-MEM-028` invalidates derived pointers, `VOBJC-MEM-029` enforces LIFO order). |
| `vblocklist_len` | `macro` | `Stable` | Returns the current total number of elements stored across all segments of `bl_ptr`. |
| `vblocklist_cap` | `macro` | `Stable` | Returns the maximum capacity (`BlockCap * MaxBlocks`) of `bl_ptr`. |
| `vblocklist_allocated_blocks` | `macro` | `Stable` | Returns the number of segments currently allocated from `bl_ptr`'s backing arena. |

---

## `<vstd/channel.h>`

- **Source:** [`vstd/include/vstd/channel.h`](../../vstd/include/vstd/channel.h)
- **Purpose:** Lock-free single-producer/single-consumer (`SPSC`) power-of-two ring channels for flat value payloads (`VOBJC-MEM-003`, `VOBJC-MEM-019`).
- **Stability Tier:** Stable
- **Error Convention:** Tier 1 (total primitives): `vspsc_channel_send` returns `bool` (`false` when ring is full); `vspsc_channel_recv` returns `bool` (`false` when ring is empty).

### Usage Example (CI-Compiled)

```objc
#include <veriobjc_runtime.h>
#include <vstd/channel.h>

vspsc_channel_def(TickChan4, uint32_t, 4);

veriObjC(nolatency)
static bool roundtrip_tick(TickChan4 *ch, uint32_t tick_in, uint32_t *tick_out) {
    vspsc_channel_init(ch);
    if (!vspsc_channel_send(ch, tick_in)) {
        return false;
    }
    return vspsc_channel_recv(ch, tick_out);
}
```

### Public Symbols

| Symbol | Kind | Tier | Description |
| :--- | :---: | :---: | :--- |
| `vspsc_channel_def` | `macro` | `Stable` | Defines a flat power-of-two lock-free SPSC ring channel type (`VOBJC-MEM-003` checks payload flatness, `VOBJC-MEM-019` enforces single producer). |
| `vspsc_channel_init` | `macro` | `Stable` | Initializes `chan_ptr` head/tail cursors to `0` and binds its static ring capacity. |
| `vspsc_channel_send` | `macro` | `Stable` | Publishes `val` into `chan_ptr` with release ordering, returning `false` without blocking if the ring is full. |
| `vspsc_channel_recv` | `macro` | `Stable` | Pops the oldest element from `chan_ptr` into `*out_ptr` with acquire ordering, returning `false` if empty. |

---

## `<vstd/clock_sealed.h>`

- **Source:** [`vstd/include/vstd/clock_sealed.h`](../../vstd/include/vstd/clock_sealed.h)
- **Purpose:** Closed-world `@sealed` clock hierarchy (`VClock`, `VVirtualClock`, `VHardwareClock`, `VStepClock`) for zero-indirect-call `vticks` queries and bounded deadline spins.
- **Stability Tier:** Experimental
- **Error Convention:** Tier 2 (multi-failure deadline helper): `-[VClock now]` is a total `vticks` query; `vtimer_spin_until_clock` returns `vtimer_status_t` (`VTIMER_OK`, `VTIMER_ERR_INVALID_ARG`, `VTIMER_ERR_SPIN_BUDGET_EXHAUSTED`).

### Usage Example (CI-Compiled)

```objc
#include <veriobjc_runtime.h>
#include <vstd/clock_sealed.h>

veriObjC(cold)
static uint64_t sample_virtual_clock(struct veriobjc_stack *arena) {
    VERIOBJC_SCOPED_STACK(arena);
    VVirtualClock *clk = veriobjc_alloc_sealed(VVirtualClock, arena);
    if (!clk) {
        return 0ULL;
    }
    [clk initAtTicks:100ULL];
    [clk advanceBy:25ULL];
    VClock *base = clk;
    return [base now].raw;
}
```

### Public Symbols

| Symbol | Kind | Tier | Description |
| :--- | :---: | :---: | :--- |
| `VClock` | `interface` | `Experimental` | Sealed base clock interface exposing `-[VClock now]` (`veriObjC(nolatency)`) for static `type_tag` dispatch. |
| `VVirtualClock` | `interface` | `Experimental` | Deterministic test/replay clock advancing only on explicit `@cold` `initAtTicks:` / `advanceBy:` calls. |
| `VHardwareClock` | `interface` | `Experimental` | Hardware cycle-counter clock (`lfence; rdtsc` on x86, `cntvct_el0` on AArch64). |
| `VStepClock` | `interface` | `Experimental` | Deterministic auto-stepping clock incrementing by `step_ticks` on each `-[VStepClock now]` read. |
| `vtimer_spin_until_clock` | `function` | `Experimental` | Polls `[clock now]` up to `max_polls` times until `dl` expires or returns `VTIMER_ERR_SPIN_BUDGET_EXHAUSTED`. |

---

## `<vstd/contracts.h>`

- **Source:** [`vstd/include/vstd/contracts.h`](../../vstd/include/vstd/contracts.h)
- **Purpose:** Pure side-effect-free contract predicate helpers (`veriObjC(pure)`) accompanying Z3-verified `veriObjC(pre("..."), post("..."))` obligations.
- **Stability Tier:** Stable
- **Error Convention:** Tier 1 (total pure predicates): every `vcontract_*` helper is a total `veriObjC(pure)` function returning `bool`.

### Usage Example (CI-Compiled)

```objc
#include <veriobjc_runtime.h>
#include <vstd/contracts.h>

veriObjC(pure, pre("x >= 0 && x <= 100"), post("result >= 1 && result <= 101"))
static int32_t checked_increment(int32_t x) {
    if (!vcontract_in_range_i64(x, 0, 100)) {
        return 1;
    }
    return x + 1;
}
```

### Public Symbols

| Symbol | Kind | Tier | Description |
| :--- | :---: | :---: | :--- |
| `vcontract_in_range_i64` | `function` | `Stable` | Returns `true` when `val` lies within the inclusive signed interval `[lo_incl, hi_incl]`. |
| `vcontract_non_null` | `function` | `Stable` | Returns `true` when `ptr` is non-`NULL`. |
| `vcontract_is_pow2_u64` | `function` | `Stable` | Returns `true` when `n` is a non-zero power of two. |
| `vcontract_aligned_ptr` | `function` | `Stable` | Returns `true` when `ptr` is non-`NULL` and aligned to power-of-two byte boundary `align_pow2`. |
| `vcontract_implies` | `function` | `Stable` | Evaluates logical implication (`antecedent => consequent`). |
| `vcontract_ensures_eq_i64` | `function` | `Stable` | Returns `true` when `actual == expected` for 64-bit signed contract assertions. |

---

## `<vstd/execution.h>`

- **Source:** [`vstd/include/vstd/execution.h`](../../vstd/include/vstd/execution.h)
- **Purpose:** Stack-allocated value senders (`vsender_i32`), interrupt-woken async tasks (`vasync_task_def`), and acyclic static task DAG WCET annotations (`VOBJC-MEM-013`, `VOBJC-MEM-022`).
- **Stability Tier:** Stable
- **Error Convention:** Tier 1 (total primitives): senders return `struct vsender_i32` values directly; `vasync_task_is_ready` returns `bool` (busy-wait loops on it are rejected by `VOBJC-MEM-022`).

### Usage Example (CI-Compiled)

```objc
#include <veriobjc_runtime.h>
#include <vstd/execution.h>

vasync_task_def(IrqSampleTask, int32_t);

static int32_t double_sample(int32_t x) { return x * 2; }

static int32_t run_irq_sender_demo(IrqSampleTask *task) {
    vasync_task_init(task, 7u);
    vasync_irq_wake(task, 21);
    if (!vasync_task_is_ready(task)) {
        return 0;
    }
    return vsender_sync_wait_i32(vsender_then_i32(vsender_just_i32(task->result_val), double_sample));
}
```

### Public Symbols

| Symbol | Kind | Tier | Description |
| :--- | :---: | :---: | :--- |
| `vsender_step_i32_fn` | `type` | `Stable` | Function-pointer signature for pure `int32_t -> int32_t` stack sender continuations (`vsender_then_i32`). |
| `vsender_i32` | `type` | `Stable` | Stack-allocated value sender carrying an `int32_t` payload without heap futures. |
| `vsender_just_i32` | `type` | `Stable` | Wraps an immediate `int32_t` value into a `struct vsender_i32`. |
| `vsender_then_i32` | `type` | `Stable` | Applies continuation `fn` to `prev.value` (or preserves `prev` when `fn` is `NULL`). |
| `vsender_sync_wait_i32` | `type` | `Stable` | Extracts the completed `int32_t` value from stack sender `s`. |
| `vasync_task_def` | `macro` | `Stable` | Defines a flat interrupt-woken async task container (`VOBJC-MEM-022` bans `while (vasync_task_is_ready(...))` spin rings). |
| `vasync_task_init` | `macro` | `Stable` | Initializes `task_ptr` bound to hardware interrupt vector `irq_vec` with `ready_flag = 0`. |
| `vasync_irq_wake` | `macro` | `Stable` | Stores `val` into `task_ptr->result_val` and publishes `ready_flag = 1` with release ordering. |
| `vasync_task_is_ready` | `macro` | `Stable` | Performs a single non-spinning acquire check returning `true` when `task_ptr` has been woken (`VOBJC-MEM-022`). |
| `vtask_dag_edge` | `macro` | `Stable` | Declares a compile-time static task DAG edge `from_node -> to_node` with `wcet_cycles` (`VOBJC-MEM-013` rejects cycles). |
| `vtask_dag_critical_path_wcet` | `macro` | `Stable` | Queries the compile-time critical-path WCET computed over all `vtask_dag_edge` declarations in the TU. |

---

## `<vstd/hash.h>`

- **Source:** [`vstd/include/vstd/hash.h`](../../vstd/include/vstd/hash.h)
- **Purpose:** Open-addressing inline power-of-two flat hash table (`vhash_flat_def`) with a compile-time 75% load-factor ceiling (`VOBJC-MEM-018`).
- **Stability Tier:** Stable
- **Error Convention:** Tier 1 (total primitives): `vhash_flat_insert_u64` returns `bool` (`false` if 75% load ceiling reached); `vhash_flat_find_u64` returns `_Nullable` `int32_t *` (`NULL` if absent).

### Usage Example (CI-Compiled)

```objc
#include <veriobjc_runtime.h>
#include <vstd/hash.h>

vhash_flat_def(OrderLookup8, uint64_t, int32_t, 8);

veriObjC(nolatency)
static int32_t lookup_order_qty(uint64_t order_id) {
    OrderLookup8 tbl;
    vhash_flat_init(&tbl);
    if (!vhash_flat_insert_u64(&tbl, 1001ULL, 50)) {
        return 0;
    }
    int32_t *qty = vhash_flat_find_u64(&tbl, order_id);
    return qty ? *qty : 0;
}
```

### Public Symbols

| Symbol | Kind | Tier | Description |
| :--- | :---: | :---: | :--- |
| `vhash_flat_def` | `macro` | `Stable` | Defines a flat open-addressing hash table with power-of-two capacity `CapPow2 <= 64` and 75% static load ceiling (`VOBJC-MEM-018`). |
| `vhash_flat_init` | `macro` | `Stable` | Clears `map_ptr`'s 64-bit occupancy bitmap and initializes its static power-of-two capacity. |
| `vhash_flat_insert_u64` | `macro` | `Stable` | Inserts or updates `(key_val, val_item)` via linear probing, returning `false` if the 75% load ceiling would be exceeded. |
| `vhash_flat_find_u64` | `macro` | `Stable` | Looks up `key_val` in `map_ptr`, returning a `_Nullable` `int32_t *` to its value slot or `NULL` if missing. |

---

## `<vstd/io.h>`

- **Source:** [`vstd/include/vstd/io.h`](../../vstd/include/vstd/io.h)
- **Purpose:** Non-blocking fixed-line DMA descriptor rings (`vdma_ring_def`) and in-process loopback I/O with compile-time burst checking (`VOBJC-MEM-021`).
- **Stability Tier:** Stable
- **Error Convention:** Tier 1 (total primitives): `vdma_ring_submit`, `vdma_ring_poll`, and `vio_loopback_roundtrip` return `bool` (`false` on full ring, empty ring, or oversized frame).

### Usage Example (CI-Compiled)

```objc
#include <veriobjc_runtime.h>
#include <vstd/io.h>

vdma_ring_def(PacketRing4, 64, 4);

veriObjC(nolatency)
static uint32_t loopback_four_bytes(PacketRing4 *ring) {
    const uint8_t tx[4] = { 0x10u, 0x20u, 0x30u, 0x40u };
    uint8_t rx[64] = { 0u };
    uint32_t rx_len = 0u;
    vdma_ring_init(ring);
    return vio_loopback_roundtrip(ring, tx, 4u, rx, sizeof(rx), &rx_len) ? rx_len : 0u;
}
```

### Public Symbols

| Symbol | Kind | Tier | Description |
| :--- | :---: | :---: | :--- |
| `vdma_ring_def` | `macro` | `Stable` | Defines a flat non-blocking DMA descriptor ring with `RingCap` slots of `LineSize` bytes (`VOBJC-MEM-021`). |
| `vdma_ring_init` | `macro` | `Stable` | Resets `ring_ptr` head/tail cursors and binds static `ring_cap` and `line_size` metadata. |
| `vdma_ring_submit` | `macro` | `Stable` | Copies `payload_len` bytes from `payload_ptr` into the next free DMA slot, returning `false` if full or oversized. |
| `vdma_ring_poll` | `macro` | `Stable` | Dequeues the oldest DMA frame into `out_buf` (`<= out_cap`) and stores its byte length in `*out_len_ptr`. |
| `vio_loopback_roundtrip` | `macro` | `Stable` | Submits `tx_buf` and immediately polls it back into `rx_buf` for deterministic in-process loopback testing. |

---

## `<vstd/journal.h>`

- **Source:** [`vstd/include/vstd/journal.h`](../../vstd/include/vstd/journal.h)
- **Purpose:** Cache-line-sized (64-byte) append-only FNV-1a hash-chained traffic journal (`vjournal_def`) with `VOBJ v1` snapshot & checkpoint serialization.
- **Stability Tier:** Stable
- **Error Convention:** Tier 2 (multi-failure subsystem): append, send/submit, checkpoint, serialize, and wire validation return `vjournal_status_t` covering capacity, payload bound, clock regression, and chain-hash failures.

### Usage Example (CI-Compiled)

```objc
#include <veriobjc_runtime.h>
#include <vstd/journal.h>

vjournal_def(AuditJournal4, 4);

veriObjC(nolatency)
static bool append_and_verify_journal(AuditJournal4 *jnl) {
    uint32_t msg = 0x1234u, count = 0u, hash = 0u;
    uint8_t frame[512] = { 0u };
    size_t written = 0u;
    vjournal_init(jnl, (vticks){ .raw = 10ULL });
    if (vjournal_append_raw(jnl, (vticks){ .raw = 11ULL }, VJOURNAL_SRC_SPSC, 1u, &msg, sizeof(msg)) != VJOURNAL_OK) {
        return false;
    }
    if (vjournal_to_bytes(jnl, frame, sizeof(frame), &written) != VJOURNAL_OK) { return false; }
    return vjournal_validate_bytes(frame, written, &count, &hash) == VJOURNAL_OK && count == 1u;
}
```

### Public Symbols

| Symbol | Kind | Tier | Description |
| :--- | :---: | :---: | :--- |
| `VJOURNAL_RECORD_BYTES` | `macro` | `Stable` | Fixed byte size (`64` bytes = 1 cache line) of each `struct veriobjc_journal_record_v1` entry. |
| `VJOURNAL_RECORD_META_BYTES` | `macro` | `Stable` | Fixed metadata header size (`32` bytes) inside each 64-byte `Journal v1` record. |
| `VJOURNAL_RECORD_PAYLOAD_CAP` | `macro` | `Stable` | Maximum inline payload byte capacity (`32` bytes) per `Journal v1` record. |
| `VJOURNAL_TAPE_HEADER_BYTES` | `macro` | `Stable` | Outer `VOBJ v1` (`struct veriobjc_tape_header`) frame header byte length (`24` bytes). |
| `VJOURNAL_SRC_SPSC` | `macro` | `Stable` | Source-kind tag (`1`) identifying a journaled `vspsc_channel` message. |
| `VJOURNAL_SRC_DMA_RING` | `macro` | `Stable` | Source-kind tag (`2`) identifying a journaled `vdma_ring` frame submission. |
| `VJOURNAL_SRC_CHECKPOINT` | `macro` | `Stable` | Source-kind tag identifying a `VOBJ v1` state checkpoint descriptor bound into the hash chain. |
| `vjournal_status_t` | `type` | `Stable` | Named status codes for journal appending, coupled ring writes, `VOBJ v1` framing, and hash-chain verification. |
| `vjournal_core` | `type` | `Stable` | Header metadata tracking monotonic `last_tick`, record `count`, `capacity`, and rolling `head_hash`. |
| `vjournal_def` | `macro` | `Stable` | Defines a fixed-capacity inline journal struct holding `Capacity` 64-byte `Journal v1` records. |
| `vjournal_init` | `macro` | `Stable` | Resets `jnl_ptr` to genesis FNV-1a hash, zero records, and monotonic floor `start_ticks`. |
| `vjournal_append_raw` | `macro` | `Stable` | Appends a raw `<= 32`-byte record at `now`, failing closed on clock regression or full capacity. |
| `vjournal_send_spsc` | `macro` | `Stable` | Atomically verifies journal room, sends `val` on `chan_ptr`, and records `VJOURNAL_SRC_SPSC` at `now`. |
| `vjournal_submit_dma` | `macro` | `Stable` | Atomically verifies journal room, submits `(payload_ptr, payload_len)` to `ring_ptr`, and records `VJOURNAL_SRC_DMA_RING`. |
| `vjournal_mark_checkpoint` | `macro` | `Stable` | Serializes `state_ptr` as a `VOBJ v1` frame and appends a `VJOURNAL_SRC_CHECKPOINT` record binding its checksum. |
| `vjournal_to_bytes` | `macro` | `Stable` | Serializes all populated records of `jnl_ptr` into a `VOBJ v1` (`0x4A4E`) byte buffer. |
| `vjournal_validate_bytes` | `function` | `Stable` | Validates a `VOBJ v1` journal byte buffer's header checksum, contiguous sequence IDs, monotonic ticks, and FNV-1a chain. |

---

## `<vstd/map.h>`

- **Source:** [`vstd/include/vstd/map.h`](../../vstd/include/vstd/map.h)
- **Purpose:** Cache-aligned sorted parallel-array flat map (`vflat_map_def`) with deterministic binary-search lookup and zero pointer chasing.
- **Stability Tier:** Stable
- **Error Convention:** Tier 1 (total primitives): `vflat_map_insert_u64` returns `bool` (`false` when full); `vflat_map_find_u64` returns `_Nullable` `int32_t *` (`NULL` if absent).

### Usage Example (CI-Compiled)

```objc
#include <veriobjc_runtime.h>
#include <vstd/map.h>

vflat_map_def(PriceLevelMap8, uint64_t, int32_t, 8);

veriObjC(nolatency)
static int32_t query_price_level(uint64_t price_ticks) {
    PriceLevelMap8 levels;
    vflat_map_init(&levels);
    (void)vflat_map_insert_u64(&levels, 100ULL, 12);
    int32_t *lots = vflat_map_find_u64(&levels, price_ticks);
    return lots ? *lots : 0;
}
```

### Public Symbols

| Symbol | Kind | Tier | Description |
| :--- | :---: | :---: | :--- |
| `vflat_map_def` | `macro` | `Stable` | Defines a flat sorted associative map type storing up to `Cap` parallel `KeyType` and `ValType` entries inline. |
| `vflat_map_init` | `macro` | `Stable` | Resets `map_ptr` entry `count` to `0` and records its static capacity. |
| `vflat_map_insert_u64` | `macro` | `Stable` | Inserts or updates `(key_val, val_item)` in ascending key order, returning `false` when capacity is exhausted. |
| `vflat_map_find_u64` | `macro` | `Stable` | Binary-searches `map_ptr` for `key_val`, returning a `_Nullable` `int32_t *` to its value slot or `NULL` if absent. |

---

## `<vstd/pad.h>`

- **Source:** [`vstd/include/vstd/pad.h`](../../vstd/include/vstd/pad.h)
- **Purpose:** 64-byte cache-line alignment and false-sharing isolation primitives (`vcacheline_slot_def`, `veriobjc_partitioned`) checked by `VOBJC-MEM-030`.
- **Stability Tier:** Stable
- **Error Convention:** Tier 1 (total predicates): `vpad_is_cacheline_aligned` and `vpad_cacheline_stride_ok` are total functions returning `bool`.

### Usage Example (CI-Compiled)

```objc
#include <veriobjc_runtime.h>
#include <vstd/pad.h>

vcacheline_slot_def(WorkerHitsSlot, uint64_t);

struct veriobjc_partitioned WorkerCounterBank4 {
    WorkerHitsSlot lanes[4];
};

static bool bank_lane_aligned(const struct WorkerCounterBank4 *bank) {
    return vpad_is_cacheline_aligned(&bank->lanes[0]);
}
```

### Public Symbols

| Symbol | Kind | Tier | Description |
| :--- | :---: | :---: | :--- |
| `VERIOBJC_CACHELINE_BYTES` | `macro` | `Stable` | Hardware cache-line size in bytes (`64` by default; must be a power of two `>= 16`). |
| `valign_cacheline` | `macro` | `Stable` | Aligns a field or struct declaration to `VERIOBJC_CACHELINE_BYTES` (64 bytes). |
| `veriobjc_partitioned` | `macro` | `Stable` | Marks a cross-worker struct for compile-time false-sharing inspection (`VOBJC-MEM-030`, alias for `veriObjC(partitioned)`). |
| `vcacheline_slot_def` | `macro` | `Stable` | Wraps `InnerType` in a 64-byte-aligned, 64-byte-strided slot struct `.value` preventing cross-core false sharing. |
| `vpad_is_cacheline_aligned` | `function` | `Stable` | Returns `true` when `ptr` is non-`NULL` and aligned to `VERIOBJC_CACHELINE_BYTES`. |
| `vpad_cacheline_stride_ok` | `function` | `Stable` | Returns `true` when `elem_size` is a non-zero multiple of `VERIOBJC_CACHELINE_BYTES` and `elem_align >= VERIOBJC_CACHELINE_BYTES`. |

---

## `<vstd/partition.h>`

- **Source:** [`vstd/include/vstd/partition.h`](../../vstd/include/vstd/partition.h)
- **Purpose:** Skip-ahead counter PRNG (`vdet_rng_at`), disjoint worker index slicing, and cache-line-isolated `veriobjc_partitioned` output tables (`VOBJC-MEM-030`).
- **Stability Tier:** Stable
- **Error Convention:** Tier 2 (multi-failure slicing/serialization): `vpartition_compute_slice` and `vpartition_serialize_vobj` return `vpartition_status_t`; pure `vdet_rng_*` streams are total.

### Usage Example (CI-Compiled)

```objc
#include <veriobjc_runtime.h>
#include <vstd/partition.h>

vpartition_table_def(LaneSums2, uint64_t, 2);

static bool run_two_lane_partition(LaneSums2 *tbl) {
    for (uint32_t w = 0u; w < 2u; ++w) {
        struct vpartition_slice sl;
        if (vpartition_compute_slice(8u, 2u, w, &sl) != VPARTITION_OK) { return false; }
        uint64_t acc = 0ULL;
        for (uint32_t i = 0u; i < sl.item_count; ++i) {
            acc += (vdet_rng_at(42ULL, sl.start_index + i) & 0xFFULL);
        }
        tbl->lanes[w].value = acc;
    }
    return true;
}
```

### Public Symbols

| Symbol | Kind | Tier | Description |
| :--- | :---: | :---: | :--- |
| `vpartition_status_t` | `type` | `Stable` | Named status codes for worker slice calculation and canonical `VOBJ v1` partition table serialization. |
| `vpartition_slice` | `type` | `Stable` | Half-open `[start_index, start_index + item_count)` work assignment for a single partitioned worker. |
| `vdet_rng_at` | `function` | `Stable` | Pure `O(1)` SplitMix64 counter-based skip-ahead random sample for `(seed, global_idx)` with zero shared state. |
| `vdet_rng_worker_item` | `function` | `Stable` | Computes `vdet_rng_at` at `global_idx = worker_id * items_per_worker + local_idx` for fixed-stride worker loops. |
| `vpartition_compute_slice` | `function` | `Stable` | Deterministically partitions `[0, total_items)` across `num_workers` and writes `worker_id`'s slice into `*out_slice`. |
| `vpartition_table_def` | `macro` | `Stable` | Defines a `veriobjc_partitioned` output table with `NumWorkers` 64-byte cache-line-isolated `ResultType` lanes (`VOBJC-MEM-030`). |
| `vpartition_serialize_vobj` | `macro` | `Stable` | Gathers all worker lanes in canonical order `0 .. NumWorkers - 1` into a bit-exact `VOBJ v1` frame. |

---

## `<vstd/result.h>`

- **Source:** [`vstd/include/vstd/result.h`](../../vstd/include/vstd/result.h)
- **Purpose:** Flat value error unions (`vresult_def`) with CFG-enforced `.is_ok` branch dominance before `.value` reads (`VOBJC-MEM-014`).
- **Stability Tier:** Stable
- **Error Convention:** Tier 2 (typed error-union carrier): carries `{ bool is_ok; ValueType value; ErrType err; }` by value without exceptions (`VOBJC-DYN-014`).

### Usage Example (CI-Compiled)

```objc
#include <veriobjc_runtime.h>
#include <vstd/result.h>

vresult_def(QtyParseRes, uint32_t, uint32_t);

veriObjC(pure)
static uint32_t parse_nonzero_qty(uint32_t raw) {
    QtyParseRes r = (raw > 0u) ? vresult_ok(QtyParseRes, raw) : vresult_err(QtyParseRes, 1u);
    if (!vresult_is_ok(r)) {
        return 0u;
    }
    return vresult_unwrap_checked(r);
}
```

### Public Symbols

| Symbol | Kind | Tier | Description |
| :--- | :---: | :---: | :--- |
| `veriobjc_vresult` | `macro` | `Stable` | Attribute tag marking a custom struct with VeriObjC's CFG `.is_ok` dominance contract (`VOBJC-MEM-014`). |
| `vresult_def` | `macro` | `Stable` | Defines a flat typed result union `ResultName` with fields `.is_ok`, `.value` (`ValueType`), and `.err` (`ErrType`). |
| `vresult_ok` | `macro` | `Stable` | Constructs a successful `ResultName` value (`is_ok = true`, `.value = val`). |
| `vresult_err` | `macro` | `Stable` | Constructs a failed `ResultName` value (`is_ok = false`, `.err = err_val`). |
| `vresult_is_ok` | `macro` | `Stable` | Tests `res_val.is_ok` in a branch condition recognized by `VOBJC-MEM-014`'s CFG dominance pass. |
| `vresult_unwrap_checked` | `macro` | `Stable` | Reads `res_val.value` inside a branch dominated by `vresult_is_ok(res_val)` (`VOBJC-MEM-014`). |
| `vresult_unwrap_or` | `macro` | `Stable` | Returns `res_val.value` when `res_val.is_ok` holds, or `fallback_val` otherwise. |
| `vresult_unwrap_err_or` | `macro` | `Stable` | Returns `res_val.err` when `!res_val.is_ok`, or `fallback_err` when `res_val.is_ok` holds. |

---

## `<vstd/runloop.h>`

- **Source:** [`vstd/include/vstd/runloop.h`](../../vstd/include/vstd/runloop.h)
- **Purpose:** Deterministic step-based event loop (`vrunloop_def`) with `veriObjC(fn_effect(nolatency))` pollable callbacks (`VOBJC-META-015`) and direct SPSC/DMA/timer drain adapters.
- **Stability Tier:** Stable
- **Error Convention:** Tier 2 (multi-failure subsystem): registration, stepping, and drain adapters return `vrunloop_status_t` enforcing capacity, non-zero budget ceilings, and clock monotonicity.

### Usage Example (CI-Compiled)

```objc
#include <veriobjc_runtime.h>
#include <vstd/runloop.h>

vrunloop_def(SteadyLoop2, 2, 16);

veriObjC(nolatency)
static uint32_t poll_one_unit(void *ctx, vticks now, uint32_t budget) {
    (void)ctx; (void)now;
    return (budget > 0u) ? 1u : 0u;
}

static uint32_t run_single_step(SteadyLoop2 *loop) {
    struct vrunloop_step_result trace;
    vrunloop_init(loop, (vticks){ .raw = 100ULL });
    if (vrunloop_register(loop, poll_one_unit, NULL, 4u, NULL) != VRUNLOOP_OK) { return 0u; }
    if (vrunloop_step(loop, (vticks){ .raw = 101ULL }, &trace) != VRUNLOOP_OK) { return 0u; }
    return trace.total_work;
}
```

### Public Symbols

| Symbol | Kind | Tier | Description |
| :--- | :---: | :---: | :--- |
| `VRUNLOOP_MAX_POLLABLES_TRACE` | `macro` | `Stable` | Maximum number of pollable slots (`32`) supported by `vrunloop_def` and `vrunloop_step_result` traces. |
| `VRUNLOOP_LMAX_CAP` | `macro` | `Stable` | Upper ceiling (`4096`) on per-pollable work budget per `vrunloop_step` invocation. |
| `vrunloop_status_t` | `type` | `Stable` | Named status codes for runloop registration, stepping, budget validation, and monotonic clock checks. |
| `vrunloop_drain_spsc` | `macro` | `Stable` | Drains up to `max_items` (`1..VRUNLOOP_LMAX_CAP`) from SPSC channel `chan_ptr` without function-pointer indirection. |
| `vrunloop_drain_dma_ring` | `macro` | `Stable` | Drains up to `max_frames` (`1..VRUNLOOP_LMAX_CAP`) from DMA ring `ring_ptr` into strided buffer `out_frames_ptr`. |
| `vrunloop_poll_timers` | `macro` | `Stable` | Advances timing wheel `wheel_ptr` to `now` and collects up to `max_expired` fired timer slot IDs. |
| `vrunloop_poll_fn` | `type` | `Stable` | Effect-qualified (`veriObjC(fn_effect(nolatency))`) pollable callback signature checked by `VOBJC-META-015`. |
| `vrunloop_pollable` | `type` | `Stable` | Registered pollable descriptor pairing `poll_fn`, opaque `ctx`, and per-step `budget`. |
| `vrunloop_core` | `type` | `Stable` | Runloop header state tracking monotonic `now`, `step_seq`, and static pollable/work bounds. |
| `vrunloop_step_result` | `type` | `Stable` | Per-step telemetry snapshot recording `tick`, `step_seq`, `total_work`, and `per_pollable_work[]`. |
| `vrunloop_def` | `macro` | `Stable` | Defines a fixed-capacity runloop engine type supporting up to `MaxPollables` (`<= 32`) and `MaxWorkPerPollable` (`<= 4096`). |
| `vrunloop_init` | `macro` | `Stable` | Initializes `loop_ptr` at monotonic floor `start_ticks` with zero registered pollables. |
| `vrunloop_register` | `macro` | `Stable` | Appends `@nolatency` callback `poll_fn` with per-step `budget` into `loop_ptr`, returning `vrunloop_status_t`. |
| `vrunloop_step` | `macro` | `Stable` | Executes one bounded deterministic poll cycle across all registered pollables at `now` and writes `*out_trace_ptr`. |

---

## `<vstd/runloop_sealed.h>`

- **Source:** [`vstd/include/vstd/runloop_sealed.h`](../../vstd/include/vstd/runloop_sealed.h)
- **Purpose:** Closed-world `@sealed` object runloop generator (`vrunloop_sealed_def`) dispatching `-[BaseClass poll:budget:]` via static 16-bit `type_tag` switches with zero `void *ctx` callbacks.
- **Stability Tier:** Experimental
- **Error Convention:** Tier 2 (multi-failure `vresult` subsystem): `poll:budget:` returns `vrunloop_poll_result_t` and `stepAt:trace:` returns `vrunloop_sealed_step_result_t` checked by `VOBJC-MEM-014`.

### Usage Example (CI-Compiled)

```objc
#include <veriobjc_runtime.h>
#include <vstd/runloop_sealed.h>

__attribute__((objc_root_class))
veriObjC(sealed)
@interface DemoPollable
- (vrunloop_poll_result_t)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency);
@end
@implementation DemoPollable
- (vrunloop_poll_result_t)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency) {
    (void)now;
    return vresult_ok(vrunloop_poll_result_t, (budget > 0u) ? 1u : 0u);
}
@end

vrunloop_sealed_def(DemoSealedLoop2, DemoPollable, 2)
```

### Public Symbols

| Symbol | Kind | Tier | Description |
| :--- | :---: | :---: | :--- |
| `VRUNLOOP_SEALED_ERR_INVALID_STATE` | `macro` | `Experimental` | Error code (`1`) returned in `vrunloop_sealed_step_result_t` when runloop state is invalid. |
| `VRUNLOOP_SEALED_ERR_CLOCK_REGRESSION` | `macro` | `Experimental` | Error code (`3`) returned in `vrunloop_sealed_step_result_t` when `now < last_step_tick`. |
| `VRUNLOOP_SEALED_ERR_BUDGET_EXCEEDED` | `macro` | `Experimental` | Error code (`4`) returned in `vrunloop_sealed_step_result_t` when a pollable reports `work > budget`. |
| `vrunloop_poll_result_t` | `function` | `Experimental` | `vresult` type (`uint32_t` work count or `uint32_t` error code) returned by `-[BaseClass poll:budget:]`. |
| `vrunloop_sealed_step_result_t` | `function` | `Experimental` | `vresult` type (`uint32_t` total work or `VRUNLOOP_SEALED_ERR_*` code) returned by `-[Name stepAt:trace:]`. |
| `vrunloop_sealed_decl` | `macro` | `Experimental` | Declares the `@interface` of a `@sealed, final` object runloop `Name` over `BaseClass` with capacity `N` (header half for multi-TU builds). |
| `vrunloop_sealed_impl` | `macro` | `Experimental` | Emits the `@implementation` of a `@sealed, final` object runloop `Name` declared by `vrunloop_sealed_decl` (`.m` half for multi-TU builds). |
| `vrunloop_sealed_def` | `macro` | `Experimental` | Single-TU convenience macro emitting both `vrunloop_sealed_decl(Name, BaseClass, N)` and `vrunloop_sealed_impl(Name, BaseClass, N)`. |

---

## `<vstd/simd.h>`

- **Source:** [`vstd/include/vstd/simd.h`](../../vstd/include/vstd/simd.h)
- **Purpose:** Portable 4-lane `int32_t` SIMD vector operations (`vsimd_i32x4`) replacing banned vendor intrinsics in `@nolatency` code (`VOBJC-MEM-023`).
- **Stability Tier:** Stable
- **Error Convention:** Tier 1 (total value operations): all `vsimd_*` operations are total (`vsimd_load_i32x4(NULL)` returns a zero vector; `vsimd_store_i32x4(NULL, ...)` is a safe no-op).

### Usage Example (CI-Compiled)

```objc
#include <veriobjc_runtime.h>
#include <vstd/simd.h>

veriObjC(nolatency)
static int32_t sum_clamped_quad(const int32_t a[4], const int32_t b[4]) {
    vsimd_i32x4 va = vsimd_load_i32x4(a);
    vsimd_i32x4 vb = vsimd_load_i32x4(b);
    return vsimd_reduce_add_i32x4(vsimd_add_i32x4(va, vb));
}
```

### Public Symbols

| Symbol | Kind | Tier | Description |
| :--- | :---: | :---: | :--- |
| `vsimd_i32x4` | `type` | `Stable` | 16-byte-aligned flat 4-lane 32-bit signed integer SIMD vector value. |
| `vsimd_load_i32x4` | `function` | `Stable` | Loads 4 contiguous `int32_t` values from `src4` (or returns `{0, 0, 0, 0}` if `src4` is `NULL`). |
| `vsimd_store_i32x4` | `function` | `Stable` | Stores the 4 lanes of `v` into `dst4` (no-op if `dst4` is `NULL`). |
| `vsimd_add_i32x4` | `function` | `Stable` | Lane-wise 4-wide signed 32-bit integer addition (`a + b`). |
| `vsimd_mul_i32x4` | `function` | `Stable` | Lane-wise 4-wide signed 32-bit integer multiplication (`a * b`). |
| `vsimd_select_gt_i32x4` | `function` | `Stable` | Branchless lane-wise mux selecting `on_true[i]` where `cmp_lhs[i] > cmp_rhs[i]`, else `on_false[i]`. |
| `vsimd_reduce_add_i32x4` | `function` | `Stable` | Horizontally sums all 4 lanes of `v` in balanced tree order `(v0 + v1) + (v2 + v3)`. |

---

## `<vstd/span.h>`

- **Source:** [`vstd/include/vstd/span.h`](../../vstd/include/vstd/span.h)
- **Purpose:** Non-owning bounds-checked contiguous slice views (`vspan_def`) tracked by VeriObjC's scope-escape analysis (`VOBJC-MEM-001`, `VOBJC-MEM-028`).
- **Stability Tier:** Stable
- **Error Convention:** Tier 1 (total primitives): `vspan_at` returns a `_Nullable` element pointer (`NULL` when out of bounds); `vspan_subspan` clamps to an empty slice when `offset >= len`.

### Usage Example (CI-Compiled)

```objc
#include <veriobjc_runtime.h>
#include <vstd/span.h>

vspan_def(ConstByteSpan, const uint8_t);

veriObjC(pure)
static uint32_t sum_first_two(void) {
    const uint8_t wire[4] = { 10u, 20u, 30u, 40u };
    ConstByteSpan full = vspan_from_array(ConstByteSpan, wire);
    ConstByteSpan head = vspan_subspan(ConstByteSpan, full, 0u, 2u);
    const uint8_t *a = vspan_at(&head, 0u);
    const uint8_t *b = vspan_at(&head, 1u);
    return (a && b) ? ((uint32_t)*a + (uint32_t)*b) : 0u;
}
```

### Public Symbols

| Symbol | Kind | Tier | Description |
| :--- | :---: | :---: | :--- |
| `vspan_def` | `macro` | `Stable` | Defines a typed non-owning contiguous slice struct `{ ElemType *data; size_t len; }`. |
| `vspan_init` | `macro` | `Stable` | Initializes `*span_ptr` to point at `(ptr, count)` (or `(NULL, 0)` when `ptr` is `NULL`). |
| `vspan_from_array` | `macro` | `Stable` | Constructs a `SpanName` slice covering fixed-size C array `arr` without pointer-decay length loss. |
| `vspan_at` | `macro` | `Stable` | Returns a `_Nullable` pointer to element `idx` of `span_ptr`, or `NULL` when `idx >= len`. |
| `vspan_subspan` | `macro` | `Stable` | Returns a clamped sub-slice of `span_val` starting at `offset` with at most `count` elements. |

---

## `<vstd/stack.h>`

- **Source:** [`vstd/include/vstd/stack.h`](../../vstd/include/vstd/stack.h)
- **Purpose:** Grow-only contiguous arena arrays (`vstack_array_def`) bumping directly on a `veriobjc_stack` (`VOBJC-MEM-015` enforces one active array per arena).
- **Stability Tier:** Stable
- **Error Convention:** Tier 1 (total primitives): `vstack_array_push` and `vstack_array_at` return `_Nullable` element pointers (`NULL` on arena exhaustion or out-of-bounds index).

### Usage Example (CI-Compiled)

```objc
#include <veriobjc_runtime.h>
#include <vstd/stack.h>

vstack_array_def(ScratchInts, int32_t);

static int32_t sum_arena_ints(struct veriobjc_stack *arena) {
    VERIOBJC_SCOPED_STACK(arena);
    ScratchInts xs;
    vstack_array_init(&xs, arena);
    if (!vstack_array_push(&xs, 15) || !vstack_array_push(&xs, 27)) {
        return 0;
    }
    int32_t *a = vstack_array_at(&xs, 0u);
    int32_t *b = vstack_array_at(&xs, 1u);
    return (a && b) ? (*a + *b) : 0;
}
```

### Public Symbols

| Symbol | Kind | Tier | Description |
| :--- | :---: | :---: | :--- |
| `vstack_array_def` | `macro` | `Stable` | Defines a grow-only arena-backed array handle type (`VOBJC-MEM-015` forbids two concurrent arrays on one stack). |
| `vstack_array_init` | `macro` | `Stable` | Binds `arr_ptr` to the current top of `stack_ptr` with `count = 0`. |
| `vstack_array_push` | `macro` | `Stable` | Bumps `stack_ptr->top` to append `val` without moving prior elements, returning a `_Nullable` slot pointer (`NULL` on OOM). |
| `vstack_array_at` | `macro` | `Stable` | Returns a `_Nullable` pointer to element `idx` in `arr_ptr`, or `NULL` when `idx >= count`. |

---

## `<vstd/stream.h>`

- **Source:** [`vstd/include/vstd/stream.h`](../../vstd/include/vstd/stream.h)
- **Purpose:** Fixed-width bit wires (`vbits_def`), static-lane hardware streams (`vstream_def`), 1-cycle token shift registers, and `ContextCap`-bounded KV arenas (`VOBJC-HW-001`, `VOBJC-HW-002`).
- **Stability Tier:** Experimental
- **Error Convention:** Tier 1 (total primitives): `vstream_kv_append` returns `bool` (`false` if `token_idx >= ContextCap`); `vstream_kv_at` returns `_Nullable` `const int32_t *` (`NULL` if out of bounds).

### Usage Example (CI-Compiled)

```objc
#include <veriobjc_runtime.h>
#include <vstd/stream.h>

vstream_token_shift_def(Shift4, int32_t, 4);
vstream_kv_arena_def(KvArena8, int32_t, 2, 8);

static int32_t step_and_store_kv(void) {
    Shift4 sh;
    vstream_token_shift_init(&sh);
    int32_t cur[4] = { 10, 20, 30, 40 }, mixed[4] = { 0, 0, 0, 0 };
    vstream_token_shift_step(&sh, cur, mixed);
    KvArena8 kv;
    vstream_kv_arena_init(&kv);
    int32_t pair[2] = { mixed[2], mixed[3] };
    if (!vstream_kv_append(&kv, 0u, pair)) { return 0; }
    const int32_t *hit = vstream_kv_at(&kv, 0u);
    return hit ? hit[0] : 0;
}
```

### Public Symbols

| Symbol | Kind | Tier | Description |
| :--- | :---: | :---: | :--- |
| `vbits_def` | `macro` | `Experimental` | Defines a flat `Width`-bit masked hardware wire struct `BitsName`. |
| `vbits_make` | `macro` | `Experimental` | Constructs a `BitsName` value masked to its lower `Width` bits. |
| `vstream_def` | `macro` | `Experimental` | Defines a flat `Lanes`-wide stream struct `StreamName` width-checked by `vstream_zip` (`VOBJC-HW-001`). |
| `vstream_token_shift_def` | `macro` | `Experimental` | Defines a 1-cycle token-shift delay register of width `Dim` mixing prior lower-half and current upper-half lanes. |
| `vstream_token_shift_init` | `macro` | `Experimental` | Zeroes the delayed token register in `shift_ptr`. |
| `vstream_token_shift_step` | `macro` | `Experimental` | Mixes the lower half of `shift_ptr->prev_token` with the upper half of `curr_arr` into `out_arr`, then latches `curr_arr`. |
| `vstream_kv_arena_def` | `macro` | `Experimental` | Defines a flat pre-banked KV cache arena with static `ContextCap` enforced at compile time (`VOBJC-HW-002`). |
| `vstream_kv_arena_init` | `macro` | `Experimental` | Resets `arena_ptr` token `count` to `0` and binds its static `context_cap` and `head_dim`. |
| `vstream_kv_append` | `macro` | `Experimental` | Stores `kv_ptr` at `token_idx` in `arena_ptr`, returning `false` if `token_idx >= context_cap` (`VOBJC-HW-002`). |
| `vstream_kv_at` | `macro` | `Experimental` | Returns a `_Nullable` `const int32_t *` to the `HeadDim` vector stored at `token_idx`, or `NULL` if unwritten. |

---

## `<vstd/string.h>`

- **Source:** [`vstd/include/vstd/string.h`](../../vstd/include/vstd/string.h)
- **Purpose:** Non-allocating immutable string slices (`struct vstring_view`) and fixed-capacity inline text buffers (`vfixed_string_def`).
- **Stability Tier:** Stable
- **Error Convention:** Tier 1 (total primitives): `vfixed_string_copy` returns `bool` (`false` if `src.len > Cap`); view accessors clamp safely (`'\0'` or empty view).

### Usage Example (CI-Compiled)

```objc
#include <veriobjc_runtime.h>
#include <vstd/string.h>

vfixed_string_def(SymbolBuf8, 8);

veriObjC(pure)
static bool copy_and_check_prefix(void) {
    SymbolBuf8 sym;
    vfixed_string_init(&sym);
    if (!vfixed_string_copy(&sym, vstring_view_FromLiteral("BTCUSD"))) {
        return false;
    }
    return vstring_view_starts_with(vfixed_string_view(&sym), vstring_view_FromLiteral("BTC"));
}
```

### Public Symbols

| Symbol | Kind | Tier | Description |
| :--- | :---: | :---: | :--- |
| `vstring_view` | `type` | `Stable` | Non-owning immutable byte/character slice `{ const char *data; size_t len; }`. |
| `vstring_view_empty` | `type` | `Stable` | Returns a zero-length `struct vstring_view` pointing to `""`. |
| `vstring_view_init` | `type` | `Stable` | Constructs a `struct vstring_view` over `(data, len)` (or returns an empty view if `data` is `NULL`). |
| `vstring_view_from_cstr` | `type` | `Stable` | Constructs a `struct vstring_view` by scanning NUL-terminated `cstr` (returns empty view if `NULL`). |
| `vstring_view_FromLiteral` | `macro` | `Stable` | Constructs a `struct vstring_view` from a C string literal in `O(1)` using `sizeof(lit) - 1`. |
| `vstring_view_is_empty` | `type` | `Stable` | Returns `true` when `v.len == 0`. |
| `vstring_view_at` | `type` | `Stable` | Returns character `idx` of `v`, or `'\0'` when `v.data` is `NULL` or `idx >= v.len`. |
| `vstring_view_slice` | `type` | `Stable` | Returns a clamped substring slice of `v` starting at `offset` of at most `count` bytes. |
| `vstring_view_eq` | `type` | `Stable` | Returns `true` when `a` and `b` have identical lengths and byte contents. |
| `vstring_view_starts_with` | `type` | `Stable` | Returns `true` when `v` begins with `prefix`. |
| `vfixed_string_def` | `macro` | `Stable` | Defines a fixed-capacity inline character buffer struct `Name` holding up to `Cap` bytes without heap allocation. |
| `vfixed_string_init` | `macro` | `Stable` | Zeroes `fs_ptr->buf` and resets `fs_ptr->len` to `0`. |
| `vfixed_string_copy` | `macro` | `Stable` | Copies `view_val` into `fs_ptr`, returning `false` without truncating if `view_val.len > sizeof(fs_ptr->buf)`. |
| `vfixed_string_view` | `macro` | `Stable` | Borrows `fs_ptr` as an immutable `struct vstring_view`. |

---

## `<vstd/strong.h>`

- **Source:** [`vstd/include/vstd/strong.h`](../../vstd/include/vstd/strong.h)
- **Purpose:** Zero-cost nominal single-field newtype wrappers (`vstrong_def` in `rt/` + `vstrong_make`/`vstrong_eq`/`vstrong_lt`) preventing accidental unit/ID mixing (`VOBJC-MEM-026`).
- **Stability Tier:** Stable
- **Error Convention:** Tier 1 (total value operations): construction, unwrap, and same-type comparisons are total zero-overhead value expressions.

### Usage Example (CI-Compiled)

```objc
#include <veriobjc_runtime.h>
#include <vstd/strong.h>

vstrong_def(OrderId, uint64_t);

veriObjC(pure)
static bool order_precedes(uint64_t a_raw, uint64_t b_raw) {
    OrderId a = vstrong_make(OrderId, a_raw);
    OrderId b = vstrong_make(OrderId, b_raw);
    return vstrong_lt(a, b) && !vstrong_eq(a, b);
}
```

### Public Symbols

| Symbol | Kind | Tier | Description |
| :--- | :---: | :---: | :--- |
| `vstrong_make` | `macro` | `Stable` | Wraps scalar `val` in nominal strong type `StrongType` (`{ .raw = val }`). |
| `vstrong_unwrap` | `macro` | `Stable` | Extracts the underlying `.raw` scalar from nominal wrapper `strong_val`. |
| `vstrong_eq` | `macro` | `Stable` | Compares two lvalues `a` and `b` of the same nominal `StrongType` for equality (rejecting cross-type mixing at compile time). |
| `vstrong_lt` | `macro` | `Stable` | Compares two lvalues `a` and `b` of the same nominal `StrongType` with `<` (rejecting cross-type mixing at compile time). |

---

## `<vstd/ternary.h>`

- **Source:** [`vstd/include/vstd/ternary.h`](../../vstd/include/vstd/ternary.h)
- **Purpose:** Packed 2-bit ternary (`{-1, 0, +1}`) weight codecs and zero-DSP round-half-up software fallback kernels (`VOBJC-HW-003`).
- **Stability Tier:** Experimental
- **Error Convention:** Tier 1 (total math kernels + boolean tape validator): arithmetic kernels are total `0`-DSP functions; `vternary_verify_weights_from_bytes` returns `bool` (`false` on bad frame or `0b11` weight code).

### Usage Example (CI-Compiled)

```objc
#include <veriobjc_runtime.h>
#include <vstd/ternary.h>

veriObjC(hw_kernel)
static int32_t eval_four_lane_ternary(void) {
    const int32_t acts[4] = { 12, 8, 5, 4 };
    uint8_t packed = vternary_pack4(VTERNARY_POS_ONE, VTERNARY_NEG_ONE, VTERNARY_ZERO, VTERNARY_POS_ONE);
    int32_t dot = vternary_dot_packed(acts, &packed, 1u);
    return vternary_rmsnorm_shift(vternary_glu_mux_gate(dot, 1), 1u);
}
```

### Public Symbols

| Symbol | Kind | Tier | Description |
| :--- | :---: | :---: | :--- |
| `vternary_code` | `type` | `Experimental` | 2-bit ternary weight encoding (`0b00=0`, `0b01=+1`, `0b10=-1`, `0b11=invalid`). |
| `vternary_pack4` | `function` | `Experimental` | Packs four 2-bit ternary weight codes (`w0`..`w3`) into a single byte (`w0` in bits `[1:0]`). |
| `vternary_unpack_at` | `function` | `Experimental` | Extracts 2-bit ternary lane `lane & 3` from `packed_byte`. |
| `vternary_select` | `function` | `Experimental` | Selects `+act`, `-act`, or `0` from 2-bit ternary `code` without hardware multipliers (`0` DSPs). |
| `vternary_dot_packed` | `function` | `Experimental` | Computes a multiplier-free dot product over `4 * num_packed_bytes` activations and packed 2-bit weights. |
| `vternary_verify_weights_from_bytes` | `function` | `Experimental` | Validates a `VOBJ v1` weight snapshot frame and rejects any `0b11` (`VTERNARY_INVALID`) 2-bit code. |
| `vternary_glu_mux_gate` | `function` | `Experimental` | Combinational 0-DSP GLU sign-mux gate returning `main_val` when `gate_sign > 0`, else `0`. |
| `vternary_round_shift_right` | `function` | `Experimental` | Performs deterministic round-half-up arithmetic right shift by `shift & 31` bits (`0` DSPs). |
| `vternary_rmsnorm_shift` | `function` | `Experimental` | Shift-only power-of-two RMSNorm scaling using round-half-up arithmetic right shift (`0` DSPs). |
| `veriobjc_ternary_dot_512` | `function` | `Experimental` | Pure-CPU 512-lane (`128` packed bytes) multiplier-free ternary dot product with round-half-up shift. |

---

## `<vstd/timer.h>`

- **Source:** [`vstd/include/vstd/timer.h`](../../vstd/include/vstd/timer.h)
- **Purpose:** Power-of-two radix hierarchical timing wheels (`vtimer_wheel_def`), `vticks` deadlines, and bounded `@nolatency` spin waits (`vtimer_spin_until`).
- **Stability Tier:** Stable
- **Error Convention:** Tier 2 (multi-failure subsystem): schedule, advance, cancel, and spin return `vtimer_status_t` (`VTIMER_OK`, `VTIMER_OK_PARTIAL`, `VTIMER_ERR_*`); `vdeadline_*` value helpers are total.

### Usage Example (CI-Compiled)

```objc
#include <veriobjc_runtime.h>
#include <vstd/timer.h>

vtimer_wheel_def(OrderTtlWheel, 4, 2, 8);

veriObjC(nolatency)
static uint32_t schedule_and_fire_one(OrderTtlWheel *wheel) {
    uint32_t expired[4] = { 0u }, count = 0u;
    vticks t0 = { .raw = 100ULL };
    vtimer_wheel_init(wheel, t0);
    if (vtimer_wheel_schedule(wheel, 0u, vdeadline_after(t0, (vticks){ .raw = 5ULL })) != VTIMER_OK) {
        return 0u;
    }
    if (vtimer_wheel_advance(wheel, (vticks){ .raw = 105ULL }, expired, 4u, &count) != VTIMER_OK) {
        return 0u;
    }
    return count;
}
```

### Public Symbols

| Symbol | Kind | Tier | Description |
| :--- | :---: | :---: | :--- |
| `vtimer_status_t` | `type` | `Stable` | Named status codes for timer wheel scheduling, cascading advance, cancellation, and bounded deadline spins. |
| `vdeadline` | `type` | `Stable` | Nominal deadline value wrapping a future `vticks` expiry point. |
| `vdeadline_after` | `function` | `Stable` | Computes saturating deadline `now + delta` in the `vticks` domain (`UINT64_MAX` on unsigned overflow). |
| `vdeadline_expired` | `function` | `Stable` | Returns `true` when `now.raw >= d.expiry.raw`. |
| `VTIMER_BUCKET_EMPTY` | `macro` | `Stable` | Sentinel index (`UINT32_MAX`) marking the end of an intrusive timer-bucket chain. |
| `vtimer_entry` | `type` | `Stable` | Flat intrusive timer slot record storing `deadline`, `next_in_bucket`, `bucket_idx`, and `active` flag. |
| `vtimer_wheel_core` | `type` | `Stable` | Flat timing-wheel header metadata storing current `now`, `active_count`, radix geometry, and tick `horizon`. |
| `vtimer_wheel_def` | `macro` | `Stable` | Defines a pointer-free radix-`2^BitsPerLevel` hierarchical timing wheel with `NumLevels` levels and `MaxTimers` slots. |
| `vtimer_wheel_init` | `macro` | `Stable` | Initializes all buckets and `MaxTimers` entries of `wheel_ptr` at monotonic floor `start_ticks`. |
| `vtimer_wheel_schedule` | `macro` | `Stable` | Schedules inactive timer `slot_id` at future deadline `dl` using branchless bit-shift/mask bucket selection. |
| `vtimer_wheel_advance` | `macro` | `Stable` | Advances `wheel_ptr` monotonically to `new_now`, cascading higher levels and writing due slot IDs into `out_ids`. |
| `vtimer_wheel_cancel` | `macro` | `Stable` | Cancels active timer `slot_id` in `wheel_ptr`, returning `VTIMER_ERR_INVALID_ARG` if out of range or inactive. |
| `vtimer_tick_source_fn` | `type` | `Stable` | Effect-qualified (`veriObjC(fn_effect(nolatency))`) tick-source callback signature for `vtimer_spin_until`. |
| `vtimer_spin_until` | `function` | `Stable` | Spins up to `max_polls` reads of `poll_fn(poll_ctx)` until `dl` expires or returns `VTIMER_ERR_SPIN_BUDGET_EXHAUSTED`. |

---

## `<vstd/variant.h>`

- **Source:** [`vstd/include/vstd/variant.h`](../../vstd/include/vstd/variant.h)
- **Purpose:** Closed algebraic tagged unions (`vvariant_def`) with compile-time exhaustive `vmatch` dispatch (`VOBJC-META-009`).
- **Stability Tier:** Stable
- **Error Convention:** Tier 1 (total value sum types): `vvariant_make` and `vvariant_tag` are total value operations; `vmatch` enforces compile-time tag exhaustiveness (`VOBJC-META-009`).

### Usage Example (CI-Compiled)

```objc
#include <veriobjc_runtime.h>
#include <vstd/variant.h>

typedef enum : uint32_t { EVT_ADD = 0u, EVT_CANCEL = 1u } OrderTag;
vvariant_def(OrderEvent, OrderTag, { uint32_t add_qty; uint32_t cancel_id; });

veriObjC(pure)
static uint32_t inspect_event_qty(void) {
    OrderEvent ev = vvariant_make(OrderEvent, EVT_ADD, add_qty, 25u);
    vmatch(ev) {
        case EVT_ADD:    return ev.payload.add_qty;
        case EVT_CANCEL: return 0u;
    }
    return 0u;
}
```

### Public Symbols

| Symbol | Kind | Tier | Description |
| :--- | :---: | :---: | :--- |
| `vvariant_def` | `macro` | `Stable` | Defines a flat tagged-union struct `VariantName` pairing `TagEnumType tag` with inline `union UnionBody payload`. |
| `vvariant_make` | `macro` | `Stable` | Constructs a `VariantName` value initialized with discriminant `tag_val` and union arm `.field_name = field_val`. |
| `vvariant_tag` | `macro` | `Stable` | Reads the discriminant tag of `var_val` for `vmatch` dispatch. |
| `vmatch` | `macro` | `Stable` | Opens an exhaustiveness-checked `switch` over `var_val`'s `TagEnumType` discriminant (`VOBJC-META-009`). |

---

## `<vstd/vector.h>`

- **Source:** [`vstd/include/vstd/vector.h`](../../vstd/include/vstd/vector.h)
- **Purpose:** Inline fixed-capacity contiguous vector containers (`vvector_def`) with compile-time push-bound checking (`VOBJC-MEM-016`) and zero-copy in-place slot construction.
- **Stability Tier:** Stable (vvector_def=Experimental; VVector_decl=Stable deprecated alias; VVector<T : VVectorItem *>=Stable vgeneric constraint showcase)
- **Error Convention:** Tier 1 (total primitives): `vvector_push` and `vvector_push_inplace` return `bool` (`false` when full or null); `vvector_at` returns a `_Nullable` element pointer (`NULL` when out of bounds).

### Usage Example (CI-Compiled)

```objc
#include <veriobjc_runtime.h>
#include <vstd/vector.h>

vvector_def(PriceVec4, int32_t, 4);

veriObjC(nolatency)
static int32_t sum_two_prices(int32_t p0, int32_t p1) {
    PriceVec4 prices;
    vvector_init(&prices);
    if (!vvector_push(&prices, p0) || !vvector_push(&prices, p1)) {
        return 0;
    }
    int32_t *a = vvector_at(&prices, 0u);
    int32_t *b = vvector_at(&prices, 1u);
    return (a && b) ? (*a + *b) : 0;
}
```

### Public Symbols

| Symbol | Kind | Tier | Description |
| :--- | :---: | :---: | :--- |
| `vvector_def` | `macro` | `Experimental` | Canonical macro defining an inline fixed-capacity vector type (`vvector_def(TypeName, ElemType, Cap)` or 2-arg `vvector_def(ElemIdent, Cap)`). |
| `VVector_decl` | `macro` | `Stable` | Deprecated Stable alias for `vvector_def(...)` (scheduled for retirement at the first tagged release). |
| `VVector` | `macro` | `Stable` | Names the struct tag declared by 2-argument `vvector_def(ElemIdent, Cap)` / `VVector_decl(ElemIdent, Cap)`. |
| `vinterface_by_value` | `macro` | `Stable` | Wraps a `veriObjC(flat, sealed, final)` Objective-C interface for stack/return-by-value storage (`VOBJC-MEM-017`). |
| `vvector_init` | `macro` | `Stable` | Resets vector `count` to `0` and binds `cap` to its static inline buffer capacity. |
| `vvector_push` | `macro` | `Stable` | Appends `val` directly into the next inline slot, returning `false` when full (`VOBJC-MEM-016` checks static bounds). |
| `vvector_push_inplace` | `macro` | `Stable` | Reserves the next inline slot and invokes `builder_fn(slot_ptr, arg_val)` in place without intermediate copies. |
| `vvector_at` | `macro` | `Stable` | Returns a `_Nullable` pointer to element `idx`, or `NULL` when `vec_ptr` is null or `idx >= count`. |
| `vvector_len` | `macro` | `Stable` | Returns the current number of initialized elements in `vec_ptr` (`0` if null). |
| `vvector_cap` | `macro` | `Stable` | Returns the static element capacity of `vec_ptr` (`0` if null). |
| `VVECTOR_GENERIC_CAPACITY` | `macro` | `Stable` | Fixed capacity (`4`) of the `VVector<T : VVectorItem *>` `vgeneric` constraint showcase class. |
| `VVectorItem` | `interface` | `Stable` | Sealed marker base class bounding `VVector<T : VVectorItem *>` type arguments (`VOBJC-META-002`); prefer `vvector_def` for general containers. |
