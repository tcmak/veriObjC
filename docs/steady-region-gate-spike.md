# Task 7c.2 §2.0 Spike Record: `@steady` Module-Level Phase Gate Surface & Static-State Rules

> **Date:** 2026-12-12  
> **Task:** `7c.2` (`veriObjC-block-7c-execution-guide.md` Part 2, §2.0)  
> **Toolchain:** Clang / `clangd` 23.1.5 (`-std=gnu23 -fblocks -fobjc-exceptions -Wall -Wextra -Wpedantic -Werror`)  
> **Verdict:** **RESOLVED** — Lock `veriObjC(steady_begin);` / `veriObjC(steady_end);` (`VOBJC-MEM-033`) + internal `objc_opaque_cap` aggregate-init seal (`VOBJC-MEM-032`).

---

## 1. Gate-Shape Spike: Three Candidates Compared

We evaluated the three §2.0 surface candidates against four concrete gates:
1. Stock `clang-23 -std=gnu23 -Werror` (dual-direction `examples/banned/` corpus flags);
2. Stock `clang-23 -std=gnu23 -Wall -Wextra -Wpedantic -Werror` (Task `9.1.2` differential semantics gate & downstream user CMake builds without the plugin);
3. `clangd-23 --compile-commands-dir=... --check` (with `-Wall -Wextra -Werror` in `compile_commands.json`, matching CMake output where `-load libVeriObjCPlugin.so` is stripped or absent);
4. Expressiveness on the flagship (`examples/lowlatency/classes/Hft*.m`, which mix `@cold` `-init...` / `-drainCold...` methods and steady methods inside a single `@implementation`, included via `classes/hft_oo_unity.m`).

### Empirical Results

| Surface Candidate | Ban Corpus (`-Werror`) | `9.1.2` Stock Clang (`-Wall -Wextra -Werror`) | `clangd-23 --check` (`-Wall -Werror`) | Inside `@implementation` & Multi-Region | Typo Under `-w` |
| :--- | :---: | :---: | :---: | :---: | :---: |
| **(a) Raw `#pragma veriobjc steady begin` / `end`** | Pass | **FAIL** (`-Werror,-Wunknown-pragmas`) | **FAIL** (`2 errors: unknown pragma ignored`) | Yes (requires custom `PPCallbacks` `#include` stack) | **Silently ignored** (region never opens!) |
| **(b) Whole-TU `veriObjC(module_steady);`** | Pass | Pass | Pass | **FAIL** (cannot gate mixed `@cold`-init + steady `@implementation` files) | Hard C syntax error |
| **(a+b) `veriObjC(steady_begin);` / `veriObjC(steady_end);` (LOCKED)** | **Pass** (`0` diags) | **Pass** (`0` diags, even with `-Wpedantic`) | **Pass** (`0 errors`) | **Yes** (`typedef` markers legal at file scope & inside `@implementation`) | **Hard C syntax error** (`_VERIOBJC_ATTR_steady_begn` undefined) |

### Why `#pragma veriobjc steady begin/end` Is Rejected (Recorded Rationale)

1. **Fights `-Wall -Werror` toolchains without the plugin:** Even if `libVeriObjCPlugin.so` registers a `PragmaHandler`, stock `clang-23 -Wall -Werror` (Task `9.1.2`) and `clangd-23` reject `#pragma veriobjc ...` with `error: unknown pragma ignored [-Werror,-Wunknown-pragmas]`. Requiring `-Wno-unknown-pragmas` carve-outs in differential harnesses and downstream CMake configs violates VeriObjC's zero-friction stock-Clang compatibility rule (`7f.3`).
2. **Fail-open typo hazard:** Under `-w` (or `-Wno-unknown-pragmas`), `#pragma veriobjc steady bigen` is silently ignored and the steady gate never opens. Under `veriObjC(steady_begn);`, token pasting to `_VERIOBJC_ATTR_steady_begn` fails compilation hard even under `-w`.
3. **Single canonical surface (`Task 7f.3` / `VOBJC-META-013`):** `veriObjC(steady_begin);` / `veriObjC(steady_end);` stays inside the single `veriObjC(...)` macro family (`typedef int __veriobjc_steady_begin_gate_t` / `__veriobjc_steady_end_gate_t` carrying `annotate("objc_steady_begin")` / `annotate("objc_steady_end")`).

### Locked Region-Boundary Guardrails (`VOBJC-MEM-033`)

- **Per-`FileID` closure (`#include`-safe by construction):** Every `veriObjC(steady_begin);` must be closed by a matching `veriObjC(steady_end);` within the **same `FileID`**. Unclosed regions at end-of-`FileID` are hard compile errors, proving steady state never leaks into or out of `#include`d files (including `classes/hft_oo_unity.m`).
- **Stray `steady_end` & nested `steady_begin`:** Both fail closed with `VOBJC-MEM-033`.
- **Typo hard-fail under `-w`:** Verified by dedicated negative self-test.

---

## 2. Locked Static-State & Side-Door Rules (`VOBJC-MEM-033`)

To close `LG-004`'s hidden boot $\rightarrow$ steady state channel without forcing idiomatic `.rodata` tables onto the stack:

1. **Deeply-`const` `.rodata` statics are permitted:** A `static` variable (at file scope inside a steady region or function-local inside a steady-region callable) is permitted if its type is **transitively `const` at every level** and **free of `volatile`, `_Atomic`, `_Thread_local`, and ObjC/block pointers**:
   - Allowed: `static const int32_t kBands[4] = ...;`, `static const char * const kLabels[2] = ...;`, `static const struct Pair kPairs[2] = ...;`, `static const fn_nolatency_t kDispatch[2] = ...;`.
   - Rejected: `static uint64_t leak;`, function-local `static uint64_t seq;`, shallow pointer-const `static int * const p = &x;`, non-const pointer `static const int *p;`, `const struct { int *p; }` wrapping a mutable pointee, `volatile const`, `_Atomic`, and `_Thread_local`.
2. **Capability-typed statics (`vcore_set`, `varena_cap`, `vmap_cap`) are permitted** (provided non-`volatile`, non-`_Atomic`, non-`_Thread_local`) and remain governed by the capability regime (`VOBJC-MEM-020` direct-payload ban, `VOBJC-MEM-032` `InitListExpr` forgery seal, `VOBJC-MEM-006`/`033` `@cold` boot reservation quarantine, and `SYS0_CAP_BOOT_SEAL` runtime defense-in-depth).
3. **External mutable-global side-door closed:** Any `DeclRefExpr` inside a function or Objective-C method defined in a steady region referencing a global-storage `VarDecl` defined **outside** the steady region (including `extern` globals) must satisfy the exact same `(isOpaqueCapType || isDeeplyConstStaticType)` rule. Mutable state enters steady code via parameters or object ivars (`7f.4`), never via hidden globals.

---

## 3. Opaque-Capability Seal (`VOBJC-MEM-032`)

- `vcore_set`, `varena_cap` (`<sys0/mem.h>`), and `vmap_cap` (`<sys0/mmu.h>`) carry internal kit tag `__attribute__((annotate("objc_opaque_cap")))` (protected against user spoofing by `VOBJC-META-013`).
- Any `InitListExpr` or `ImplicitValueInitExpr` constructing an `objc_opaque_cap` value outside official kit headers (`{0}`, `{}`, `(varena_cap){{0}}`, `vcore_set arr[2] = {}`, or omitted capability fields in an enclosing struct initializer `struct box b = { .x = 1 }`) fails closed with **`VOBJC-MEM-032`**.
- `SYS0_CAP_BOOT_SEAL` remains in `<sys0/mem.h>` and `<sys0/mmu.h>` as runtime defense-in-depth (e.g. for uninitialized BSS `static vcore_set` read before `@cold` boot reservation).
