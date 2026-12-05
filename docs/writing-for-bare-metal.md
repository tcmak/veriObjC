# Writing VeriObjC for Bare Metal & Kernels

VeriObjC compiles Objective-C directly to freestanding machine code with **zero `libobjc`**, **zero `libc`**, **zero dynamic dispatch**, and **zero heap allocation**. Every `@sealed` or `@final` class hierarchy is lowered at compile time to static direct calls or tag-switched jump tables, and every object or container lives inside caller-owned arenas.

This guide shows how to write, compile, link, and audit VeriObjC programs for bare-metal firmware, OS kernels, DMA engines, and strict no-OS environments.

---

## 1. Compiler Flags & Include Boundaries

To compile a translation unit for bare metal, strip both the C standard library headers and the SSE/floating-point register file, and exclude `host/` from the include search path:

```bash
clang-23 -std=gnu23 -O2 \
  -ffreestanding -nostdlibinc -mno-sse -nostdlib -fno-stack-protector \
  -Wall -Wextra -Werror -fblocks -Wno-objc-root-class \
  -Xclang -load -Xclang build/libVeriObjCPlugin.so \
  -Xclang -add-plugin -Xclang veriobjc-check \
  -fpass-plugin=build/libVeriObjCPlugin.so \
  -Irt/include -Ivstd/include -Isys0/include -Ihw/include \
  -c my_kernel_unit.m -o my_kernel_unit.o
```

| Flag | What It Guarantees |
| :--- | :--- |
| `-ffreestanding` | Sets `__STDC_HOSTED__ == 0` and disables hosted library assumptions (`printf`, `malloc`, etc.). |
| `-nostdlibinc` | Removes `/usr/include` from Clang's search path while keeping compiler-supplied `<stdint.h>`, `<stddef.h>`, and `<stdbool.h>`. Accidental `#include <stdio.h>` or `<pthread.h>` fails immediately. |
| `-mno-sse` | Forbids XMM/SSE register generation on x86-64 so ISR and kernel entry paths never corrupt un-saved floating-point/vector state. |
| `-nostdlib` | Omits `crt1.o`, `libc`, `libgcc_s`, and `libobjc` at link time. |
| `-fpass-plugin=...` | Runs VeriObjC's LLVM IR lowering pass so `[node handleFrame:...]` on `@sealed`/`@final` classes compiles to direct calls or static tag switches—zero `objc_msgSend`. |

---

## 2. The Five-Layer Architecture (`host/` Stays Off Target)

VeriObjC partitions headers into five strict layers enforced by [`check_vstd_cohesion.sh`](../tests/integration/check_vstd_cohesion.sh) and [`check_bare_metal_freestanding.sh`](../tests/integration/check_bare_metal_freestanding.sh):

```mermaid
flowchart BT
    RT["rt/ — Micro-runtime, veriobjc_stack, vpool, RelPtr, VOBJ v1, vticks/vns"]
    VSTD["vstd/ — Pure containers, channels, DMA rings, timer wheel, runloop, journal"]
    SYS0["sys0/ — Cycle counters, fences, MMU PTE/DMA types, boot capabilities"]
    HW["hw/ — Non-blocking driver-as-library peripherals"]
    HOST["host/ — Bench harness, Z3 bridge, file staging, offline replay (HOSTED ONLY)"]

    VSTD --> RT
    SYS0 --> RT
    HW --> SYS0
    HW --> RT
    HOST -.->|"excluded on bare metal"| RT
```

- **Safe on bare metal (`27` headers):** `rt/`, `vstd/`, `sys0/`, and `hw/`. None of these layers ever `#include` POSIX or hosted libc headers.
- **Hosted-only (`host/`):** `<host/bench_harness.h>`, `<host/latency_gate.h>`, `<host/survivor_report.h>`, `<host/smt_bridge.h>`, `<host/journal_replay.h>`, and `<veriobjc_host_io.h>` run on developer workstations or offline audit tools—never link or `-Ihost/include` them into firmware or kernel targets.

---

## 3. Hardware Substrate (`sys0/`)

`sys0/` wraps architectural instructions and memory-mapping primitives as typed inline C functions:

- **`<sys0/time.h>` — Clock Domains & Calibration:**
  - `vticks` (hardware cycle counter ticks via `sys0_read_ticks()` / `sys0_rdtsc()` + `sys0_lfence()`) and `vns` (nanoseconds) are distinct strong types (`vstrong_def`). Mixing `vticks` and `vns` is a compile-time type error.
  - `sys0_clock_cal_init(&cal, tsc_hz, epoch)` runs once during `@cold` boot to pin the integer ratio `(numer, denom)` without floating-point math; steady paths call `sys0_ticks_to_ns(&cal, delta)` with overflow-safe 64-bit integer decomposition.
- **`<sys0/mem.h>` — Byte Operations & Non-Temporal Stores:**
  - `sys0_memset`, `sys0_memcpy`, `sys0_memcmp`, and cache-bypassing `sys0_memcpy_nt` (`__builtin_nontemporal_store`).
- **`<sys0/mmu.h>` — Distinct Address-Space Regions:**
  - Nominal structs `sys0_wb_region_t` (write-back), `sys0_wc_region_t` (write-combining), and `sys0_dma_region_t` (virtual + physical base), plus `sys0_mmu_encode_pte` and 4 KB / 2 MB alignment checks.
- **`<sys0/boot.h>` — Per-Core Boot Descriptor:**
  - `struct sys0_core_boot_info` tracking `core_id`, `numa_node`, and static per-core TLS storage (`sys0_boot_init`, `sys0_tls_base`).

---

## 4. Boot-to-Steady Handoff: `@cold` Capabilities $\rightarrow$ `@nolatency` Arenas

Bare-metal systems have two distinct phases: **boot initialization** (where hardware setup, calibration, and static memory carving occur) and **steady execution** (where packet/frame loops run under deterministic cycle bounds).

### Step 1: Reserve Sealed Capabilities in `@cold` Boot Code

`vcore_set`, `varena_cap`, and `vmap_cap` carry a private `payload_DoNotAccessDirectly` field policed by the compiler plugin. Only `@cold @io` boot functions (`sys0_boot_reserve_cores`, `sys0_boot_reserve_arena`, `sys0_boot_map_dma`, `sys0_boot_map_from_arena`) stamp the `SYS0_CAP_BOOT_SEAL` token; zero-initialized `{0}` structs fail closed on every consumer:

```objc
#include "veriobjc_runtime.h"
#include <rt/dispatch.h>
#include <sys0/time.h>
#include <sys0/mem.h>
#include <sys0/mmu.h>

static uint8_t g_dma_backing[4096] __attribute__((aligned(4096)));

veriobjc_cold veriobjc_effect_io
static void firmware_boot(
    struct sys0_clock_cal *out_cal,
    vcore_set             *out_cores,
    varena_cap            *out_arena,
    vmap_cap              *out_map
) {
    (void)sys0_clock_cal_init(out_cal, 3000000000ULL, (vticks){ .raw = 0ULL });
    *out_cores = sys0_boot_reserve_cores(0x01ULL, 0u);
    *out_arena = sys0_boot_reserve_arena(
        g_dma_backing, sizeof(g_dma_backing), SYS0_ARENA_FLAG_PINNED
    );
    *out_map = sys0_boot_map_from_arena(
        *out_arena, SYS0_MAP_FLAG_READ | SYS0_MAP_FLAG_WRITE | SYS0_MAP_FLAG_PINNED
    );
}
```

### Step 2: Bind Capabilities to `veriobjc_stack` & Run `@sealed` Steady Code

On the steady path (`veriobjc_nolatency`), bind `varena_cap` or `vmap_cap` onto a `struct veriobjc_stack` and use `VERIOBJC_SCOPED_STACK(&arena)` so every per-frame allocation unwinds in **one pointer store** on scope exit:

```objc
__attribute__((objc_root_class, objc_sealed))
@interface FrameProcessor
- (uint32_t)processByte:(uint8_t)b;
@end

__attribute__((objc_final))
@interface XorChecksumProcessor : FrameProcessor {
@public
    uint32_t seed;
}
@end

@implementation FrameProcessor
- (uint32_t)processByte:(uint8_t)b { return (uint32_t)b; }
@end

@implementation XorChecksumProcessor
- (uint32_t)processByte:(uint8_t)b { return self->seed ^ (uint32_t)b; }
@end

veriobjc_nolatency
static uint32_t steady_frame_tick(varena_cap arena_cap, uint8_t wire_byte) {
    struct veriobjc_stack arena;
    if (!sys0_arena_cap_bind_stack(arena_cap, &arena)) {
        return 0u;
    }
    VERIOBJC_SCOPED_STACK(&arena);

    XorChecksumProcessor *proc = veriobjc_alloc_sealed(XorChecksumProcessor, &arena);
    if (!proc) {
        return 0u;
    }
    proc->seed = 0xA500u;
    FrameProcessor *base = proc;      // Zero-offset upcast
    return [base processByte:wire_byte]; // Lowered to static tag-switch — zero objc_msgSend
}
```

---

## 5. Linking Without `libc` or `libobjc`

Even under `-ffreestanding -mno-sse`, C compilers reserve the right to emit calls to the four freestanding memory routines (`memcpy`, `memset`, `memmove`, `memcmp`) for large struct copies or zero-initializers. Route those four symbols directly to `sys0/` in your board/kernel startup file and link against `libveriobjc_rt.a`:

```c
#include <sys0/mem.h>

void *memcpy(void *dst, const void *src, size_t n)  { return sys0_memcpy(dst, src, n); }
void *memset(void *dst, int c, size_t n)            { return sys0_memset(dst, c, n); }
int   memcmp(const void *a, const void *b, size_t n){ return sys0_memcmp(a, b, n); }
void *memmove(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    if (!d || !s || d == s || n == 0u) { return dst; }
    if (d < s) {
        for (size_t i = 0u; i < n; ++i) { d[i] = s[i]; }
    } else {
        for (size_t i = n; i > 0u; --i) { d[i - 1u] = s[i - 1u]; }
    }
    return dst;
}
```

Link your `_start` entrypoint with `libveriobjc_rt.a` and audit the resulting ELF image:

```bash
clang-23 -nostdlib -static -Wl,--build-id=none -Wl,-e,_start \
  startup_and_app.o build/libveriobjc_rt.a -o firmware.elf

# Verify 0 undefined symbols, 0 dynamic dispatch, and 0 SSE instructions
llvm-nm-23 firmware.elf
llvm-objdump-23 -d firmware.elf | grep -E "objc_msgSend|%xmm" || echo "Clean bare-metal ELF"
```

---

## 6. Continuous Verification in CI

Every commit runs [`tests/integration/check_bare_metal_freestanding.sh`](../tests/integration/check_bare_metal_freestanding.sh) (`ctest -R bare_metal_freestanding_tests`), which:
1. Compiles all `rt/`, `vstd/`, `sys0/`, and `hw/` headers standalone under `-ffreestanding -nostdlibinc -mno-sse` in both C and Objective-C modes.
2. Compiles and `nm`-audits all steady-path C and Objective-C examples (`examples/kernel_dma_batch.c`, `examples/sys0_freestanding_floor.c`, `examples/order_book_snapshot.c`, `examples/hello_uart.m`, `examples/vio_loopback_ring.m`, and `7a.1`–`7a.5` examples) with `host/` excluded.
3. Links and executes the composed `@sealed` + `7a.1`–`7a.5` bare-metal ELF harness ([`tests/integration/test_bare_metal_steady_composed.m`](../tests/integration/test_bare_metal_steady_composed.m)) with `-nostdlib -static -Wl,-e,_start`, asserting zero undefined symbols and zero `%xmm` instructions.
