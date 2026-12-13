# First-Week Errors in VeriObjC

Every VeriObjC compiler diagnostic begins with its normative check ID (`[<ID>]`) and prints
the catalog's approved replacement plus a `veriobjc-cc --explain <ID>` pointer right in the terminal.

Run `veriobjc-cc --explain <ID>` at any time to inspect the rule, approved replacement, and passing example(s)
from [`docs/spec/dialect-v0/checks.json`](./spec/dialect-v0/checks.json).

> **CI Verification:** Every before/after pair and terminal block on this page is compiled and diffed against
> live `libVeriObjCPlugin.so` output by `tests/integration/check_diag_registry.sh` (`Task 7u.5`).

---

<!-- veriobjc-error-case: VOBJC-DYN-001 -->
## 1. Untyped `id` Object Pointer (`VOBJC-DYN-001`)

VeriObjC lowers every message send at compile time without `objc_msgSend`, so untyped `id` pointers have no static dispatch table.

**Before (rejected):**

```objc
#include <veriobjc_runtime.h>

void route_untyped(id pkt) {
    (void)pkt;
}
```

**Terminal output (`veriobjc-cc -fsyntax-only snippet.m`):**

```text
snippet.m:3:23: error: [VOBJC-DYN-001] VeriObjC Violation: Banned use of generic 'id' type. Use strict nominal object typing.
snippet.m:3:23: note: VeriObjC approved replacement: Concrete nominal class pointers or veriObjC(sealed) protocols (see 'veriobjc-cc --explain VOBJC-DYN-001')
```

**After (compiles `-Werror`-clean — run `veriobjc-cc --explain VOBJC-DYN-001` for full catalog entry):**

```objc
#include <veriobjc_runtime.h>

__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface OrderPacket {
@public
    uint32_t order_id;
}
@end

@implementation OrderPacket
@end

void route_typed(OrderPacket *pkt) {
    (void)pkt;
}
```

---

<!-- veriobjc-error-case: VOBJC-DYN-002 -->
## 2. Inheriting from `NSObject` (`VOBJC-DYN-002`)

VeriObjC targets freestanding hardware and deterministic Linux cores without Apple Foundation or GNUstep runtime metadata.

**Before (rejected):**

```objc
#include <veriobjc_runtime.h>

@interface NSObject
@end

veriObjC(sealed, final)
@interface FeedDecoder : NSObject
@end
```

**Terminal output (`veriobjc-cc -fsyntax-only snippet.m`):**

```text
snippet.m:7:12: error: [VOBJC-DYN-002] VeriObjC Violation: Banned inheritance from 'NSObject'. VeriObjC classes are freestanding and must not inherit from the dynamic Apple runtime.
snippet.m:7:12: note: VeriObjC approved replacement: Freestanding veriObjC(sealed) or veriObjC(sealed, final) root classes (see 'veriobjc-cc --explain VOBJC-DYN-002')
```

**After (compiles `-Werror`-clean — run `veriobjc-cc --explain VOBJC-DYN-002` for full catalog entry):**

```objc
#include <veriobjc_runtime.h>

__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface FeedDecoder {
@public
    uint32_t frames_decoded;
}
@end

@implementation FeedDecoder
@end
```

---

<!-- veriobjc-error-case: VOBJC-DYN-005 -->
## 3. Silent `nil` Messaging on `_Nullable` Pointer (`VOBJC-DYN-005`)

Stock Objective-C silently turns `[nil msg]` into a zero return; VeriObjC rejects unproven/nullable receivers so dropped work is never hidden.

**Before (rejected):**

```objc
#include <veriobjc_runtime.h>

__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface QuoteStage
- (uint32_t)step veriObjC(nolatency);
@end

@implementation QuoteStage
- (uint32_t)step { return 1u; }
@end

uint32_t poll_nullable(QuoteStage * _Nullable stage) {
    return [stage step];
}
```

**Terminal output (`veriobjc-cc -fsyntax-only snippet.m`):**

```text
snippet.m:14:12: error: [VOBJC-DYN-005] VeriObjC Violation: Banned nil messaging on unproven pointer; prove non-null or use vvariant.
snippet.m:14:12: note: VeriObjC approved replacement: Explicit non-null proof or vvariant sum types (see 'veriobjc-cc --explain VOBJC-DYN-005')
```

**After (compiles `-Werror`-clean — run `veriobjc-cc --explain VOBJC-DYN-005` for full catalog entry):**

```objc
#include <veriobjc_runtime.h>

__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface QuoteStage
- (uint32_t)step veriObjC(nolatency);
@end

@implementation QuoteStage
- (uint32_t)step { return 1u; }
@end

uint32_t poll_nonnull(QuoteStage * _Nonnull stage) {
    return [stage step];
}
```

---

<!-- veriobjc-error-case: VOBJC-DYN-015 -->
## 4. Unsealed Polymorphic Inheritance (`VOBJC-DYN-015`)

Every polymorphic base class must declare `veriObjC(sealed)` (and concrete leaves `veriObjC(sealed, final)`) so the compiler can emit a bounded `switch` over 16-bit type tags.

**Before (rejected):**

```objc
#include <veriobjc_runtime.h>

__attribute__((objc_root_class))
@interface StageBase
- (uint32_t)run;
@end

@interface GainStage : StageBase
@end
```

**Terminal output (`veriobjc-cc -fsyntax-only snippet.m`):**

```text
snippet.m:4:12: error: [VOBJC-DYN-015] VeriObjC Violation: Polymorphic class 'StageBase' in an inheritance hierarchy must be marked 'veriObjC(sealed)'.
snippet.m:4:12: note: VeriObjC approved replacement: veriObjC(sealed) on base classes and veriObjC(sealed, final) on leaves (see 'veriobjc-cc --explain VOBJC-DYN-015')
```

**After (compiles `-Werror`-clean — run `veriobjc-cc --explain VOBJC-DYN-015` for full catalog entry):**

```objc
#include <veriobjc_runtime.h>

__attribute__((objc_root_class))
veriObjC(sealed)
@interface StageBase
- (uint32_t)run;
@end

@implementation StageBase
- (uint32_t)run { return 0u; }
@end

veriObjC(sealed, final)
@interface GainStage : StageBase
- (uint32_t)run;
@end

@implementation GainStage
- (uint32_t)run { return 4u; }
@end
```

---

<!-- veriobjc-error-case: VOBJC-DYN-019 -->
## 5. Missing Effect Restatement on Subclass Override (`VOBJC-DYN-019`)

Subclass overrides must explicitly restate base effect/phase guarantees (`veriObjC(nolatency)`, `veriObjC(pure)`, `veriObjC(cold)`) and cannot widen permissions.

**Before (rejected):**

```objc
#include <veriobjc_runtime.h>

__attribute__((objc_root_class))
veriObjC(sealed)
@interface PollableBase
- (uint32_t)poll veriObjC(nolatency);
@end

@implementation PollableBase
- (uint32_t)poll { return 0u; }
@end

veriObjC(sealed, final)
@interface TimerPollable : PollableBase
- (uint32_t)poll;
@end

@implementation TimerPollable
- (uint32_t)poll { return 1u; }
@end
```

**Terminal output (`veriobjc-cc -fsyntax-only snippet.m`):**

```text
snippet.m:15:1: error: [VOBJC-DYN-019] VeriObjC Violation: Method override contract mismatch: '-[TimerPollable poll]' at 15:1 omits required 'veriObjC(nolatency)' from '-[PollableBase poll]'; overrides must explicitly restate base/protocol annotations.
snippet.m:15:1: note: VeriObjC approved replacement: Explicitly restate base/protocol veriObjC(...) constraints on every subclass override without widening effects (see 'veriobjc-cc --explain VOBJC-DYN-019')
```

**After (compiles `-Werror`-clean — run `veriobjc-cc --explain VOBJC-DYN-019` for full catalog entry):**

```objc
#include <veriobjc_runtime.h>

__attribute__((objc_root_class))
veriObjC(sealed)
@interface PollableBase
- (uint32_t)poll veriObjC(nolatency);
@end

@implementation PollableBase
- (uint32_t)poll { return 0u; }
@end

veriObjC(sealed, final)
@interface TimerPollable : PollableBase
- (uint32_t)poll veriObjC(nolatency);
@end

@implementation TimerPollable
- (uint32_t)poll { return 1u; }
@end
```

---

<!-- veriobjc-error-case: VOBJC-MEM-001 -->
## 6. Escaping `VERIOBJC_SCOPED_STACK` Reference (`VOBJC-MEM-001`)

`VERIOBJC_SCOPED_STACK` rewinds the arena pointer in a single store at block exit; returning or stashing a pointer rooted in that scope would dangle.

**Before (rejected):**

```objc
#include <veriobjc_runtime.h>

uint32_t *escape_scratch_word(struct veriobjc_stack *arena) {
    VERIOBJC_SCOPED_STACK(arena);
    uint32_t *slot = (uint32_t *)veriobjc_stack_alloc(arena, sizeof(uint32_t));
    if (slot) {
        *slot = 42u;
    }
    return slot;
}
```

**Terminal output (`veriobjc-cc -fsyntax-only snippet.m`):**

```text
snippet.m:9:5: error: [VOBJC-MEM-001] VeriObjC Violation: Escaping data-stack reference 'slot' (rooted at scope depth 1) escapes to caller return value in function 'escape_scratch_word' at line 9.
snippet.m:9:5: note: VeriObjC approved replacement: Keep references within VERIOBJC_SCOPED_STACK lifetime, copy flat values out, or use veriobjc_gen_pool handles (see 'veriobjc-cc --explain VOBJC-MEM-001')
```

**After (compiles `-Werror`-clean — run `veriobjc-cc --explain VOBJC-MEM-001` for full catalog entry):**

```objc
#include <veriobjc_runtime.h>

uint32_t reduce_scratch_word(struct veriobjc_stack *arena) {
    VERIOBJC_SCOPED_STACK(arena);
    uint32_t *slot = (uint32_t *)veriobjc_stack_alloc(arena, sizeof(uint32_t));
    if (!slot) {
        return 0u;
    }
    *slot = 42u;
    return *slot;
}
```

---

<!-- veriobjc-error-case: VOBJC-MEM-006 -->
## 7. Calling a `veriObjC(cold)` Function Outside Boot/Cold Code (`VOBJC-MEM-006`)

Boot calibration, capability reservation, and host file I/O are quarantined to `veriObjC(cold)` so steady paths cannot accidentally invoke setup routines.

**Before (rejected):**

```objc
#include <veriobjc_runtime.h>

veriObjC(cold)
static uint32_t load_boot_seed(void) {
    return 99u;
}

veriObjC(nolatency)
uint32_t steady_tick(void) {
    return load_boot_seed();
}
```

**Terminal output (`veriobjc-cc -fsyntax-only snippet.m`):**

```text
snippet.m:10:12: error: [VOBJC-MEM-006] VeriObjC Violation: @cold function 'load_boot_seed' cannot be called from non-@cold function 'steady_tick'; mark the caller 'veriObjC(cold)'.
snippet.m:10:12: note: VeriObjC approved replacement: Quarantine boot calibration, capability reservation, and host file staging inside veriObjC(cold) functions (see 'veriobjc-cc --explain VOBJC-MEM-006')
```

**After (compiles `-Werror`-clean — run `veriobjc-cc --explain VOBJC-MEM-006` for full catalog entry):**

```objc
#include <veriobjc_runtime.h>

veriObjC(cold)
static uint32_t load_boot_seed(void) {
    return 99u;
}

veriObjC(nolatency)
uint32_t steady_tick(uint32_t cached_seed) {
    return cached_seed + 1u;
}

veriObjC(cold)
uint32_t boot_and_run_once(void) {
    uint32_t seed = load_boot_seed();
    return steady_tick(seed);
}
```

---

<!-- veriobjc-error-case: VOBJC-MEM-010 -->
## 8. Blocking OS Call Inside `veriObjC(nolatency)` (`VOBJC-MEM-010`)

Blocking syscalls (`read`, `write`, `recv`, `send`, `sleep`, `usleep`) break bounded tail latency on `veriObjC(nolatency)` paths.

**Before (rejected):**

```objc
#include <veriobjc_runtime.h>

extern long read(int fd, void *buf, unsigned long count);

veriObjC(nolatency)
long steady_poll_bad(int fd, uint32_t *out_msg) {
    return read(fd, out_msg, sizeof(*out_msg));
}
```

**Terminal output (`veriobjc-cc -fsyntax-only snippet.m`):**

```text
snippet.m:7:12: error: [VOBJC-MEM-010] VeriObjC Violation: Banned blocking I/O in @nolatency context: 'read' disrupts deterministic execution.
snippet.m:7:12: note: VeriObjC approved replacement: Non-blocking vdma_ring, vspsc_channel, vrunloop_step, and vtimer_spin_until (see 'veriobjc-cc --explain VOBJC-MEM-010')
```

**After (compiles `-Werror`-clean — run `veriobjc-cc --explain VOBJC-MEM-010` for full catalog entry):**

```objc
#include <veriobjc_runtime.h>
#include <vstd/channel.h>

vspsc_channel_def(SteadyMsgQueue4, uint32_t, 4);

veriObjC(nolatency)
bool steady_poll_nonblocking(SteadyMsgQueue4 *rx_q, uint32_t *out_msg) {
    return vspsc_channel_recv(rx_q, out_msg);
}
```

---

<!-- veriobjc-error-case: VOBJC-MEM-014 -->
## 9. Unchecked `vresult` `.value` Unwrap (`VOBJC-MEM-014`)

`vresult` replaces C exceptions and sentinel values; reading `.value` requires a dominating `.is_ok` branch proof in the CFG.

**Before (rejected):**

```objc
#include <veriobjc_runtime.h>
#include <vstd/result.h>

vresult_def(ParseRes, uint32_t, uint32_t);

uint32_t unwrap_unchecked(ParseRes res) {
    return res.value;
}
```

**Terminal output (`veriobjc-cc -fsyntax-only snippet.m`):**

```text
snippet.m:7:16: error: [VOBJC-MEM-014] VeriObjC Violation: Unchecked vresult access on 'res': '.value' may only be accessed after proving '.is_ok' in an enclosing branch.
snippet.m:7:16: note: VeriObjC approved replacement: Guard '.value' reads with if (res.is_ok) or if (!res.is_ok) return (see 'veriobjc-cc --explain VOBJC-MEM-014')
```

**After (compiles `-Werror`-clean — run `veriobjc-cc --explain VOBJC-MEM-014` for full catalog entry):**

```objc
#include <veriobjc_runtime.h>
#include <vstd/result.h>

vresult_def(ParseRes, uint32_t, uint32_t);

uint32_t unwrap_checked(ParseRes res) {
    if (!vresult_is_ok(res)) {
        return 0u;
    }
    return res.value;
}
```

---

<!-- veriobjc-error-case: VOBJC-META-013 -->
## 10. Non-Canonical Raw `annotate(...)` or `_VERIOBJC_*` Spelling (`VOBJC-META-013`)

All user annotations must go through `veriObjC(...)` (or official kit macros) so dialect checks cannot be bypassed or spoofed via raw Clang attributes.

**Before (rejected):**

```objc
#include <veriobjc_runtime.h>

__attribute__((annotate("objc_nolatency")))
uint32_t raw_annotated_step(uint32_t x) {
    return x + 1u;
}
```

**Terminal output (`veriobjc-cc -fsyntax-only snippet.m`):**

```text
snippet.m:3:16: error: [VOBJC-META-013] VeriObjC Violation: Non-canonical VeriObjC annotation spelling 'objc_nolatency' on 'raw_annotated_step' at 3:16; use canonical 'veriObjC(nolatency)' (and never reference private '_VERIOBJC_*' plumbing directly).
snippet.m:3:16: note: VeriObjC approved replacement: Single canonical veriObjC(...) surface (plus whitelisted vconstexpr/vtrait/layout keywords and rt/vstd *_def macros including vrunloop_sealed_def) (see 'veriobjc-cc --explain VOBJC-META-013')
```

**After (compiles `-Werror`-clean — run `veriobjc-cc --explain VOBJC-META-013` for full catalog entry):**

```objc
#include <veriobjc_runtime.h>

veriObjC(nolatency)
uint32_t canonical_step(uint32_t x) {
    return x + 1u;
}
```
