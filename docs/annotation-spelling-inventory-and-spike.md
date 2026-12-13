# Task 7f.3 — VeriObjC Annotation Spelling Inventory & Clang 23 `[[veriobjc::cold]]` Spike

> **Status:** Inventory & Empirical Spike Complete (`Task 7f.3` Parts 1–2); **Decision Pending** (gates the `7c.1` execution guide)  
> **Machine-Readable Surface Manifest:** `dialect_surface` in [`docs/spec/stability.json`](./spec/stability.json) (all `23` user-facing annotation spellings graded **`Experimental`**, cross-checked against [`PluginMain.cpp`](../compiler/src/PluginMain.cpp) and [`AstBanChecks.cpp`](../compiler/src/AstBanChecks.cpp) by [`scripts/check_stability_tiers.py`](../scripts/check_stability_tiers.py))

---

## 1. Complete Annotation Spelling Inventory (`39` Plugin Tags + `6` Surface Macros)

Cross-referenced mechanically against `compiler/src/PluginMain.cpp` (`20` `ParsedAttrInfo` registrations), `compiler/src/AstBanChecks.cpp` (`isKnownVeriObjCAnnotation`: `26` exact + `13` prefix `AnnotateAttr` tags = `39` total), `docs/spec/dialect-v0/checks.json`, and all `38` public headers:

### 1.1 User-Facing Dialect Annotations (`23` `AnnotateAttr`-Backed Surface Concepts — Graded `Experimental`)

| # | Concept ID | Conceptual Doc Syntax | Current User Macro(s) | Underlying Plugin / `AnnotateAttr` Tag | Header Usage Today (Outside `rt/`) | Candidate C23 Syntax | `checks.json` Descriptors |
| :---: | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| 1 | `cold` | `@cold` | `veriobjc_cold` | `objc_cold` (`ParsedAttrInfo` + `AnnotateAttr`) | Raw `annotate("objc_cold")` in `sys0/`, `vstd/batch.h`, `host/`, ban corpus | `[[veriobjc::cold]]` | `VOBJC-MEM-007`, `008`, `025`, `026`, `META-012` |
| 2 | `nolatency` | `@nolatency` | `veriobjc_nolatency` | `objc_nolatency` (`ParsedAttrInfo` + `AnnotateAttr`) | `veriobjc_nolatency` in examples; raw `annotate(...)` in ban corpus | `[[veriobjc::nolatency]]` | `VOBJC-DYN-012`, `MEM-002`, `007`, `008`, `023`, `META-012` |
| 3 | `pure` | `@pure` | `veriobjc_pure` | `objc_pure` (`ParsedAttrInfo` + `AnnotateAttr`) | Raw `annotate("objc_pure")` in `<vstd/contracts.h>` & ban corpus | `[[veriobjc::pure]]` | `VOBJC-MEM-007`, `008`, `META-012` |
| 4 | `export` | `@export` | `veriobjc_export` | `objc_export` (`ParsedAttrInfo` + `AnnotateAttr`) | `veriobjc_export` | `[[veriobjc::export]]` | `VOBJC-MEM-022`, `META-006`, `012` |
| 5 | `effect_alloc` | `@alloc` | `veriobjc_effect_alloc` | `objc_effect_alloc` (`ParsedAttrInfo` + `AnnotateAttr`) | `veriobjc_effect_alloc` | `[[veriobjc::effect_alloc]]` | `VOBJC-MEM-008`, `META-012` |
| 6 | `effect_io` | `@io` | `veriobjc_effect_io` | `objc_effect_io` (`ParsedAttrInfo` + `AnnotateAttr`) | Raw `annotate("objc_effect_io")` in `sys0/`, `vstd/batch.h`, `host/` | `[[veriobjc::effect_io]]` | `VOBJC-MEM-008`, `META-012` |
| 7 | `effect_blocking` | `@blocking` | `veriobjc_effect_blocking` | `objc_effect_blocking` (`ParsedAttrInfo` + `AnnotateAttr`) | Raw `annotate("objc_effect_blocking")` in `vstd/batch.h`, `host/` | `[[veriobjc::effect_blocking]]` | `VOBJC-MEM-002`, `008`, `META-012` |
| 8 | `effect_fence` | `@fence` | `veriobjc_effect_fence` | `objc_effect_fence` (`ParsedAttrInfo` + `AnnotateAttr`) | `veriobjc_effect_fence` | `[[veriobjc::effect_fence]]` | `VOBJC-MEM-008`, `META-012` |
| 9 | `effect_shared_retain` | `@shared` | `veriobjc_effect_shared_retain` | `objc_effect_shared_retain` (`ParsedAttrInfo` + `AnnotateAttr`) | `veriobjc_effect_shared_retain` | `[[veriobjc::effect_shared_retain]]` | `VOBJC-MEM-003`, `008`, `META-012` |
| 10 | `sealed` | `@sealed` | ***(none — missing macro!)*** | `objc_sealed` (`ParsedAttrInfo` + `AnnotateAttr`) | `__attribute__((objc_sealed))` & `annotate("objc_sealed")` in `<vstd/vector.h>` | `[[veriobjc::sealed]]` | `VOBJC-DYN-014`, `015`, `017`, `018`, `META-002`, `012` |
| 11 | `final` | `@final` | ***(none — missing macro!)*** | `objc_final` (`ParsedAttrInfo` + `AnnotateAttr`) | `__attribute__((objc_final))` & `annotate("objc_final")` in `<vstd/vector.h>` | `[[veriobjc::final]]` | `VOBJC-DYN-014`, `016`, `META-012` |
| 12 | `consumed` | `@owned` (consumed) | ***(none — missing macro!)*** | `objc_consumed` (`ParsedAttrInfo` + `AnnotateAttr`) | `__attribute__((objc_consumed))` & `annotate("objc_consumed")` | `[[veriobjc::consumed]]` | `VOBJC-MEM-013`, `014`, `015`, `META-012` |
| 13 | `flat` | `@flat` | ***(none — missing macro!)*** | `objc_flat` (`ParsedAttrInfo` + `AnnotateAttr`) | `__attribute__((objc_flat))` & `annotate("objc_flat")` across `vstd/` & examples | `[[veriobjc::flat]]` | `VOBJC-MEM-016`, `017`, `META-012` |
| 14 | `partitioned` | `@partitioned` | `veriobjc_partitioned` (`<vstd/pad.h>`) | `objc_partitioned` (`AnnotateAttr` only; **not** in `PluginMain.cpp`) | `veriobjc_partitioned` (+ `aligned(64)`) | `[[veriobjc::partitioned]]` | `VOBJC-MEM-030`, `META-012` |
| 15 | `vconstexpr` | `vconstexpr` | `vconstexpr` (bundles `static inline`) | `objc_vconstexpr` (`ParsedAttrInfo` + `AnnotateAttr`) | `vconstexpr` & raw `annotate("objc_vconstexpr")` (`veriobjc_clog2`) | `[[veriobjc::vconstexpr]]` | `VOBJC-META-005`, `012` |
| 16 | `vtrait` | `vtrait` | `vtrait` (bundles `static inline`) | `objc_vtrait` (`ParsedAttrInfo` + `AnnotateAttr`) | `vtrait` | `[[veriobjc::vtrait]]` | `VOBJC-META-005`, `012` |
| 17 | `soa` | `@soa` | `veriobjc_soa` (bundles `objc_flat, aligned(64)`) | `objc_soa` (`ParsedAttrInfo` + `AnnotateAttr`) | `veriobjc_soa` / `vsoa_def3` | `[[veriobjc::soa]]` | `VOBJC-MEM-016`, `META-012` |
| 18 | `vvariant` | `vvariant` | `veriobjc_vvariant` (bundles `objc_flat`) | `objc_vvariant` (`ParsedAttrInfo` + `AnnotateAttr`) | `veriobjc_vvariant` | `[[veriobjc::vvariant]]` | `VOBJC-META-009`, `012` |
| 19 | `inplace_only` | `@inplace` | `veriobjc_inplace_only` (bundles `objc_flat`) | `objc_inplace_only` (`ParsedAttrInfo` + `AnnotateAttr`) | `veriobjc_inplace_only` | `[[veriobjc::inplace_only]]` | `VOBJC-MEM-021`, `META-012` |
| 20 | `specialize` | *(banned SFINAE probe)* | `veriobjc_specialize` | `objc_specialize` (`ParsedAttrInfo` + `AnnotateAttr`) | Negative plugin test | `[[veriobjc::specialize]]` | `VOBJC-META-003`, `012` |
| 21 | `hw_kernel` | `@hw_kernel` | `veriobjc_hw_kernel` | `objc_hw_kernel` (`ParsedAttrInfo` + `AnnotateAttr`) | `veriobjc_hw_kernel` & `__attribute__((objc_hw_kernel))` | `[[veriobjc::hw_kernel]]` | `VOBJC-HW-003`, `004`, `META-012` |
| 22 | `pre` | `@pre` | `veriobjc_pre(s)` **and** `vcontract_pre(s)` *(duplicate aliases)* | `objc_pre:<expr>` (`AnnotateAttr` prefix) | Both `veriobjc_pre` (`rt/`) and `vcontract_pre` (`<vstd/contracts.h>`) | `[[veriobjc::pre("...")]]` | `VOBJC-META-011`, `012` |
| 23 | `post` | `@post` | `veriobjc_post(s)` **and** `vcontract_post(s)` *(duplicate aliases)* | `objc_post:<expr>` (`AnnotateAttr` prefix) | Both `veriobjc_post` (`rt/`) and `vcontract_post` (`<vstd/contracts.h>`) | `[[veriobjc::post("...")]]` | `VOBJC-META-011`, `012` |

### 1.2 Non-`AnnotateAttr` Dialect Surface Macros (`6` Constructs)

| Construct | Conceptual Doc Syntax | Actual Code Spelling | Underlying Mechanism |
| :--- | :--- | :--- | :--- |
| Lexical arena scope | `@scoped` / `@arena` | `VERIOBJC_SCOPED_STACK(&stack)` | `__attribute__((cleanup(veriobjc_scope_cleanup)))` |
| Linear move transfer | `@owned` move | `veriobjc_move(x)` | CFG-tracked move helper / zeroing macro (`VOBJC-MEM-013`..`015`) |
| Self-relative offset pointer | `RelPtr` | `__relative(8\|16\|32)` | `struct veriobjc_rel{8,16,32}` (`Frozen` under `VOBJ v1`) |
| Packed / aligned layout | — | `veriobjc_packed`, `veriobjc_aligned(n)`, `valign_cacheline` | GNU `__attribute__((packed))` / `__attribute__((aligned(...)))` |

### 1.3 Internal `vstd` Container Structural Tags (`16` Tags — Never Written Directly by Users)

Emitted strictly inside `vstd` `*_def(...)` macros and consumed by `ContainerChecks.cpp` / `CfgDataflowChecks.cpp`:
- **Exact (`5`):** `objc_variant` (`vvariant_def`), `objc_vresult` (`vresult_def`), `objc_vasync_task` (`vasync_task_def`), `objc_vatomic` (`vatomic_def`), `veriobjc_vvector` (`VVector_decl`).
- **Parameterized Prefix (`11`):** `objc_vflat_map:`, `objc_vhash_flat:`, `objc_interface_by_value:`, `objc_vvector:`, `objc_vbits:`, `objc_vstream:`, `objc_token_shift:`, `objc_kv_arena:`, `objc_spsc_channel:`, `objc_vdma_ring:`, `objc_vblocklist:`.

---

## 2. Empirical Clang 23.1.5 `[[veriobjc::cold]]` Spike Results

Tested live on `clang-23` (`LLVM 23.1.5`, `-std=gnu23 -fblocks -Wall -Wextra -Werror`) by registering `{ParsedAttr::AS_C23, "veriobjc::cold"}` and `{ParsedAttr::AS_CXX11, "veriobjc::cold"}` via `clang::ParsedAttrInfoRegistry` (`handleDeclAttribute` + `IsStmt = 1` / `handleStmtAttribute`, plus a separate `IsType = 1` probe `[[veriobjc::type_cold]]`).

### 2.1 The 6-Target AST Placement Matrix

| # | AST Target | Tested C23 Position | Clang 23 Result | AST Node / Exact Diagnostic |
| :---: | :--- | :--- | :---: | :--- |
| **1** | **C Function** | `[[veriobjc::cold]] void fn(void)` | **PASS** | `FunctionDecl` $\rightarrow$ `AnnotateAttr "objc_cold"` (`veriobjc-check` enforces `@cold` call rule cleanly) |
| **2a** | **ObjC Method (`@interface`)** | `[[veriobjc::cold]] - (int)foo;` *(prefix before `-`)* | **REJECTED** | `error: 'veriobjc::cold' attribute cannot be applied to types` / `expected identifier or '('` |
| **2b** | **ObjC Method (`@implementation`)** | `[[veriobjc::cold]] - (int)add:(int)a to:(int)b { ... }` *(prefix before `-`)* | **SILENT DROP TRAP** | **`rc=0` with ZERO warnings under `-Wall -Wextra -Werror`, and Clang 23 silently discards the attribute (`ObjCMethodDecl` receives NO `AnnotateAttr`)!** |
| **2c** | **ObjC Method (trailing / post-return)** | `- (int)add:(int)a to:(int)b [[veriobjc::cold]];` (and `{ ... }`) | **PASS** | `ObjCMethodDecl` $\rightarrow$ `AnnotateAttr "objc_cold"` in both `@interface` and `@implementation` |
| **3a** | **`@interface` (prefix)** | `[[veriobjc::cold]] @interface Foo` | **PASS** | `ObjCInterfaceDecl` $\rightarrow$ `AnnotateAttr "objc_cold"` |
| **3b** | **`@interface` (mid / trailing)** | `@interface [[veriobjc::cold]] Foo` / `@interface Foo [[veriobjc::cold]]` | **REJECTED** | `error: expected identifier` / `'veriobjc::cold' attribute cannot be applied to types` |
| **4** | **ObjC Ivar / Struct Field** | `[[veriobjc::cold]] int x;` and `int x [[veriobjc::cold]];` | **PASS** | `ObjCIvarDecl` / `FieldDecl` $\rightarrow$ `AnnotateAttr "objc_cold"` |
| **5a** | **Fn-Ptr Typedef / Param (decl pos)** | `[[veriobjc::cold]] typedef void (*cb_t)(void);` / `typedef void (*cb_t [[veriobjc::cold]])(void);` / `void f([[veriobjc::cold]] void (*cb)(void));` | **PASS (on `Decl`)** | Attaches `AnnotateAttr` to `TypedefDecl` or `ParmVarDecl` (not the inner `FunctionProtoType`) |
| **5b** | **Fn-Ptr Typedef (C23 type pos — `7c.1`)** | `typedef void (*cb_t)(void) [[veriobjc::cold]];` and `typedef void (*cb_t)(void) [[veriobjc::type_cold]];` (`IsType=1`) | **REJECTED** | `error: 'veriobjc::type_cold' attribute cannot be applied to types` — Clang 23's `ParsedAttrInfo` plugin API exposes `handleDeclAttribute` and `handleStmtAttribute`, **not** `handleTypeAttribute`. Only Clang's builtin `[[clang::annotate_type("...")]]` attaches to C23 `FunctionProtoType` (`AttributedType`) |
| **6** | **Statement (`for` / `if` / `{}`)** | `[[veriobjc::cold]] for (int i = 0; i < 4; ++i) {}` *(with `IsStmt = 1`)* | **PASS** | `AttributedStmt` $\rightarrow$ `AnnotateAttr "objc_cold"` wrapping `ForStmt` |

### 2.2 Stock Clang 23 `-Werror` & Feature-Detection Probe (`run_ban_corpus_test.sh` Direction 1)

| Spelling / Probe | Stock `clang-23 -std=gnu23 -Werror` (No Plugin) | `clang-23` + `libVeriObjCPlugin.so` | Consequence for Dual-Direction Ban Corpus & `unit_rt_tests` |
| :--- | :---: | :---: | :--- |
| `[[veriobjc::cold]]` | **FAIL** (`error: unknown attribute 'veriobjc::cold' ignored [-Werror,-Wunknown-attributes]`) | **PASS** | Breaks `run_ban_corpus_test.sh` Direction 1 and plugin-free C/C++ test builds unless `-Wno-unknown-attributes` is added to stock-Clang invocations |
| `__attribute__((objc_cold))` *(current `veriobjc_cold` expansion!)* | **FAIL** (`error: unknown attribute 'objc_cold' ignored [-Werror,-Wunknown-attributes]`) | **PASS** | This is why `sys0/`, `vstd/batch.h`, `host/`, and all `49` `examples/banned/valid_objc_*.m` files currently bypass `veriobjc_cold` and write raw `__attribute__((annotate("objc_cold")))`! |
| `__attribute__((annotate("objc_cold")))` | **PASS (`0` warnings)** | **PASS (`VOBJC-META-012` checked)** | Works identically in stock Clang `-Werror` and plugin Clang with zero `#ifdef` |
| `[[clang::annotate("objc_cold")]]` | **PASS (`0` warnings)** | **PASS (`VOBJC-META-012` checked)** | Works in stock Clang `-Werror`, **except** exhibits the same `@implementation` prefix silent-drop trap as `[[veriobjc::cold]]` if placed before `- (ret)sel` |
| `__has_c_attribute(veriobjc::cold)` | Evaluates to **`0`** | Evaluates to **`0`** | **Cannot** be used to conditionalize macros: Clang 23's C23 `__has_c_attribute` preprocessor builtin does not query `ParsedAttrInfoRegistry` plugins (whereas GNU `__has_attribute(objc_cold)` evaluates to `0` on stock Clang and `1` with the plugin) |

### 2.3 Typo Detection Trap (`[[veriobjc::nolatancy]]` vs `veriobjc_nolatancy`)

1. **Raw C23 attribute (`[[veriobjc::nolatancy]] void hot(void)`):**
   - Clang discards unknown `[[veriobjc::...]]` attributes in Sema **before** attaching anything to the AST, so `VeriObjCVisitor::VisitDecl` (`VOBJC-META-012`) never sees the typo.
   - Without `-Werror` / `-Werror=unknown-attributes`, compilation **succeeds (`rc=0`)** with only `warning: unknown attribute 'veriobjc::nolatancy' ignored [-Wunknown-attributes]`, **silently disabling `@nolatency` verification** unless `veriobjc-cc` forces `-Werror=unknown-attributes` on every invocation.
2. **Macro spelling (`veriobjc_nolatancy void hot(void)`):**
   - Because `veriobjc_nolatancy` is an unexpanded C identifier before `void`, **every C/Objective-C compiler unconditionally fails parsing with a hard syntax error** regardless of `-W*` flags.
   - Furthermore, if all `veriobjc_*` macros in `rt/include/veriobjc_runtime.h` expand to `__attribute__((annotate("objc_...")))` instead of `__attribute__((objc_...))`, then `sys0/`, `vstd/`, `host/`, examples, tests, **and** `examples/banned/valid_objc_*.m` can all write the single canonical `veriobjc_*` spelling and pass **stock Clang `-Werror` (without `-Wno-unknown-attributes`)** AND `veriobjc-check`!

### 2.4 Real-Code Ergonomics Comparison (`examples/lowlatency/pipeline.m` & `feed_book_pipeline.h`)

```objc
// (A) Macro form (53 chars on multi-effect cold worker; 45 chars with contract):
veriobjc_cold veriobjc_effect_io veriobjc_effect_blocking
static bool cold_side_drain_with_yield(struct hft_pipeline_ctx *pipe);

veriobjc_pre("val >= 0 && val <= 1000")
veriobjc_post("result >= 10 && result <= 1010")
veriobjc_pure int32_t add_fixed_offset(int32_t val);

// (B) Raw C23 [[veriobjc::...]] form (63 chars; requires trailing placement on ObjC methods):
[[veriobjc::cold, veriobjc::effect_io, veriobjc::effect_blocking]]
static bool cold_side_drain_with_yield(struct hft_pipeline_ctx *pipe);

- (bool)drainOnce:(uint32_t *)outCount [[veriobjc::cold, veriobjc::effect_io]];
// WARNING: [[veriobjc::cold]] - (bool)drainOnce:... in @implementation SILENTLY DROPS the attribute in Clang 23!
```

*Note on composite macros:* Four existing macros (`veriobjc_partitioned`, `veriobjc_soa`, `vconstexpr`, `vtrait`) bundle standard C modifiers (`aligned(64)` or `static inline`) alongside the VeriObjC tag, and `7c.1` effect-carrying function-pointer types cannot use plugin `[[veriobjc::...]]` in C23 type position (`IsType` limitation in §2.1 #5b) whereas a macro `veriobjc_fn_effect(...)` can wrap `[[clang::annotate_type("...")]]` transparently.

---

## 2.5 Option `A+` (`veriObjC(...)`) Confirmation Spike & `clangd-23` Probe (7 Dec Update)

Following the maintainer's `Option A+` addition in [`execution_guide-fixed-before-p8.md`](../execution_guide-fixed-before-p8.md#L121-L139), we prototyped and empirically tested `veriObjC(...)` across all 6 confirmation-spike checks under stock `clang-23 -std=gnu23 -fblocks -Wall -Wextra -Wpedantic -Werror`, `libVeriObjCPlugin.so` (`--smt-verify --smt-report`), and `/usr/bin/clangd-23 --check`.

### Key Implementation Refinement Discovered in the Spike (Space-Concatenated Per-Token Expansion)

Instead of wrapping an outer `__attribute__(( ... ))` around comma-separated inner tokens (where a typo `veriObjC(nolatancy)` becomes `__attribute__((_VERIOBJC_ATTR_nolatancy))` and degrades to `-Wunknown-attributes` if `-Werror` is off), each `_VERIOBJC_ATTR_<tok>` expands to a **complete** `__attribute__((annotate("objc_...")))` (or `[[clang::annotate_type("objc_...")]]` for `fn_effect(...)`) and `_VERIOBJC_MAP_N` space-concatenates them:

```c
#define _VERIOBJC_ATTR_cold                 __attribute__((annotate("objc_cold")))
#define _VERIOBJC_ATTR_nolatency            __attribute__((annotate("objc_nolatency")))
#define _VERIOBJC_ATTR_pure                 __attribute__((annotate("objc_pure")))
#define _VERIOBJC_ATTR_effect_io            __attribute__((annotate("objc_effect_io")))
#define _VERIOBJC_ATTR_effect_blocking      __attribute__((annotate("objc_effect_blocking")))
#define _VERIOBJC_ATTR_sealed               __attribute__((annotate("objc_sealed")))
#define _VERIOBJC_ATTR_final                __attribute__((annotate("objc_final")))
#define _VERIOBJC_ATTR_consumed             __attribute__((annotate("objc_consumed")))
#define _VERIOBJC_ATTR_flat                 __attribute__((annotate("objc_flat")))
#define _VERIOBJC_ATTR_partitioned          __attribute__((annotate("objc_partitioned"), aligned(64)))
#define _VERIOBJC_ATTR_aligned(n)           __attribute__((aligned(n)))
#define _VERIOBJC_ATTR_pre(cond_str)        __attribute__((annotate("objc_pre:" cond_str)))
#define _VERIOBJC_ATTR_post(cond_str)       __attribute__((annotate("objc_post:" cond_str)))
#define _VERIOBJC_ATTR_fn_effect(...)       veriObjC_fn_effect(__VA_ARGS__)
```

This single structural choice delivers **three properties simultaneously**:
1. **Unconditional typo hard-failure even with `-w` (warnings disabled) and no plugin:** `veriObjC(nolatancy) void f(void)` leaves bare `_VERIOBJC_ATTR_nolatancy` in the C token stream (`error: unknown type name '_VERIOBJC_ATTR_nolatancy'`), and `veriObjC(fn_effect(nolatancy))` leaves `_VERIOBJC_TY_nolatancy` (`error: expected ';' after top level declarator`).
2. **Parameterized items (`pre("...")`, `post("...")`, `aligned(64)`, and Phase 8 `where("...")`) compose directly inside `veriObjC(...)`:** In C23 token pasting, `_VERIOBJC_ATTR_ ## pre("x > 0")` pastes `_VERIOBJC_ATTR_` with the leading identifier token `pre` $\rightarrow$ `_VERIOBJC_ATTR_pre("x > 0")` with **zero `-Wpedantic` warnings**, avoiding `veriObjC(pre, "...")`'s comma-hijacking problem and eliminating any need for a separate `veriObjC_pre` macro family.
3. **`7c.1` C23 type attributes (`[[clang::annotate_type(...)]]`) can live inside `veriObjC(fn_effect(...))` or `veriObjC_fn_effect(...)`** because there is no outer GNU `__attribute__((...))` wrapper prohibiting C23 `[[...]]` expansion.

### 6-Point `A+` Confirmation Spike Matrix

| # | Check (`plan-fixed-before-p8.md` §7f.3) | Tested Code | Stock `clang-23 -Wpedantic -Werror` | `veriobjc-check` (+ Z3) | AST / `clangd-23` Result |
| :---: | :--- | :--- | :---: | :---: | :--- |
| **1** | **Variadic $N$-token expansion** | `veriObjC(cold, effect_io, effect_blocking) void cold_worker_drain(void) {}` *(42 chars vs 57)* | **PASS (`rc=0`)** | **PASS (`rc=0`)** | `FunctionDecl` carries 3 `AnnotateAttr`s: `"objc_cold"`, `"objc_effect_io"`, `"objc_effect_blocking"`. Typo `veriObjC(nolatancy)` fails loud (`rc=1`) even under `-w`. |
| **2** | **Trailing placement on ObjC methods (`@interface` & `@implementation`)** | `- (bool)resetCold:(uint32_t)seed veriObjC(cold, effect_io);` and `{ ... }` on `veriObjC(sealed)` / `veriObjC(sealed, final)` classes | **PASS (`rc=0`)** | **PASS (`rc=0`)** | Both `@interface` and `@implementation` `ObjCMethodDecl` nodes carry `AnnotateAttr "objc_cold"` and `"objc_effect_io"`. **Rule:** trailing-only on ObjC methods. |
| **3** | **Prefix placement on `@implementation` method fails loud** | `veriObjC(cold) - (int)foo { return 1; }` inside `@implementation` | **FAIL LOUD (`rc=1`)** | **FAIL LOUD (`rc=1`)** | `error: expected identifier or '('` + `[-Werror,-Wincomplete-implementation]` (zero silent-drop risk). |
| **4** | **String contracts (`pre`/`post`)** | (4a) `veriObjC(pure, pre("val >= 0 && val <= 1000"), post("result >= 10 && result <= 1010"))` vs (4b) `veriObjC_pre(...)` | **PASS (`rc=0`, `0` `-Wpedantic` warnings)** | **PASS (`Z3 UNSAT_PROVEN` on both)** | **(4a) `veriObjC(pre("..."), post("..."))` recommended:** composes in one `veriObjC(...)` list alongside `pure`/`nolatency` (and future Phase 8 `where("...")`), protects inner commas in parens, and kills both `veriobjc_pre` and `vcontract_pre` with zero extra top-level macro names. |
| **5** | **`7c.1` C23 function-pointer type proving ground** | `typedef uint32_t (*steady_poll_fn)(void *, uint64_t) veriObjC_fn_effect(nolatency);` & `veriObjC(fn_effect(cold, effect_io, effect_blocking))` | **PASS (`rc=0`)** | **PASS (`rc=0`)** | `TypedefDecl` $\rightarrow$ `PointerType` $\rightarrow$ `ParenType` $\rightarrow$ nested `AttributedType [[clang::annotate_type(...)]]` wrapping `FunctionProtoType`. Typo fails even under `-w`. |
| **6** | **`clangd-23` & Ban-Corpus Direction 1** | `clangd-23 --compile-commands-dir=... --check=all_a_plus_valid.m` | **PASS (`rc=0`)** | — | `clangd-23`: `All checks completed, 0 errors`. Ban-corpus Direction 1 (`-std=gnu23 -fblocks -fobjc-exceptions -Werror`) passes with zero flag changes. |

### Open Micro-Choices Within `Option A+` — **All 3 Confirmed & Closed (7 Dec 2026)**

1. **Contracts — Confirmed: nested `veriObjC(pre("..."), post("..."))`:**
   - Phase 8's upcoming `veriObjC(where("..."))` slots into the exact same nested functional form without minting a new spelling family, and both duplicate aliases (`veriobjc_pre`/`post` and `vcontract_pre`/`post`) are retired.
2. **`7c.1` function-type effects — Confirmed: unified `veriObjC(fn_effect(...))` + private `_VERIOBJC_*` namespace:**
   - User code has strictly **one** annotation entry point (`veriObjC(...)`); no separate public `veriObjC_fn_effect(...)` macro is exposed. All `_VERIOBJC_*` plumbing inside `rt/include/veriobjc_runtime.h` is private and rejected in user/header code by `VOBJC-META-013`.
3. **`vconstexpr` / `vtrait` — Confirmed: kept as declaration keywords routing through `veriObjC(...)`:**
   - `#define vconstexpr veriObjC(vconstexpr) static inline` and `#define vtrait veriObjC(vtrait) static inline` preserve mandatory `static inline` linkage for header-only definitions while keeping the inner annotation canonical (documented alongside `VERIOBJC_SCOPED_STACK` and layout keywords `veriobjc_soa`, `veriobjc_vvariant`, `veriobjc_inplace_only`, `veriobjc_partitioned` in the notation legend).
4. **Objective-C method placement rule — Confirmed & documented:**
   - Always place `veriObjC(...)` in **trailing** position on Objective-C methods in both `@interface` and `@implementation` (`- (int)foo veriObjC(nolatency);`); prefix placement before `-`/`+` fails loud at compile time.
5. **Enforcement & friction log closure:**
   - Enforced at compile time by **`VOBJC-META-013`** (`compiler/src/AstBanChecks.cpp`, [`test_banned_noncanonical_annotation_spelling.m`](../tests/plugin/negative/test_banned_noncanonical_annotation_spelling.m), [`valid_objc_noncanonical_annotation_spelling.m`](../examples/banned/valid_objc_noncanonical_annotation_spelling.m)) and showcased in [`canonical_veriobjc_annotations.m`](../examples/canonical_veriobjc_annotations.m); logged as **`LG-009`** in [`docs/veriobjc-lowlatency-frictions.md`](./veriobjc-lowlatency-frictions.md).

---

## 3. Bundled Maintainer Decision Table (`Task 7f.3` — Updated with `Option A+`)

| Decision Row | Option A+ *(Recommended in `plan-fixed-before-p8.md` & Confirmed by Spike)* | Option A *(Flat `veriobjc_*` Macros)* | Option B *(Raw `[[veriobjc::...]]`)* |
| :--- | :--- | :--- | :--- |
| **1. Canonical Code Spelling** | **`veriObjC(...)` variadic token-dispatched macro** (`veriObjC(cold, effect_io, effect_blocking)`, `veriObjC(sealed, final)`, `veriObjC(pure, pre("..."), post("..."))`, `veriObjC(fn_effect(nolatency))`), expanding per-token to space-concatenated `__attribute__((annotate("objc_...")))` / `[[clang::annotate_type(...)]]` (arity up to 16). Retires flat `veriobjc_*`, `vcontract_pre`/`post`, and raw `__attribute__((objc_*))` / `annotate("objc_*")` outside `rt/include/veriobjc_runtime.h`. | Keep flat `veriobjc_*` macros (`veriobjc_cold`, `veriobjc_sealed`, ...) expanding to `__attribute__((annotate("objc_...")))`. | Switch user code to raw `[[veriobjc::...]]` (suffers `@implementation` prefix silent-drop trap, fails stock-Clang `-Werror`, cannot annotate `7c.1` C23 function types). |
| **2. `@`-Notation in Docs & Diagnostics (`@cold`, `@nolatency`, `@sealed`)** | **Explicit conceptual-syntax legend in `README.md` & `docs/spec/dialect-v0/README.md`:** prose/tables may use `@cold` as conceptual shorthand defined in the legend; all code blocks and diagnostic fix-hints use `veriObjC(cold)` (`"@cold function ... mark caller 'veriObjC(cold)'"`). | Same legend, using `veriobjc_cold` in code/fix-hints. | Retire `@`-notation completely from prose, `README.md`, and diagnostics. |
| **3. `objc_sealed` / `objc_final` / `objc_consumed` / `objc_flat` Namespace** | **Fold all four into `veriObjC(...)`** (`veriObjC(sealed)`, `veriObjC(final)`, `veriObjC(consumed)`, `veriObjC(flat)`), enforced by a new `checks.json` canonical-spelling check rejecting non-canonical spellings outside runtime headers. | Bring into `veriobjc_sealed` / `veriobjc_final` / `veriobjc_consumed` / `veriobjc_flat`. | Keep `objc_sealed` / `objc_final` separate. |
