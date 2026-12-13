# 🚫 VeriObjC Ban Registry & Valid-ObjC Rejection Corpus

Two artifacts, both CI gates:

1. **The Ban Registry** — the single source of truth for every construct VeriObjC rejects, each mapped to its exact diagnostic and enforcement test.
2. **The Rejection Corpus** — files of *perfectly valid stock Objective-C* that VeriObjC must refuse to compile.

**The principle: a ban that isn't tested isn't a ban.** And a negative test that doesn't compile under stock Clang proves nothing about Objective-C compatibility — so every corpus file is dual-direction gated: clean under plain Clang 23, rejected under the plugin.

> **Machine-Readable Normative Registry (`74` Check Descriptors):** The authoritative, CI-enforced (`diag_registry_tests`) descriptor database is [`docs/spec/dialect-v0/checks.json`](./spec/dialect-v0/checks.json), rendered automatically in [`docs/spec/dialect-v0/generated-checks-table.md`](./spec/dialect-v0/generated-checks-table.md). All user-facing annotations use canonical `veriObjC(...)` syntax (`VOBJC-META-013`).

---

## 📛 1. Ban Registry

### A. Dynamic Runtime Features

| Banned construct | Valid ObjC? | Diagnostic (key phrase) | VeriObjC replacement | Test |
| :--- | :--- | :--- | :--- | :--- |
| `id` in any declaration | Yes | "Banned use of generic 'id' type" | Sealed protocols, concrete nominal types | `test_banned_id.m` (+ field/param) ✓ |
| `NSObject` inheritance | Yes | "Banned inheritance from 'NSObject'" | `@owned` freestanding classes | `test_banned_nsobject.m` ✓ |
| Untyped / dynamic receiver messaging | Yes | "Dynamic message dispatch requires an explicitly typed receiver" | Nominal devirtualization | `test_banned_untyped_msg.m` ✓ |
| Messaging nil on unproven pointers | Yes (returns nil) | "Banned nil messaging on unproven pointer" | `vvariant` for absence; proven-null via contracts | `test_banned_nil_msg.m` ✓ |
| Runtime reflection (`NSClassFromString`, `objc_getClass`, `class_copyMethodList`) | Yes | "Banned Apple runtime reflection" | `@reflect()` at compile time | `test_banned_reflection.m` ✓ |
| Method swizzling (`method_exchangeImplementations`) | Yes | "Banned runtime method surgery" | None — method tables are immutable and link-time hashed | `test_banned_swizzling.m` ✓ |
| Categories | Yes | "Banned categories" | Method overloads + sealed protocols | `test_banned_category.m` ✓ |
| KVC / KVO (`setValue:forKey:`, `addObserver:`) | Yes | "Banned key-value coding/observation" | `@reflect` offsets; `vweak` observation | `test_banned_kvc.m` ✓ |
| `@dynamic` properties / dynamic method resolution | Yes | "Banned dynamic property synthesis" | Checked, packed `@owned` ivars | `test_banned_dynamic_prop.m` ✓ |
| `performSelector:` / `performSelector:afterDelay:` | Yes | "Banned deferred dynamic dispatch" | Direct calls; static task DAG | `test_banned_perform_selector.m` ✓ |
| Lightweight generics (`NSArray<NSString *>`) | Yes | "Banned erased generic hints" | Real constrained `vgeneric` | `test_banned_nsarray_generics.m` ✓ |
| Runtime thread spawn (`NSThread`, `dispatch_async`, GCD) | Yes | "Banned runtime scheduling on constrained paths" | Static topology; `vasync` fixed DAGs (`@cold`-only escape) | `test_banned_runtime_spawn.m` ✓ |
| `@try` / `@catch` / `@finally` (unwinding) | Yes | "Banned exception unwinding" | `return err from f` (hidden flag, no unwinder) | `test_banned_try_catch.m` ✓ |
| Open-world class inheritance without `@sealed` | Yes | "Polymorphic class" | `veriObjC(sealed)` + `veriObjC(sealed, final)` | `test_banned_unsealed_inheritance.m`, `valid_objc_unsealed_inheritance.m` ✓ |
| Raw or unchecked pointer cast to `@sealed` / `@final` class (forging untagged header) | Yes | "Banned raw or unchecked pointer cast to @sealed/@final class" | `veriobjc_alloc_sealed(Cls, stack)` + derived-to-base upcasts | `test_banned_raw_cast_to_sealed.m`, `valid_objc_raw_cast_to_sealed.m` ✓ |
| Override or `@implementation` omitting or widening `@sealed` method effect contract (`VOBJC-DYN-019`) | Yes | "Method override effect contract violation" | Explicitly restate base `veriObjC(nolatency)` / `veriObjC(pure)` / `veriObjC(cold)` on overrides | `test_banned_override_missing_restatement.m`, `valid_objc_override_missing_restatement.m` ✓ |

### B. Memory & Ownership

| Banned construct | Valid ObjC/C? | Diagnostic (key phrase) | VeriObjC replacement | Test |
| :--- | :--- | :--- | :--- | :--- |
| Escaping data-stack reference (outer vars, globals, struct fields, `*out_param`, `&inner[0]`, `vspan_init`, helper passthrough & transitive helper global/out-param sinks) | Yes (raw pointers) | "Escaping data-stack reference" | Pool handles; `vweak` | `test_banned_escaping_stack_ref.m`, `test_banned_escape_*.m`, `valid_objc_escape_via_out_param.m`, `valid_objc_escape_via_helper_global.m`, `valid_objc_sealed_upcast_escape.m` ✓ |
| Escaping function block | Yes | "Banned escaping function block" | Non-escaping blocks only | `test_banned_escaping_block.m` ✓ |
| Non-flat channel payload | Yes | "Banned non-flat channel payload" | Flat values; crossing = `memcpy` | `test_banned_nonflat_channel.m` ✓ |
| General heap on constrained paths | Yes (`malloc`) | "`@alloc` not permitted in `@nolatency` context" | Data stacks / `vpool` | `test_banned_heap_nolatency.m`, `test_banned_runloop_alloc_in_step.m` ✓ |
| Double free / use-after-move (including pointer/struct-field aliases, member moves & loop back-edges) | — | "Use of consumed linear variable" | `move`/`consumed` CFG lattice tracking | `test_banned_double_free.m`, `test_banned_use_after_move*.m`, `valid_objc_use_after_move_field_alias.m` ✓ |
| Unannotated `extern fn` / `@cold` helper called outside `@cold` | Yes | "defaults to `@cold`" / "`@cold` function ... cannot be called from non-`@cold`" | Declared effects on `extern fn`; mark callers `veriObjC(cold)` | `test_cold_ffi_call.m`, `test_banned_host_io_in_default_fn.m`, `test_banned_isystem_c99_in_nolatency.m`, `test_banned_capability_forged_init.m`, `test_banned_journal_host_load_in_nolatency.m`, `valid_objc_host_io_outside_cold.m`, `valid_objc_isystem_extern_in_nolatency.m`, `valid_objc_clock_cal_in_nolatency.m`, `valid_objc_capability_forged_init.m`, `valid_objc_journal_host_load_in_nolatency.m` ✓ |
| Data-stack reference / pool slot across FFI | Yes | "Banned cross-boundary ownership" | Opaque `vpool` handles | `test_ffi_stack_ref_export.m` / `test_banned_ffi_nonflat_export.m` ✓ |
| Allocator mixing (foreign `free`, VeriObjC recycling of foreign memory) | Yes | "Banned allocator mixing" | Each allocator's products stay on its side | `test_banned_alloc_mixing.m` ✓ |
| Blocking POSIX I/O (`read`/`write`/`usleep`) on constrained paths | Yes | "Banned blocking I/O in `@nolatency` context" | Non-blocking DMA lines; ring buffers; bounded `vtimer_spin_until` | `test_banned_blocking_io.m`, `test_banned_timer_blocking_in_nolatency.m`, `test_banned_runloop_blocking_in_step.m`, `valid_objc_blocking_io.m`, `valid_objc_timer_blocking_in_nolatency.m`, `valid_objc_runloop_blocking_in_step.m` ✓ |
| `@shared` refcounting outside the `@cold` quarantine | Yes (ARC) | "`@shared` retain permitted only in `@cold`" | Data stacks / `vpool`; `vweak` | `test_banned_shared_nolatency.m` ✓ |
| Intermediate copy of built-in-place type | Yes | "Intermediate copy of built-in-place type" | `veriobjc_push_inplace` destination threading | `test_banned_temp_copy_inplace.m` ✓ |
| Cyclic static task DAG | — | "Cycle detected in static task DAG" | Acyclic compile-time DAG with proven WCET | `test_banned_dag_cycle.m` ✓ |
| `vstring_view` / `vspan` escaping backing root scope | Yes | "reference rooted at ... does not outlive the destination" | Keep views within backing buffer scope or copy into `vfixed_string` | `test_banned_view_escapes_root.m` ✓ |
| Unchecked `vresult<T, E>` `.value` read without `.is_ok` guard | Yes | "Unchecked vresult access" | Branch on `vresult_is_ok(res)` or use `vresult_unwrap_or` | `test_banned_unchecked_vresult.m` ✓ |
| Multiple concurrent `vstack_array<T>` instances on one data stack | Yes | "Second live vstack_array" | Separate data stacks or inner `@scoped` lifetime | `test_banned_two_stack_arrays.m` ✓ |
| Pushing beyond `vvector<T, N>` static capacity | Yes | "vvector push exceeds static capacity" | Size `vvector<T, N>` / `VVector<T>` for the static worst-case bound | `test_banned_vvector_overflow.m` ✓ |
| Allocating or returning a non-`@flat @final @sealed` `@interface` by value (`VG-006`) | Yes | "cannot be allocated or returned by value: only @flat @final @sealed interfaces support value semantics (VG-006)" | Mark the `@interface` `@flat @final @sealed` or pass by pointer | `test_banned_nonflat_interface_by_value.m`, `valid_objc_nonflat_interface_by_value.m` ✓ |
| Inserting beyond `vhash_flat<K, V, CapPow2>` 75% load ceiling | Yes | "vhash_flat load-factor ceiling exceeded" | Size `vhash_flat_def` power-of-two capacity so load <= 75% | `test_banned_vhash_load_ceiling.m` ✓ |
| Multiple producers writing to one SPSC channel | Yes | "SPSC invariant violated on channel" | Dedicate one `vspsc_channel_def` per producer-consumer pair | `test_banned_spsc_two_producers.m` ✓ |
| Direct `vatomic<T>` or opaque capability (`vcore_set`, `varena_cap`, `vmap_cap`) `.payload_DoNotAccessDirectly` access | Yes | "Direct vatomic payload access without linear acquire guard" | Scoped linear guard via `vatomic_acquire` or `<sys0/mem.h>` / `<sys0/mmu.h>` capability accessors (`LG-001`) | `test_banned_unacquired_vatomic.m`, `test_banned_capability_direct_access.m`, `valid_objc_unacquired_vatomic.m`, `valid_objc_capability_direct_access.m` ✓ |
| Submitting beyond `vdma_ring` static capacity | Yes | "DMA ring capacity exceeded" | Size `vdma_ring_def` capacity for the static burst bound or poll between bursts | `test_banned_dma_ring_overflow.m` ✓ |
| Busy-wait polling loop on `vasync_task_is_ready` | Yes | "Banned polling ring in vasync pipeline" | Wake `vasync` tasks exclusively via hardware interrupt hooks (`vasync_irq_wake`) | `test_banned_vasync_poll_ring.m` ✓ |
| Raw vendor SIMD intrinsics in `@nolatency` code | Yes | "Raw SIMD intrinsic in @nolatency code is banned" | Portable `<vstd/simd.h>` operations (`vsimd_i32x4`) | `test_banned_raw_simd_intrinsic.m` ✓ |
| Pushing beyond `vblocklist` static capacity (`BlockCap * MaxBlocks`) | Yes | "vblocklist push exceeds static capacity" | Size `vblocklist_def` for the static worst-case bound or rewind scratch marks | `test_banned_blocklist_capacity_overflow.m`, `valid_objc_blocklist_capacity_overflow.m` ✓ |
| Using element pointers or `vspan` views derived from `vblocklist` after `vblocklist_rewind` | Yes | "Dangling vblocklist pointer used after vblocklist_rewind" | Consume blocklist pointers/views before `vblocklist_rewind` or re-acquire after rewind | `test_banned_blocklist_ptr_across_rewind.m`, `valid_objc_blocklist_ptr_across_rewind.m` ✓ |
| Rewinding `vblocklist` marks out of LIFO order (skipping newer active marks) | Yes | "vblocklist rewind violates LIFO mark order" | Strict nested LIFO `vblocklist_mark` / `vblocklist_rewind` discipline | `test_banned_blocklist_rewind_past_newer_mark.m`, `valid_objc_blocklist_rewind_past_newer_mark.m` ✓ |
| Unpadded cross-thread `veriObjC(partitioned)` / `veriobjc_partitioned` struct fields or array elements sharing a 64B cache line | Yes | "Cross-thread @partitioned struct" | `vcacheline_slot_def` or `valign_cacheline` (`<vstd/pad.h>`) | `test_banned_unpadded_partitioned_struct.m`, `valid_objc_unpadded_partitioned_struct.m` ✓ |
| Closed-world `@sealed` message send reaching a forbidden `@cold` / `@blocking` / `@alloc` override (`VOBJC-MEM-031`) | Yes | "Closed-world @sealed message send" | Quarantine effectful overrides or keep steady `@sealed` families `@nolatency` | `test_banned_sealed_msg_effect_violation.m`, `valid_objc_sealed_msg_cold_in_nolatency.m` ✓ |
| Forging an opaque capability (`vcore_set`, `varena_cap`, `vmap_cap`) via `{0}` / `{}` aggregate initialization (`VOBJC-MEM-032`) | Yes | "Banned aggregate initialization of sealed boot capability" | Obtain capabilities via `@cold @io` `sys0_boot_reserve_*` / `sys0_boot_map_*` | `test_banned_capability_aggregate_zero_init.m`, `valid_objc_capability_aggregate_zero_init.m` ✓ |
| Effectful call or mutable `static` global inside `veriObjC(steady_begin)`..`veriObjC(steady_end)` (`VOBJC-MEM-033`) | Yes | "Steady-region phase barrier violated" | Keep `@cold`/`@io` outside steady regions; pass state via ivars/params or `const` `.rodata` | `test_banned_steady_region_violations.m`, `valid_objc_steady_region_unannotated_cold_call.m`, `valid_objc_steady_region_static_global_leak.m` ✓ |
| Passing a `VERIOBJC_SCOPED_STACK` data-stack reference across an indirect function-pointer call (`VOBJC-MEM-034`) | Yes | "cannot be passed to indirect function-pointer call" | Fold scratch into `veriObjC(flat)` values, pool handles, or `Depth = 0` storage | `test_banned_escape_via_indirect_call.m`, `valid_objc_escape_via_indirect_call.m` ✓ |

### C. Metaprogramming (vmeta)

| Banned construct | Diagnostic (key phrase) | VeriObjC replacement | Test |
| :--- | :--- | :--- | :--- |
| Unconstrained type parameters | "Unconstrained type parameter" | `vgeneric` with declared constraints | `test_banned_unconstrained_generic.m` ✓ |
| Unsealed type argument to `vgeneric` specialization | "Invalid vgeneric type argument" | `@sealed` / `@final` nominal type arguments | `test_banned_vvector_unsealed_arg.m` ✓ |
| Specialization / SFINAE-style probing | "Banned specialization/probing" | Plain overloads; explicit `where` | `test_banned_specialization.m` ✓ |
| Computation macros (preprocessor codegen) | "Banned computation macro" | `vconstexpr`; `@reflect`/`@objc_soa` codegen | `test_banned_computation_macro.m` ✓ |
| Unbounded compile-time recursion | "Fuel exhausted (function, line, steps)" | Fueled interpreter — clean error, never a hang | `test_banned_vconstexpr_fuel.m` ✓ |
| `auto` in parameters / public signatures | "Banned inference in signature position" | Concrete types or constrained `vgeneric` | `test_banned_auto_param.m` / `test_banned_auto_export.m` ✓ |
| `vregex` backreferences / lookaround | "No DFA can exist for this pattern" (with rewrite suggestion) | Regular-language dialect | `test_backref_regex.m` ✓ |
| Regex state explosion | "Byte budget exceeded (pattern named)" | Manifest table budget | `test_regex_state_explosion.m` ✓ |
| Non-exhaustive `vmatch` on `vvariant` (including added enum cases) | "Non-exhaustive vmatch on vvariant" | Exhaustive `vmatch` covering all enum tags | `test_banned_nonexhaustive_match.m` / `test_banned_vvariant_added_case.m` ✓ |
| Monomorphization budget exceeded | "Monomorphization budget exceeded" | Deduplicated `@mono` within package budget or `@erased` | `test_banned_mono_budget.m` ✓ |
| Violated `@pre` / `@post` contract under Z3 `QF_BV` (`--smt-verify`) | "Z3_SAT_COUNTEREXAMPLE" | Satisfy postcondition across all C bit-width inputs (including overflow boundaries) | `test_banned_smt_z3_counterexample.m`, `valid_objc_contract_counterexample.m` ✓ |
| Unknown raw `annotate("veriobjc_*")` / `annotate("objc_*")` spelling (`VOBJC-META-012`) | "Unknown VeriObjC annotation" | Canonical `veriObjC(...)` surface (`veriObjC(cold)`, `veriObjC(pure)`, `veriObjC(nolatency)`, `veriObjC(export)`) | `test_banned_unknown_veriobjc_annotate.m`, `valid_objc_unknown_veriobjc_annotate.m` ✓ |
| Non-canonical raw `objc_*`, private `_VERIOBJC_*`, prefix ObjC method attribute, or spoofed kit `*_def` macro (`VOBJC-META-013`) | "Non-canonical VeriObjC annotation spelling" | Direct `veriObjC(...)` (trailing on ObjC methods) and unmodified kit headers | `test_banned_noncanonical_annotations.m`, `test_banned_spoofed_kit_def_macro.m`, `valid_objc_noncanonical_annotation_spelling.m`, `valid_objc_spoofed_kit_def_macro.m` ✓ |
| Unqualified indirect function-pointer call in `@nolatency` / `@pure` / steady region (`VOBJC-META-014`) | "Unqualified indirect function-pointer call" | Qualify function-pointer typedef/parameter with `veriObjC(fn_effect(...))` | `test_banned_unqualified_indirect_call.m`, `valid_objc_unqualified_fnptr_in_nolatency.m` ✓ |
| Incompatible `veriObjC(fn_effect(...))` function-pointer conversion (`VOBJC-META-015`) | "Incompatible fn_effect conversion" | Respect guarantee contravariance (`@pure`, `@nolatency`) & permission covariance (`@cold`, `@effect_*`) | `test_banned_fn_effect_bad_subtyping.m`, `valid_objc_fn_effect_bad_conversion.m` ✓ |
| Bodyless `vconstexpr` declaration invoked without visible definition in TU (`VOBJC-META-016`) | "Bodyless vconstexpr callee" | Define `vconstexpr` functions `static inline` in the header/TU | `test_banned_vconstexpr_bodyless_decl.m`, `valid_objc_vconstexpr_bodyless_decl.m` ✓ |
| `@sealed` subclass `@interface` declared outside its `@sealed` root's `FileID` (`VOBJC-META-017`) | "Out-of-file @sealed subclass" | Declare all `@interface`s of a `@sealed` hierarchy in the root header `FileID` | `test_banned_out_of_header_sealed_subclass.m`, `valid_objc_out_of_header_sealed_subclass.m` ✓ |

### D. veriStream

| Banned construct | Diagnostic | Replacement | Test |
| :--- | :--- | :--- | :--- |
| Width-mismatched `zip` | "Stream width mismatch" | Compile-time equal-N check | `test_banned_stream_width_mismatch.m` ✓ |
| Context exceeding `ContextCap` | "Context cap exceeded — compile error" | Pre-banked BRAM arenas (`vstream_kv_arena_def`) | `test_banned_context_overflow.m` / `test_banned_kv_arena_overflow.m` ✓ |
| Direct or transitive runtime multiplication/division in `veriObjC(hw_kernel)` | "ternary datapaths must use 0 DSPs" | Shift/CMUX/popcount arithmetic (`<vstd/ternary.h>`) | `test_banned_zero_dsp_helper_mul.m` ✓ |
| Indirect (fn-ptr/block) or bodyless `extern` call reachable from `veriObjC(hw_kernel)` | "closed-world 0-DSP verification requires statically visible callee bodies" | Direct statically defined helpers or `vconstexpr` | `test_banned_hw_kernel_fnptr_call.m`, `test_banned_hw_kernel_extern_call.m`, `valid_objc_hw_kernel_fnptr_call.m`, `valid_objc_hw_kernel_extern_call.m` ✓ |

---

## 📚 2. The Rejection Corpus (`examples/banned/`)

Files of **genuinely valid stock Objective-C** that VeriObjC must refuse. Each corpus file proves one thing: *this code is idiomatic ObjC, and the plugin still says no.*

**Corpus rules (the dual-direction gate):**

1. Every file must compile **cleanly under stock Clang 23** (`-ObjC`, `-Werror`, Foundation where used). If it doesn't compile as plain ObjC, the test proves nothing and is rejected from the corpus.
2. Every file must **fail under the plugin with the exact named diagnostic** — not a crash, not a generic error. The diagnostic string is asserted per file.
3. Every file maps to exactly one registry row above; a file covering two bans is split.
4. Naming: `examples/banned/valid_objc_<ban>.m` (e.g., `valid_objc_category_swizzle.m`, `valid_objc_nil_messaging.m`, `valid_objc_kvc_roundtrip.m`, `valid_objc_gcd_pipeline.m`, `valid_objc_lightweight_generics.m`).

**Representative corpus shape** (one file, one ban):

```objc
// valid_objc_category_swizzle.m
// Valid, idiomatic Objective-C. Banned in VeriObjC: runtime method surgery.
#import <Foundation/Foundation.h>
#import <objc/runtime.h>

@implementation NSString (VeriObjCBanCorpus)
+ (void)load {
    Method original = class_getInstanceMethod(self, @selector(length));
    Method swizzled = class_getInstanceMethod(self, @selector(veri_length));
    method_exchangeImplementations(original, swizzled);
}
- (NSUInteger)veri_length { return [self veri_length] + 1; }
@end
```

---

## 🧱 3. CI Gate: `ban_corpus_tests`

- **Passes iff:** 100% of the registry's corpus fails under the plugin **with the named diagnostic**, *and* 100% compiles clean under stock Clang 23. Both directions asserted on exit codes and diagnostic text.
- **Runbook:** `tests/integration/run_ban_corpus_test.sh` (CTest target `ban_corpus_tests`) and `tests/integration/check_diag_registry.sh` (CTest target `diag_registry_tests`, enforcing bidirectional sync with [`docs/spec/dialect-v0/checks.json`](./spec/dialect-v0/checks.json)), alongside `examples_smoke_tests`.
- **Coverage discipline:** a registry row without a green test file is an open defect; a test file without a registry row is an undocumented ban — both fail the audit.
- **Survivor-report analogue:** `--effects-report`, `--branch-report`, and `--mono-report` tell you what survived *inside* valid code; the ban corpus proves what was refused *at the door*. Together they close the loop.

---

## 🗺️ Documentation Cross-Reference

- All registry rows are ✓ as of **TDD Cycle 21** (Tasks 2.7.1 / 2.7.2): every row is enforced by a green diagnostic-compliance test, and 100% of the corpus compiles clean under stock Clang 23 and fails under the plugin with the named diagnostic. New bans land with their row, corpus file, and test in the same PR — a ⬜ row appearing here is an open defect.
- The registry is the single source of truth: plugin diagnostics, the TDD plan's test files, and this corpus must all name the same bans. When a new ban is added to a spec canvas, a registry row and a corpus file are added in the same commit.