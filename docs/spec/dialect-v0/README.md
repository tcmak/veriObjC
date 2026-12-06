# 📜 VeriObjC Dialect Specification v0 (`docs/spec/dialect-v0/`)

This directory defines the normative **VeriObjC Dialect Specification v0** (Task `7d.1`), governing the statically verifiable, closed-world, zero-runtime-overhead subset of Objective-C / C23 accepted by `veriobjc-cc` (`clang-23` + `libVeriObjCPlugin.so` + `libveriobjc_rt.a`).

---

## 1. Governance, Document Ownership & Freeze Discipline

1. **Machine-Readable Single Source of Truth ([`checks.json`](./checks.json)):**
   Every compile-time ban, CFG dataflow check, container invariant, and SMT contract failure mode is declared once in [`checks.json`](./checks.json) with its stable identifier (`VOBJC-<CAT>-<NNN>`), enforcement stage (`SEMA | AST | CFG | IR | SMT`), compiler source file, exact rendered diagnostic substring, negative plugin tests, dual-direction stock-ObjC rejection corpus files, and approved VeriObjC replacement.
2. **Generated vs. Hand-Owned Artifacts:**
   - **Generated (never edit by hand):** [`generated-checks-table.md`](./generated-checks-table.md), produced deterministically by `python3 scripts/gen_dialect_spec.py` and verified byte-exact on every CI run via `python3 scripts/gen_dialect_spec.py --check`.
   - **Hand-owned:** This normative prose specification (`README.md`) and [`checks.json`](./checks.json).
3. **CI Enforcement (`tests/integration/check_diag_registry.sh`, Task `7d.3`):**
   An unreferenced negative test, a missing test file, a drifted diagnostic substring, or an out-of-date `generated-checks-table.md` fails `ctest` closed.
4. **Supersession Policy:**
   Breaking semantic changes to frozen dialect rules never silently rewrite historical specifications; future incompatible revisions add `docs/spec/dialect-v1/` alongside a stability-tier migration entry (`docs/stability.md`, Task `7d.2`).

---

## 2. Closed-World Object & Static Dispatch Model (`VOBJC-DYN-*`)

VeriObjC deletes the dynamic Apple/GNUstep Objective-C runtime (`libobjc`, `objc_msgSend`, `objc_msg_lookup`, `__objc_exec_class`) in favor of closed-world compile-time resolution:

- **Nominal Receiver Requirement:** Generic `id` (`VOBJC-DYN-001`), `NSObject` inheritance (`VOBJC-DYN-002`), untyped message receivers (`VOBJC-DYN-003`), undeclared selectors (`VOBJC-DYN-004`), unproven nullable messaging (`VOBJC-DYN-005`), categories (`VOBJC-DYN-008`), `@dynamic` properties (`VOBJC-DYN-010`), KVC/KVO (`VOBJC-DYN-009`), `performSelector:` (`VOBJC-DYN-011`), reflection/swizzling (`VOBJC-DYN-006`, `VOBJC-DYN-007`), lightweight type-erased generics (`VOBJC-DYN-012`), dynamic thread/queue spawning (`VOBJC-DYN-013`), and DWARF `@try`/`@catch` exception unwinding (`VOBJC-DYN-014`) are statically rejected.
- **Object Layout & Sealed Hierarchies:**
  - Monomorphic `@owned` root classes carry **zero base-object header tax** (`sizeof(Obj)` equals exact ivar layout); message sends lower directly to C functions (`_i_<Class>__<Selector>`).
  - Polymorphic hierarchies require explicit `__attribute__((objc_sealed))` on base/intermediate classes (`VOBJC-DYN-015`) and protocols (`VOBJC-DYN-017`), with `__attribute__((objc_final))` leaf classes (`VOBJC-DYN-016`).
  - Sealed instances are allocated exclusively via `veriobjc_alloc_sealed(Cls, stack)` (`<rt/dispatch.h>`), prepending an 8-byte `struct veriobjc_sealed_header` carrying a unique 16-bit closed-world tag; raw casts forging `@sealed`/`@final` pointers are rejected (`VOBJC-DYN-018`). Base-pointer sends lower in `StaticDispatchLowering.cpp` to direct tag-switched functions (`@__veriobjc_dispatch_<Class>__<Selector>`) with zero `libobjc` symbols.

---

## 3. Stack-First & Linear Ownership Memory Model (`VOBJC-MEM-*`)

- **Data Stacks (`veriobjc_stack` & `VERIOBJC_SCOPED_STACK`):**
  Grow-only bump arenas never reallocate or move prior allocations; lexical scope exit restores `stack->top` in a **single pointer store**.
- **CFG Root-Escape & Provenance Lattice (`CfgDataflowChecks.cpp`):**
  `StackScoped(depth)` and `PointeeProv` flow facts forbid escaping stack allocations, subobject addresses (`&arr[0]`), upcast `@sealed` pointers, or non-owning views (`vstring_view`, `vspan`) to outer scopes, globals, struct fields, out-parameters, return values, or transitive helper sinks (`VOBJC-MEM-001`).
- **Path-Sensitive Linear Ownership (`veriobjc_move` / `objc_consumed`):**
  Forward monotone dataflow over `clang::CFG` (`Unreached -> Live/Moved -> MaybeMoved`) rejects double-frees, use-after-move, pointer/struct-field alias reads after move, and loop back-edge re-consumption (`VOBJC-MEM-005`), while permitting branch-symmetric moves.
- **Flat-Value Cross-Core & FFI Boundaries:**
  Payloads crossing SPSC channels (`VOBJC-MEM-003`) or `@export` FFI boundaries (`VOBJC-MEM-008`) must be recursively pointer-free (`objc_flat`). Non-escaping function blocks (`^`) are monomorphized to static C functions; escaping blocks are rejected (`VOBJC-MEM-002`).

---

## 4. Effect Quarantine, Containers & Nominal Domains (`VOBJC-MEM-*`)

- **Effect & Phase Quarantine (`AstBanChecks.cpp`):**
  Functions carry explicit effect/phase annotations (`veriobjc_nolatency`, `veriobjc_pure`, `veriobjc_cold`, `veriobjc_effect_{alloc,io,blocking,fence,shared_retain}`).
  - Heap allocation (`malloc`/`calloc`/`realloc`) and `free` allocator mixing are rejected (`VOBJC-MEM-004`, `VOBJC-MEM-009`).
  - Blocking OS I/O (`read`/`write`/`usleep` or `@blocking`) is banned in `@nolatency` (`VOBJC-MEM-010`).
  - `@shared` retain is confined to `@cold` (`VOBJC-MEM-011`).
  - Explicit `@cold` callees cannot be invoked from non-`@cold` functions (`VOBJC-MEM-006`), and unannotated bodyless `extern` functions default to `@cold` (`VOBJC-MEM-007`).
- **Statically Policied `vstd/` & `sys0/` Primitives:**
  `ContainerChecks.cpp`, `CfgDataflowChecks.cpp`, and `AstBanChecks.cpp` enforce `.is_ok` branch guards before `vresult.value` reads (`VOBJC-MEM-014`), single active `vstack_array` per data stack (`VOBJC-MEM-015`), static `VVector` capacity (`VOBJC-MEM-016`), `@flat @final @sealed` value-carrier rules (`VOBJC-MEM-017`), `vhash_flat` 75% load ceilings (`VOBJC-MEM-018`), SPSC single-producer uniqueness (`VOBJC-MEM-019`), `vatomic` / opaque capability `.payload_DoNotAccessDirectly` encapsulation (`VOBJC-MEM-020`), `vdma_ring` burst ceilings (`VOBJC-MEM-021`), interrupt-only `vasync` wakeups (`VOBJC-MEM-022`), portable `<vstd/simd.h>` vectorization (`VOBJC-MEM-023`), nominal C strong-type separation across `vticks` vs. `vns` (`VOBJC-MEM-025`, `VOBJC-MEM-026`), `vblocklist` static capacity (`VOBJC-MEM-027`), across-rewind element-pointer/`vspan` invalidation (`VOBJC-MEM-028`), strict LIFO mark/rewind ordering (`VOBJC-MEM-029`), and 64-byte cache-line isolation on `veriobjc_partitioned` structs (`VOBJC-MEM-030`).

---

## 5. Metaprogramming (`vmeta`) & Bounded-Path `QF_BV` SMT Contracts (`VOBJC-META-*`)

- **Constrained `vgeneric` & Deduplicated Monomorphization:** Type parameters require `@sealed` bounds (`VOBJC-META-001`, `VOBJC-META-002`), ad-hoc SFINAE specialization is banned (`VOBJC-META-003`), and per-package instantiation budgets are enforced (`VOBJC-META-010`).
- **Fueled `vconstexpr` & `.rodata` `vregex` DFAs:** Compile-time evaluation runs under deterministic step/depth fuel (`MAX_STEPS = 4096`, `MAX_DEPTH = 64`, `VOBJC-META-005`), statement-expression computation macros are banned in user code (`VOBJC-META-004`), and `vregex_match` compiles pure regular expressions to minimized `.rodata` DFAs within a 4096-byte table budget (`VOBJC-META-007`, `VOBJC-META-008`).
- **Nominal `auto`, Exhaustive `vmatch` & Annotation Allowlist:** `auto` is confined to local declarations (`VOBJC-META-006`), `vmatch` requires exhaustive `vvariant` tag coverage (`VOBJC-META-009`), and unrecognized `objc_*` / `veriobjc_*` annotations fail closed with canonical macro suggestions (`VOBJC-META-012`).
- **SMT Contract Verification (`SmtContractVerifier.cpp`):** Bounded pure/FFI functions carrying `veriobjc_pre` / `veriobjc_post` are discharged at compile time by Z3 (`>= 4.8.12`, pinned trusted base) over exact C two's-complement bit-vectors (`QF_BV`) under `--smt-verify`, emitting Goose-style counterexample witnesses (`Z3_SAT_COUNTEREXAMPLE`, `VOBJC-META-011`) or failing closed on timeout/unavailability (`Z3_UNKNOWN_TIMEOUT`, `Z3_SOLVER_UNAVAILABLE`).

---

## 6. Hardware Streams & Zero-DSP Kernel Subset (`VOBJC-HW-*`)

Experimental `objc_hw_kernel` functions and `<vstd/stream.h>` datapaths enforce equal-width `vstream_zip` (`VOBJC-HW-001`), static `ContextCap` bounds (`VOBJC-HW-002`), zero direct or transitive runtime `*`, `/`, `%` DSP operations (`VOBJC-HW-003`), and statically visible callee bodies across the entire reachable call graph (`VOBJC-HW-004`).

---

## 📎 Normative Check Table

See [`generated-checks-table.md`](./generated-checks-table.md) (generated from [`checks.json`](./checks.json)).
