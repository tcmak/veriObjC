# 📜 VeriObjC Dialect Specification v0 (`docs/spec/dialect-v0/`)

This directory defines the normative **VeriObjC Dialect Specification v0** (Task `7d.1`), governing the statically verifiable, closed-world, zero-runtime-overhead subset of Objective-C / C23 accepted by `veriobjc-cc` (`clang-23` + `libVeriObjCPlugin.so` + `libveriobjc_rt.a`).

---

## 1. Governance, Document Ownership & Freeze Discipline

1. **Machine-Readable Single Source of Truth ([`checks.json`](./checks.json)):**
   Every compile-time ban, CFG dataflow check, container invariant, and SMT contract failure mode is declared once in [`checks.json`](./checks.json) with its stable identifier (`VOBJC-<CAT>-<NNN>`), enforcement stage (`SEMA | AST | CFG | SMT`), compiler source file, exact rendered diagnostic substring, negative plugin tests, dual-direction stock-ObjC rejection corpus files, and approved VeriObjC replacement.
2. **Generated vs. Hand-Owned Artifacts:**
   - **Generated (never edit by hand):** [`generated-checks-table.md`](./generated-checks-table.md), produced deterministically by `python3 scripts/gen_dialect_spec.py` and verified byte-exact on every CI run via `python3 scripts/gen_dialect_spec.py --check`.
   - **Hand-owned:** This normative prose specification (`README.md`) and [`checks.json`](./checks.json).
3. **CI Enforcement (`tests/integration/check_diag_registry.sh`, Task `7d.3`):**
   An unreferenced negative test, a missing test file, a drifted diagnostic substring, or an out-of-date `generated-checks-table.md` fails `ctest` closed.
4. **Supersession Policy:**
   Breaking semantic changes to frozen dialect rules never silently rewrite historical specifications; future incompatible revisions add `docs/spec/dialect-v1/` alongside a stability-tier migration entry (`docs/stability.md`, Task `7d.2`).

### 1.5 Surface Notation Legend & Objective-C Method Placement Rule (`Task 7f.3` / `VOBJC-META-013`)

- **Prose Shorthand vs. Canonical Code Spelling:** Architecture prose and diagnostic summaries use `@`-prefixed conceptual names (`@cold`, `@nolatency`, `@pure`, `@io`, `@blocking`, `@steady`, `@sealed`, `@final`, `@flat`, `@pre`, `@post`) to denote semantic properties. In compilable C/Objective-C source code, **every** user-facing annotation is written with the single variadic macro **`veriObjC(...)`** (`veriObjC(cold, effect_io, effect_blocking)`, `veriObjC(sealed, final)`, `veriObjC(export, pure, pre("..."), post("..."))`, `typedef void (*cb_t)(void) veriObjC(fn_effect(nolatency));`, `veriObjC(steady_begin);` / `veriObjC(steady_end);`).
- **Declaration & Layout Keywords vs. Annotations:** Header-safe declaration keywords (`vconstexpr`, `vtrait`, which enforce `static inline` linkage and expand through `veriObjC(...)`), composite layout keywords (`veriobjc_soa`, `veriobjc_vvariant`, `veriobjc_inplace_only`, `veriobjc_partitioned`, `veriobjc_vresult`), official `rt/`/`vstd/`/`sys0/` definition macros (verified via `Preprocessor::getMacroDefinitionAtLoc` kit-header provenance so spoofed user `*_def` macros fail closed, `LG-018`), and lexical/ownership constructs (`VERIOBJC_SCOPED_STACK`, `veriobjc_move`, `__relative`) complement `veriObjC(...)`. User-defined wrapper macros expanding `veriObjC(...)`, private `_VERIOBJC_*` macros, and raw `__attribute__((objc_*))` / `annotate("objc_*")` spellings are forbidden outside `rt/include/veriobjc_runtime.h` (`VOBJC-META-013`).
- **Objective-C Method Placement Rule:** On Objective-C methods in both `@interface` and `@implementation`, always place `veriObjC(...)` in **trailing** position (`- (uint32_t)step:(uint64_t)t veriObjC(nolatency);`); prefix placement before `-`/`+` fails loud at compile time.

---

## 2. Closed-World Object & Static Dispatch Model (`VOBJC-DYN-*`)

VeriObjC deletes the dynamic Apple/GNUstep Objective-C runtime (`libobjc`, `objc_msgSend`, `objc_msg_lookup`, `__objc_exec_class`) in favor of closed-world compile-time resolution:

- **Nominal Receiver Requirement:** Generic `id` (`VOBJC-DYN-001`), `NSObject` inheritance (`VOBJC-DYN-002`), untyped message receivers (`VOBJC-DYN-003`), undeclared selectors (`VOBJC-DYN-004`), unproven nullable messaging (`VOBJC-DYN-005`), categories (`VOBJC-DYN-008`), `@dynamic` properties (`VOBJC-DYN-010`), KVC/KVO (`VOBJC-DYN-009`), `performSelector:` (`VOBJC-DYN-011`), reflection/swizzling (`VOBJC-DYN-006`, `VOBJC-DYN-007`), lightweight type-erased generics (`VOBJC-DYN-012`), dynamic thread/queue spawning (`VOBJC-DYN-013`), and DWARF `@try`/`@catch` exception unwinding (`VOBJC-DYN-014`) are statically rejected.
- **Object Layout & Sealed Hierarchies:**
  - Monomorphic `@owned` root classes carry **zero base-object header tax** (`sizeof(Obj)` equals exact ivar layout); message sends lower directly to C functions (`_i_<Class>__<Selector>`).
  - Polymorphic hierarchies require explicit `veriObjC(sealed)` on base/intermediate classes (`VOBJC-DYN-015`) and protocols (`VOBJC-DYN-017`), with `veriObjC(sealed, final)` leaf classes (`VOBJC-DYN-016`), and every `@interface` in a method-bearing `@sealed` family must reside in the same `FileID` as its `@sealed` root (`VOBJC-META-017`) so multi-TU `.o` builds synthesize ODR-identical `LinkOnceODRLinkage` `__veriobjc_dispatch_*` switches without unity `.m` includes (`LG-016`).
  - Sealed instances are allocated exclusively via `veriobjc_alloc_sealed(Cls, stack)` (`<rt/dispatch.h>`), prepending an 8-byte `struct veriobjc_sealed_header` carrying a unique 16-bit closed-world tag; raw casts or mismatched `sizeof(Cls)` / type-tag `veriobjc_sealed_alloc` calls forging `@sealed`/`@final` pointers are rejected (`VOBJC-DYN-018`). Base-pointer sends lower in `StaticDispatchLowering.cpp` to direct tag-switched functions (`@__veriobjc_dispatch_<Class>__<Selector>`) with zero `libobjc` symbols.
  - **Fail-Closed Override Restatement & Liskov Non-Widening (`VOBJC-DYN-019`):** Inheritance never propagates effect constraints silently. Whenever a subclass overrides a method from an ancestor `@interface` or conforms to a `@sealed` `@protocol`, the override must **explicitly restate** every phase/constraint annotation (`veriObjC(nolatency)`, `veriObjC(pure)`, `veriObjC(cold)`, `veriObjC(hw_kernel)`) present on the base/protocol declaration, and neither overrides nor `@implementation` definitions may widen the contract by adding `@cold` or `@effect_*` tags absent on the base/interface declaration (covariant tightening such as adding `pure` to a `nolatency` method is permitted).

---

## 3. Stack-First & Linear Ownership Memory Model (`VOBJC-MEM-*`)

- **Data Stacks (`veriobjc_stack` & `VERIOBJC_SCOPED_STACK`):**
  Grow-only bump arenas never reallocate or move prior allocations; lexical scope exit restores `stack->top` in a **single pointer store**.
- **CFG Root-Escape & Provenance Lattice (`CfgDataflowChecks.cpp`):**
  `StackScoped(depth)` and `PointeeProv` flow facts forbid escaping stack allocations, subobject addresses (`&arr[0]`), upcast `@sealed` pointers, or non-owning views (`vstring_view`, `vspan`) to outer scopes, globals, struct fields, `self->ivar` (`ObjCIvarRefExpr`), closed-world Objective-C method sinks, out-parameters, return values, mutually recursive helper SCCs (`VOBJC-MEM-001`), or indirect function-pointer calls (`VOBJC-MEM-034`).
- **Path-Sensitive Linear Ownership (`veriobjc_move` / `veriObjC(consumed)`):**
  Forward monotone dataflow over `clang::CFG` (`Unreached -> Live/Moved -> MaybeMoved`) rejects double-frees, use-after-move, pointer/struct-field/array-slot (`arr[i]`) alias reads after move, and loop back-edge re-consumption (`VOBJC-MEM-005`), while permitting branch-symmetric moves.
- **Flat-Value Cross-Core & FFI Boundaries:**
  Payloads crossing SPSC channels (`VOBJC-MEM-003`) or `@export` FFI boundaries (`VOBJC-MEM-008`) must be recursively pointer-free (`veriObjC(flat)`). Non-escaping function blocks (`^`) are monomorphized to static C functions; escaping blocks are rejected (`VOBJC-MEM-002`).

---

## 4. Effect Quarantine, Containers & Nominal Domains (`VOBJC-MEM-*`)

- **Effect & Phase Quarantine (`AstBanChecks.cpp`):**
  Functions carry explicit effect/phase annotations via `veriObjC(nolatency)`, `veriObjC(pure)`, `veriObjC(cold)`, and `veriObjC(effect_alloc | effect_io | effect_blocking | effect_fence | effect_shared_retain)`.
  - Heap allocation (`malloc`/`calloc`/`realloc`) and `free` allocator mixing are rejected (`VOBJC-MEM-004`, `VOBJC-MEM-009`).
  - Blocking OS I/O (`read`/`write`/`usleep` or `@blocking`) is banned in `@nolatency` (`VOBJC-MEM-010`).
  - `@shared` retain is confined to `@cold` (`VOBJC-MEM-011`).
  - Explicit `@cold` callees cannot be invoked from non-`@cold` functions or methods (`VOBJC-MEM-006`), unannotated bodyless `extern` functions and bodyless Objective-C methods default to `@cold` (`VOBJC-MEM-007`), indirect calls in `@nolatency`/`@pure`/steady contexts require `veriObjC(fn_effect(...))` function-pointer types checked with split-polarity subtyping (`VOBJC-META-014`, `VOBJC-META-015`), `veriObjC(steady_begin);` / `veriObjC(steady_end);` phase regions enforce steady-safe definitions and reject mutable global/local-static state (`VOBJC-MEM-033`) while opaque boot capabilities reject `{0}`/`{}` aggregate forgery (`VOBJC-MEM-032`), and closed-world message sends (`[recv sel]`) resolve across the receiver's entire `@sealed` subclass set so any concrete override performing a forbidden `@blocking`, `@alloc`, `@cold`, `@shared-retain`, or non-`@pure` operation fails closed at the send site (`VOBJC-MEM-031`).
- **Statically Policied `vstd/` & `sys0/` Primitives:**
  `ContainerChecks.cpp`, `CfgDataflowChecks.cpp`, and `AstBanChecks.cpp` enforce `.is_ok` branch guards before `vresult.value` reads (`VOBJC-MEM-014`), single active `vstack_array` per data stack (`VOBJC-MEM-015`), static `VVector` capacity (`VOBJC-MEM-016`), `@flat @final @sealed` value-carrier rules (`VOBJC-MEM-017`), `vhash_flat` 75% load ceilings (`VOBJC-MEM-018`), SPSC single-producer uniqueness (`VOBJC-MEM-019`), `vatomic` / opaque capability `.payload_DoNotAccessDirectly` encapsulation (`VOBJC-MEM-020`), `vdma_ring` burst ceilings (`VOBJC-MEM-021`), interrupt-only `vasync` wakeups (`VOBJC-MEM-022`), portable `<vstd/simd.h>` vectorization (`VOBJC-MEM-023`), nominal C strong-type separation across `vticks` vs. `vns` (`VOBJC-MEM-025`, `VOBJC-MEM-026`), `vblocklist` static capacity (`VOBJC-MEM-027`), across-rewind element-pointer/`vspan` invalidation (`VOBJC-MEM-028`), strict LIFO mark/rewind ordering (`VOBJC-MEM-029`), and 64-byte cache-line isolation on `veriobjc_partitioned` structs (`VOBJC-MEM-030`).

---

## 5. Metaprogramming (`vmeta`) & Bounded-Path `QF_BV` SMT Contracts (`VOBJC-META-*`)

- **Constrained `vgeneric` & Deduplicated Monomorphization:** Type parameters require `@sealed` bounds (`VOBJC-META-001`, `VOBJC-META-002`), ad-hoc SFINAE specialization is banned (`VOBJC-META-003`), and per-package instantiation budgets are enforced (`VOBJC-META-010`).
- **Fueled `vconstexpr` & `.rodata` `vregex` DFAs:** Whole-TU compile-time evaluation runs under deterministic step/depth fuel (`MAX_STEPS = 4096`, `MAX_DEPTH = 64`, `VOBJC-META-005`), bodyless `vconstexpr` callees fail closed (`VOBJC-META-016`), statement-expression computation macros are banned in user code (`VOBJC-META-004`), and `vregex_match` compiles pure regular expressions to minimized `.rodata` DFAs within a 4096-byte table budget (`VOBJC-META-007`, `VOBJC-META-008`).
- **Nominal `auto`, Exhaustive `vmatch` & Canonical Annotation Surface:** `auto` is confined to local declarations (`VOBJC-META-006`), `vmatch` requires exhaustive `vvariant` tag coverage (`VOBJC-META-009`), unrecognized `objc_*` / `veriobjc_*` annotations fail closed with canonical `veriObjC(...)` suggestions (`VOBJC-META-012`), and non-canonical raw `objc_*` / `annotate("objc_*")` / private `_VERIOBJC_*` spellings outside `rt/include/veriobjc_runtime.h` are rejected (`VOBJC-META-013`).
- **SMT Contract Verification (`SmtContractVerifier.cpp`):** Bounded pure/FFI functions carrying `veriObjC(pre("..."), post("..."))` are discharged at compile time by Z3 (`>= 4.8.12`, pinned trusted base) over exact C two's-complement bit-vectors (`QF_BV`) under `--smt-verify`, emitting Goose-style counterexample witnesses (`Z3_SAT_COUNTEREXAMPLE`, `VOBJC-META-011`) or failing closed on timeout/unavailability (`Z3_UNKNOWN_TIMEOUT`, `Z3_SOLVER_UNAVAILABLE`).

---

## 6. Hardware Streams & Zero-DSP Kernel Subset (`VOBJC-HW-*`)

Experimental `veriObjC(hw_kernel)` functions and `<vstd/stream.h>` datapaths enforce equal-width `vstream_zip` (`VOBJC-HW-001`), static `ContextCap` bounds (`VOBJC-HW-002`), zero direct or transitive runtime `*`, `/`, `%` DSP operations (`VOBJC-HW-003`), and statically visible callee bodies across the entire reachable call graph (`VOBJC-HW-004`).

---

## 7. Phase 8 Bounds & Invariant Reconciliation Ledger (`Task 8.0.1`)

Every existing or candidate bounds, capacity, and invariant mechanism is assigned a single non-overlapping survivor (`demote_to_refinement`, `complement_refinement`, or `keep_separate`) in [`checks.json`](./checks.json) (`phase8_bounds_inventory` and per-check `phase8_reconciliation`), rendered in Section `E` of [`generated-checks-table.md`](./generated-checks-table.md) and detailed in [`docs/phase-8-bounds-reconciliation-inventory.md`](../../phase-8-bounds-reconciliation-inventory.md).

---

## 📎 Normative Check Table

See [`generated-checks-table.md`](./generated-checks-table.md) (generated from [`checks.json`](./checks.json)).
