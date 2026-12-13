#!/usr/bin/env bash
# Task 7d.5 — Bare-Metal Chapter & Strict Freestanding CI Gate
# Compiles all freestanding headers (rt/, vstd/, sys0/, hw/), steady-path examples,
# and a composed @sealed + Block 7a bare-metal binary under:
#   -ffreestanding -nostdlibinc -mno-sse -nostdlib -Werror
# with host/include and /usr/include physically excluded.
# Zero-argument compatible for .github/workflows/ci.yml.
set -euo pipefail

PLUGIN_PATH="${1:-}"
REPO_ROOT="${2:-}"

if [ -z "$REPO_ROOT" ]; then
    SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
    REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
else
    REPO_ROOT="$(cd "$REPO_ROOT" && pwd)"
fi

if [ -z "$PLUGIN_PATH" ]; then
    PLUGIN_PATH="$REPO_ROOT/build/libVeriObjCPlugin.so"
fi

RT_ARCHIVE="$(dirname "$PLUGIN_PATH")/libveriobjc_rt.a"
CLANG_BIN="${VERIOBJC_CLANG:-clang-23}"
NM_BIN="${VERIOBJC_NM:-llvm-nm-23}"
OBJDUMP_BIN="${VERIOBJC_OBJDUMP:-llvm-objdump-23}"

if ! command -v "$CLANG_BIN" >/dev/null 2>&1; then CLANG_BIN="clang"; fi
if ! command -v "$NM_BIN" >/dev/null 2>&1; then NM_BIN="nm"; fi
if ! command -v "$OBJDUMP_BIN" >/dev/null 2>&1; then OBJDUMP_BIN="objdump"; fi

GUIDE_DOC="$REPO_ROOT/docs/writing-for-bare-metal.md"
COMPOSED_SRC="$REPO_ROOT/tests/integration/test_bare_metal_steady_composed.m"

echo "=== VeriObjC Bare-Metal & Freestanding Verification Gate (Task 7d.5) ==="
echo "Repository Root: $REPO_ROOT"
echo "Plugin:          $PLUGIN_PATH"
echo "Runtime Archive: $RT_ARCHIVE"

# 1. Verify bare-metal user guide exists and covers required freestanding contracts
if [ ! -f "$GUIDE_DOC" ]; then
    echo "[FAIL] Missing bare-metal user guide: $GUIDE_DOC" >&2
    exit 1
fi
for required_term in "-ffreestanding" "-nostdlibinc" "-mno-sse" "-nostdlib" "sys0/" "host/" "@cold" "varena_cap" "libveriobjc_rt.a"; do
    if ! grep -Fq -- "$required_term" "$GUIDE_DOC"; then
        echo "[FAIL] Bare-metal guide $GUIDE_DOC is missing required topic '$required_term'!" >&2
        exit 1
    fi
done
echo "[PASS] Bare-metal user guide verified: docs/writing-for-bare-metal.md"

if [ ! -f "$COMPOSED_SRC" ]; then
    echo "[FAIL] Missing composed bare-metal Objective-C harness: $COMPOSED_SRC" >&2
    exit 1
fi
if [ ! -f "$PLUGIN_PATH" ]; then
    echo "[FAIL] Missing plugin shared library: $PLUGIN_PATH" >&2
    exit 1
fi
if [ ! -f "$RT_ARCHIVE" ]; then
    echo "[FAIL] Missing freestanding runtime archive: $RT_ARCHIVE" >&2
    exit 1
fi

TMP_DIR="$(mktemp -d /tmp/veriobjc_baremetal_XXXXXX)"
trap 'rm -rf "$TMP_DIR"' EXIT

FREESTANDING_INC=(
    -I"$REPO_ROOT/rt/include"
    -I"$REPO_ROOT/vstd/include"
    -I"$REPO_ROOT/sys0/include"
    -I"$REPO_ROOT/hw/include"
)

FREESTANDING_CFLAGS=(
    -std=gnu23
    -O2
    -ffreestanding
    -nostdlibinc
    -mno-sse
    -nostdlib
    -fno-stack-protector
    -DVERIOBJC_BAREMETAL_BUILD=1
    -Wall
    -Wextra
    -Werror
)

PLUGIN_FLAGS=(
    -Xclang -load -Xclang "$PLUGIN_PATH"
    -Xclang -add-plugin -Xclang veriobjc-check
    -fpass-plugin="$PLUGIN_PATH"
)

audit_freestanding_object() {
    local obj_path="$1"
    local label="$2"
    local will_link_into_elf="${3:-0}"
    local nm_out
    nm_out="$("$NM_BIN" "$obj_path")"

    # Forbidden runtime, libc, or heap symbols
    if grep -qE "objc_msgSend|objc_msg_lookup|__objc_exec_class|_OBJC_CLASS_|_OBJC_METACLASS_|_NSConcrete|_Block_|(^|[[:space:]])(malloc|free|calloc|realloc|printf|fprintf|fopen|abort)($|[[:space:]@])" <<< "$nm_out"; then
        echo "[FAIL] Freestanding object '$label' emitted forbidden dynamic/libc/heap symbol!" >&2
        echo "$nm_out" >&2
        return 1
    fi

    # Undefined external symbols:
    #   - Unlinked objects (`will_link_into_elf=0`) must have ZERO undefined symbols.
    #   - Objects linked immediately below against libveriobjc_rt.a (`will_link_into_elf=1`)
    #     may reference ONLY memcpy/memset/memmove/memcmp, which resolve from libveriobjc_rt.a.
    local undef_lines
    undef_lines="$(grep -E "^[[:space:]]*U[[:space:]]+" <<< "$nm_out" || true)"
    if [ -n "$undef_lines" ]; then
        if [ "$will_link_into_elf" != "1" ]; then
            echo "[FAIL] Unlinked freestanding object '$label' has undefined symbol(s):" >&2
            echo "$undef_lines" >&2
            return 1
        fi
        local bad_undef
        bad_undef="$(grep -vE "^[[:space:]]*U[[:space:]]+(memcpy|memset|memmove|memcmp|_i_Hft[A-Za-z0-9_]+|_c_Hft[A-Za-z0-9_]+)$" <<< "$undef_lines" || true)"
        if [ -n "$bad_undef" ]; then
            echo "[FAIL] Freestanding object '$label' has non-freestanding undefined symbol(s):" >&2
            echo "$bad_undef" >&2
            return 1
        fi
    fi
    return 0
}

# 2. Sweep ALL public freestanding headers (rt/, vstd/, sys0/, hw/) with /usr/include & host/ excluded
shopt -s nullglob
HEADER_COUNT=0
for hdr in \
    "$REPO_ROOT/rt/include/veriobjc_runtime.h" \
    "$REPO_ROOT"/rt/include/rt/*.h \
    "$REPO_ROOT"/vstd/include/vstd/*.h \
    "$REPO_ROOT"/sys0/include/sys0/*.h \
    "$REPO_ROOT"/hw/include/hw/*.h; do
    "$CLANG_BIN" "${FREESTANDING_CFLAGS[@]}" "${FREESTANDING_INC[@]}" \
        -fsyntax-only -x c-header "$hdr"
    "$CLANG_BIN" "${FREESTANDING_CFLAGS[@]}" -fblocks "${FREESTANDING_INC[@]}" \
        -fsyntax-only -x objective-c-header "$hdr"
    HEADER_COUNT=$((HEADER_COUNT + 1))
done
echo "[PASS] All $HEADER_COUNT freestanding headers (rt/, vstd/, sys0/, hw/) compiled under -ffreestanding -nostdlibinc -mno-sse (C & ObjC)."

# 3. Compile & audit steady-path C and Objective-C examples without host/ or libc headers
STEADY_C_EXAMPLES=(
    "examples/kernel_dma_batch.c"
    "examples/sys0_freestanding_floor.c"
    "examples/order_book_snapshot.c"
)
for rel_c in "${STEADY_C_EXAMPLES[@]}"; do
    base="$(basename "$rel_c" .c)"
    obj="$TMP_DIR/${base}.o"
    "$CLANG_BIN" "${FREESTANDING_CFLAGS[@]}" "${PLUGIN_FLAGS[@]}" "${FREESTANDING_INC[@]}" \
        -c "$REPO_ROOT/$rel_c" -o "$obj"
    audit_freestanding_object "$obj" "$rel_c" 1
done

HFT_BAREMETAL_CLASS_SRCS=(
    "examples/lowlatency/classes/HftOrderBook.m"
    "examples/lowlatency/classes/HftLedger.m"
    "examples/lowlatency/classes/HftAuditChannel.m"
    "examples/lowlatency/classes/HftPollable.m"
    "examples/lowlatency/classes/HftQuoteTimerPollable.m"
    "examples/lowlatency/classes/HftMarketDataRxPollable.m"
    "examples/lowlatency/classes/HftBatchAckPollable.m"
    "examples/lowlatency/classes/HftPollableRunloop.m"
    "examples/lowlatency/classes/HftFeedPipeline.m"
    "examples/lowlatency/classes/HftReplayer.m"
)
HFT_BAREMETAL_CLASS_OBJS=()
for rel_cls in "${HFT_BAREMETAL_CLASS_SRCS[@]}"; do
    cls_base="$(basename "$rel_cls" .m)"
    cls_obj="$TMP_DIR/${cls_base}.o"
    "$CLANG_BIN" -std=gnu23 -O2 -ffreestanding -nostdlibinc -mno-sse -nostdlib -fno-stack-protector \
        -DVERIOBJC_BAREMETAL_BUILD=1 -Werror -fblocks -Wno-objc-root-class \
        "${PLUGIN_FLAGS[@]}" "${FREESTANDING_INC[@]}" -I"$REPO_ROOT/examples/lowlatency" \
        -c "$REPO_ROOT/$rel_cls" -o "$cls_obj"
    audit_freestanding_object "$cls_obj" "$rel_cls" 1
    HFT_BAREMETAL_CLASS_OBJS+=("$cls_obj")
done

STEADY_OBJC_EXAMPLES=(
    "examples/hello_uart.m"
    "examples/vio_loopback_ring.m"
    "examples/clock_domain_calibration.m"
    "examples/capability_boot_to_steady.m"
    "examples/timer_wheel_deadlines.m"
    "examples/runloop_step_pollables.m"
    "examples/journal_ring_replay.m"
    "examples/lowlatency/pipeline_batch_drain.m"
    "examples/lowlatency/pipeline_checkpoint_replay.m"
    "examples/lowlatency/pipeline_oo.m"
)
for rel_m in "${STEADY_OBJC_EXAMPLES[@]}"; do
    base="$(basename "$rel_m" .m)"
    obj="$TMP_DIR/${base}.o"
    # Only clock_domain_calibration.m and capability_boot_to_steady.m are not linked into COMPOSED_ELF;
    # enforce 0 undefined symbols on unlinked .o files and link-resolved mem* on linked .o files.
    will_link=1
    if [[ "$base" == "clock_domain_calibration" || "$base" == "capability_boot_to_steady" ]]; then
        will_link=0
    fi
    "$CLANG_BIN" -std=gnu23 -O2 -ffreestanding -nostdlibinc -mno-sse -nostdlib -fno-stack-protector \
        -DVERIOBJC_BAREMETAL_BUILD=1 -Werror -fblocks -Wno-objc-root-class \
        "${PLUGIN_FLAGS[@]}" "${FREESTANDING_INC[@]}" -I"$REPO_ROOT/examples/lowlatency" \
        -c "$REPO_ROOT/$rel_m" -o "$obj"
    audit_freestanding_object "$obj" "$rel_m" "$will_link"
done
echo "[PASS] All ${#STEADY_C_EXAMPLES[@]} C and ${#STEADY_OBJC_EXAMPLES[@]} Objective-C steady-path examples compiled & nm-audited in strict freestanding mode."

# 4. Compile, link, audit & execute the composed bare-metal ELF binary (-nostdlib -static -Wl,-e,_start)
COMPOSED_OBJ="$TMP_DIR/test_bare_metal_steady_composed.o"
COMPOSED_ELF="$TMP_DIR/bare_metal_steady_elf"

"$CLANG_BIN" "${FREESTANDING_CFLAGS[@]}" -fblocks -Wno-objc-root-class \
    "${PLUGIN_FLAGS[@]}" "${FREESTANDING_INC[@]}" \
    -c "$COMPOSED_SRC" -o "$COMPOSED_OBJ"

# Note: COMPOSED_OBJ intentionally references the sibling freestanding example .o
# entrypoints and veriobjc_rt_abi_version, which resolve to 0 undefined symbols
# in the -nostdlib static ELF link immediately below.
COMPOSED_OBJ_NM="$("$NM_BIN" "$COMPOSED_OBJ")"
if grep -qE "objc_msgSend|objc_msg_lookup|__objc_exec_class|_OBJC_CLASS_|_OBJC_METACLASS_|_NSConcrete|_Block_|(^|[[:space:]])(malloc|free|calloc|realloc|printf|fprintf|fopen|abort)($|[[:space:]@])" <<< "$COMPOSED_OBJ_NM"; then
    echo "[FAIL] Composed bare-metal object emitted forbidden dynamic/libc/heap symbol!" >&2
    echo "$COMPOSED_OBJ_NM" >&2
    exit 1
fi

"$CLANG_BIN" -nostdlib -static -Wl,--build-id=none -Wl,-e,_start \
    "$COMPOSED_OBJ" \
    "$TMP_DIR/kernel_dma_batch.o" \
    "$TMP_DIR/sys0_freestanding_floor.o" \
    "$TMP_DIR/order_book_snapshot.o" \
    "$TMP_DIR/hello_uart.o" \
    "$TMP_DIR/vio_loopback_ring.o" \
    "$TMP_DIR/timer_wheel_deadlines.o" \
    "$TMP_DIR/runloop_step_pollables.o" \
    "$TMP_DIR/journal_ring_replay.o" \
    "$TMP_DIR/pipeline_batch_drain.o" \
    "$TMP_DIR/pipeline_checkpoint_replay.o" \
    "$TMP_DIR/pipeline_oo.o" \
    "${HFT_BAREMETAL_CLASS_OBJS[@]}" \
    "$RT_ARCHIVE" \
    -o "$COMPOSED_ELF"

ELF_NM="$("$NM_BIN" "$COMPOSED_ELF")"
if grep -qE "^[[:space:]]*U[[:space:]]+" <<< "$ELF_NM"; then
    echo "[FAIL] Linked bare-metal ELF binary still has undefined symbols!" >&2
    echo "$ELF_NM" >&2
    exit 1
fi
if grep -qE "objc_msgSend|objc_msg_lookup|__objc_exec_class|_OBJC_CLASS_|_OBJC_METACLASS_|(^|[[:space:]])(malloc|free|calloc|realloc)($|[[:space:]@])" <<< "$ELF_NM"; then
    echo "[FAIL] Linked bare-metal ELF binary contains forbidden ObjC runtime or heap symbols!" >&2
    echo "$ELF_NM" >&2
    exit 1
fi
if ! grep -q "veriobjc_rt_abi_version" <<< "$ELF_NM"; then
    echo "[FAIL] Expected linked bare-metal ELF binary to retain veriobjc_rt_abi_version from libveriobjc_rt.a!" >&2
    exit 1
fi

# Disassembly audit: verify zero SSE/XMM instructions across the entire linked bare-metal image
ELF_DISASM="$("$OBJDUMP_BIN" -d "$COMPOSED_ELF")"
if grep -qE "%xmm[0-9]+" <<< "$ELF_DISASM"; then
    echo "[FAIL] Bare-metal ELF disassembly contains SSE (%xmm) instructions despite -mno-sse!" >&2
    grep -n -C 2 -E "%xmm[0-9]+" <<< "$ELF_DISASM" | head -n 20 >&2
    exit 1
fi

# Execute the bare-metal ELF binary directly on Linux (x86_64 / aarch64)
HOST_ARCH="$(uname -m)"
if [[ "$HOST_ARCH" == "x86_64" || "$HOST_ARCH" == "aarch64" ]]; then
    "$COMPOSED_ELF"
    echo "[PASS] Bare-metal ELF binary (-nostdlib -static -e _start) linked with 0 undefined symbols, 0 %xmm ops, and exited 0 on $HOST_ARCH."
else
    echo "[PASS] Bare-metal ELF binary linked with 0 undefined symbols and 0 %xmm ops (execution skipped on $HOST_ARCH)."
fi

# 5. Built-in Negative Self-Tests (verify hosted leakage, SSE, and heap calls fail closed)

# Self-Test A: #include <stdio.h> must fail under -ffreestanding -nostdlibinc
cat > "$TMP_DIR/neg_stdio.c" <<'EOF'
#include <stdio.h>
int bad(void) { return 0; }
EOF
if "$CLANG_BIN" "${FREESTANDING_CFLAGS[@]}" "${FREESTANDING_INC[@]}" -c "$TMP_DIR/neg_stdio.c" -o "$TMP_DIR/neg_stdio.o" >/dev/null 2>&1; then
    echo "[FAIL] Negative self-test A passed unexpectedly when including <stdio.h>!" >&2
    exit 1
fi
echo "[PASS] Self-test A: hosted <stdio.h> rejected under -ffreestanding -nostdlibinc."

# Self-Test B: #include <host/bench_harness.h> must fail when host/include is excluded
cat > "$TMP_DIR/neg_host.c" <<'EOF'
#include <host/bench_harness.h>
int bad(void) { return 0; }
EOF
if "$CLANG_BIN" "${FREESTANDING_CFLAGS[@]}" "${FREESTANDING_INC[@]}" -c "$TMP_DIR/neg_host.c" -o "$TMP_DIR/neg_host.o" >/dev/null 2>&1; then
    echo "[FAIL] Negative self-test B passed unexpectedly when including <host/bench_harness.h>!" >&2
    exit 1
fi
echo "[PASS] Self-test B: <host/bench_harness.h> rejected in freestanding include closure."

# Self-Test C: floating-point SSE return must fail under -mno-sse on x86_64
if [[ "$HOST_ARCH" == "x86_64" ]]; then
    cat > "$TMP_DIR/neg_sse.c" <<'EOF'
float bad_sse_return(float x) { return x + 1.0f; }
EOF
    if "$CLANG_BIN" "${FREESTANDING_CFLAGS[@]}" -c "$TMP_DIR/neg_sse.c" -o "$TMP_DIR/neg_sse.o" >/dev/null 2>&1; then
        echo "[FAIL] Negative self-test C passed unexpectedly on float return under -mno-sse!" >&2
        exit 1
    fi
    echo "[PASS] Self-test C: floating-point SSE return rejected under -mno-sse."
fi

# Disassembly audit on libveriobjc_rt.a: verify -fno-builtin mem* emit 0 self-calls and 0 %xmm ops
RT_DISASM="$("$OBJDUMP_BIN" -d "$RT_ARCHIVE")"
if grep -E "%xmm[0-9]+" <<< "$RT_DISASM" >/dev/null; then
    echo "[FAIL] libveriobjc_rt.a disassembly contains SSE (%xmm) instructions!" >&2
    exit 1
fi
if grep -E "callq?[[:space:]]+.*<(memcpy|memset|memmove|memcmp)>" <<< "$RT_DISASM" >/dev/null; then
    echo "[FAIL] libveriobjc_rt.a mem* routines emitted self-recursive call (-fno-builtin missing)!" >&2
    exit 1
fi
echo "[PASS] libveriobjc_rt.a disassembly verified (-fno-builtin byte loops, 0 recursive calls, 0 %xmm ops)."

# Self-Test D: audit_freestanding_object must reject undefined external symbol (including unlinked U memcpy)
cat > "$TMP_DIR/neg_undef.c" <<'EOF'
extern void *custom_os_syscall(unsigned long n);
void *bad_caller(void) { return custom_os_syscall(64UL); }
EOF
"$CLANG_BIN" "${FREESTANDING_CFLAGS[@]}" -c "$TMP_DIR/neg_undef.c" -o "$TMP_DIR/neg_undef.o"
if audit_freestanding_object "$TMP_DIR/neg_undef.o" "neg_undef.c" 1 >/dev/null 2>&1; then
    echo "[FAIL] Negative self-test D passed unexpectedly on non-freestanding undefined symbol!" >&2
    exit 1
fi
cat > "$TMP_DIR/neg_unlinked_memcpy.c" <<'EOF'
extern void *memcpy(void *d, const void *s, unsigned long n);
void *bad_unlinked(void *d, const void *s) { return memcpy(d, s, 64UL); }
EOF
"$CLANG_BIN" "${FREESTANDING_CFLAGS[@]}" -c "$TMP_DIR/neg_unlinked_memcpy.c" -o "$TMP_DIR/neg_unlinked_memcpy.o"
if audit_freestanding_object "$TMP_DIR/neg_unlinked_memcpy.o" "neg_unlinked_memcpy.c" 0 >/dev/null 2>&1; then
    echo "[FAIL] Negative self-test D2 passed unexpectedly on unlinked U memcpy!" >&2
    exit 1
fi
echo "[PASS] Self-test D: non-freestanding and unlinked undefined symbols rejected by nm audit."

# Self-Test E: An unguarded hosted #include outside pipeline_platform_shims.h in a pipeline example must fail
{
    printf '#include <host/batch_worker.h>\n'
    cat "$REPO_ROOT/examples/lowlatency/pipeline_batch_drain.m"
} > "$TMP_DIR/neg_unguarded_pipeline.m"
if "$CLANG_BIN" -std=gnu23 -O2 -ffreestanding -nostdlibinc -mno-sse -nostdlib -fno-stack-protector \
    -DVERIOBJC_BAREMETAL_BUILD=1 -Werror -fblocks -Wno-objc-root-class \
    "${PLUGIN_FLAGS[@]}" "${FREESTANDING_INC[@]}" -I"$REPO_ROOT/examples/lowlatency" \
    -c "$TMP_DIR/neg_unguarded_pipeline.m" -o "$TMP_DIR/neg_unguarded_pipeline.o" >/dev/null 2>&1; then
    echo "[FAIL] Negative self-test E passed unexpectedly when host/ was included outside shim guard!" >&2
    exit 1
fi
echo "[PASS] Self-test E: unguarded hosted #include outside pipeline_platform_shims.h rejected."

echo "=== All Bare-Metal & Freestanding Gate Checks Passed! ==="
