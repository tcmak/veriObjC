#!/usr/bin/env bash
set -euo pipefail

PLUGIN_PATH="${1:-}"
REPO_ROOT="${2:-}"

if [ -z "$REPO_ROOT" ]; then
    SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
    REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
fi

if [ -z "$PLUGIN_PATH" ]; then
    PLUGIN_PATH="$REPO_ROOT/build/libVeriObjCPlugin.so"
fi

if [ ! -f "$PLUGIN_PATH" ]; then
    echo "ERROR: Plugin binary not found at $PLUGIN_PATH"
    exit 1
fi

OBJDUMP_BIN="${VERIOBJC_OBJDUMP:-llvm-objdump-23}"
if ! command -v "$OBJDUMP_BIN" >/dev/null 2>&1; then
    for cand in llvm-objdump objdump; do
        if command -v "$cand" >/dev/null 2>&1; then
            OBJDUMP_BIN="$cand"
            break
        fi
    done
fi
if ! command -v "$OBJDUMP_BIN" >/dev/null 2>&1; then
    echo "ERROR: Neither llvm-objdump-23, llvm-objdump, nor objdump found on PATH"
    exit 1
fi

SRC_FILE="$REPO_ROOT/tests/integration/test_e2e_sealed_polymorphism.m"
MIXED_SRC_FILE="$REPO_ROOT/tests/integration/test_e2e_sealed_mixed_scope.m"
TMP_OBJ=$(mktemp /tmp/veriobjc_sealed_e2e_XXXXXX.o)
TMP_BIN_O0=$(mktemp /tmp/veriobjc_sealed_e2e_o0_XXXXXX)
TMP_BIN_O2=$(mktemp /tmp/veriobjc_sealed_e2e_o2_XXXXXX)
TMP_MIXED_OBJ=$(mktemp /tmp/veriobjc_sealed_mixed_XXXXXX.o)
TMP_MIXED_BIN_O0=$(mktemp /tmp/veriobjc_sealed_mixed_o0_XXXXXX)
TMP_MIXED_BIN_O2=$(mktemp /tmp/veriobjc_sealed_mixed_o2_XXXXXX)
TMP_COMDAT_BIN=$(mktemp /tmp/veriobjc_comdat_guard_XXXXXX)
TMP_RT_CHECK_OBJ=$(mktemp /tmp/veriobjc_rt_hygiene_XXXXXX.o)
trap 'rm -f "$TMP_OBJ" "$TMP_BIN_O0" "$TMP_BIN_O2" "$TMP_MIXED_OBJ" "$TMP_MIXED_BIN_O0" "$TMP_MIXED_BIN_O2" "$TMP_COMDAT_BIN" "$TMP_RT_CHECK_OBJ"' EXIT

echo "=== VeriObjC End-to-End Freestanding @sealed Polymorphism Gate ==="
echo "Plugin: $PLUGIN_PATH"
echo "Source: $SRC_FILE"

# 1. Compile object at -O0 and verify synthesized dispatch + zero ObjC runtime symbols
clang-23 -std=gnu23 -O0 -Wall -Wextra -Werror -Wno-objc-root-class \
         -Xclang -load -Xclang "$PLUGIN_PATH" \
         -Xclang -add-plugin -Xclang veriobjc-check \
         -fpass-plugin="$PLUGIN_PATH" \
         -I"$REPO_ROOT/rt/include" \
         -c "$SRC_FILE" \
         -o "$TMP_OBJ"

if nm "$TMP_OBJ" | grep -E "objc_msgSend|objc_msg_lookup|__objc_exec_class|_OBJC_CLASS_|_OBJC_METACLASS_|malloc|free" >/dev/null; then
    echo "[FAIL] Object file emitted forbidden Objective-C runtime or heap symbols!"
    nm "$TMP_OBJ"
    exit 1
fi

if ! nm "$TMP_OBJ" | grep "__veriobjc_dispatch_SealedComputeNode__compute" >/dev/null; then
    echo "[FAIL] Expected static tag-switched dispatch function __veriobjc_dispatch_SealedComputeNode__compute in -O0 object!"
    nm "$TMP_OBJ"
    exit 1
fi

# 2. Link & run native executable WITHOUT -lobjc at -O0
clang-23 -std=gnu23 -O0 -Wall -Wextra -Werror -Wno-objc-root-class \
         -Xclang -load -Xclang "$PLUGIN_PATH" \
         -Xclang -add-plugin -Xclang veriobjc-check \
         -I"$REPO_ROOT/rt/include" \
         "$SRC_FILE" \
         -o "$TMP_BIN_O0"

"$TMP_BIN_O0"
echo "[PASS] -O0 standalone executable linked without -lobjc and passed runtime polymorphism checks."

# 3. Link & run native executable WITHOUT -lobjc at -O2 (with -fpass-plugin enabled too)
clang-23 -std=gnu23 -O2 -Wall -Wextra -Werror -Wno-objc-root-class \
         -Xclang -load -Xclang "$PLUGIN_PATH" \
         -Xclang -add-plugin -Xclang veriobjc-check \
         -fpass-plugin="$PLUGIN_PATH" \
         -I"$REPO_ROOT/rt/include" \
         "$SRC_FILE" \
         -o "$TMP_BIN_O2"

"$TMP_BIN_O2"

# 4. Audit Trifecta on linked -O2 executable: nm + llvm-objdump disassembly
if nm "$TMP_BIN_O2" | grep -E "objc_msgSend|objc_msg_lookup|__objc_exec_class|_OBJC_CLASS_|_OBJC_METACLASS_|[[:space:]]U[[:space:]]+malloc|[[:space:]]U[[:space:]]+free" >/dev/null; then
    echo "[FAIL] Linked -O2 executable contains forbidden Objective-C runtime or heap allocator symbols!"
    nm "$TMP_BIN_O2"
    exit 1
fi

DISASM_O2=$("$OBJDUMP_BIN" -d "$TMP_BIN_O2")
if grep -qE "objc_msgSend|objc_msg_lookup|__objc_exec_class" <<< "$DISASM_O2"; then
    echo "[FAIL] Disassembly contains dynamic Objective-C runtime call!"
    exit 1
fi

if ! grep -A 35 "<eval_polymorphic_compute>:" <<< "$DISASM_O2" | grep -E "cmp|je|jne|jb|ja" >/dev/null; then
    echo "[FAIL] Expected static tag comparison/switch in eval_polymorphic_compute disassembly!"
    echo "$DISASM_O2" | grep -A 35 "<eval_polymorphic_compute>:"
    exit 1
fi

echo "[PASS] -O2 standalone executable linked without -lobjc, passed nm zero-runtime audit, and verified static tag-switch disassembly."

# 5. Task 5.5 Mixed-Size @sealed Hierarchy + vspan + One-Store Scope Reset Composition Gate
echo "[RUN] Mixed-Size @sealed Composition Test: $(basename "$MIXED_SRC_FILE")"

clang-23 -std=gnu23 -O0 -Wall -Wextra -Werror -Wno-objc-root-class \
         -Xclang -load -Xclang "$PLUGIN_PATH" \
         -Xclang -add-plugin -Xclang veriobjc-check \
         -fpass-plugin="$PLUGIN_PATH" \
         -I"$REPO_ROOT/rt/include" \
         -I"$REPO_ROOT/vstd/include" \
         -c "$MIXED_SRC_FILE" \
         -o "$TMP_MIXED_OBJ"

if nm "$TMP_MIXED_OBJ" | grep -E "objc_msgSend|objc_msg_lookup|__objc_exec_class|_OBJC_CLASS_|_OBJC_METACLASS_|malloc|free" >/dev/null; then
    echo "[FAIL] Mixed-size object file emitted forbidden Objective-C runtime or heap symbols!"
    nm "$TMP_MIXED_OBJ"
    exit 1
fi

for sym in "__veriobjc_dispatch_TelemetryFrameNode__computeDigest" "__veriobjc_dispatch_TelemetryFrameNode__declaredPayloadBytes"; do
    if ! nm "$TMP_MIXED_OBJ" | grep "$sym" >/dev/null; then
        echo "[FAIL] Expected synthesized static dispatch symbol $sym in mixed-size -O0 object!"
        nm "$TMP_MIXED_OBJ"
        exit 1
    fi
done

clang-23 -std=gnu23 -O0 -Wall -Wextra -Werror -Wno-objc-root-class \
         -Xclang -load -Xclang "$PLUGIN_PATH" \
         -Xclang -add-plugin -Xclang veriobjc-check \
         -I"$REPO_ROOT/rt/include" \
         -I"$REPO_ROOT/vstd/include" \
         "$MIXED_SRC_FILE" \
         -o "$TMP_MIXED_BIN_O0"
"$TMP_MIXED_BIN_O0"

clang-23 -std=gnu23 -O2 -Wall -Wextra -Werror -Wno-objc-root-class \
         -Xclang -load -Xclang "$PLUGIN_PATH" \
         -Xclang -add-plugin -Xclang veriobjc-check \
         -fpass-plugin="$PLUGIN_PATH" \
         -I"$REPO_ROOT/rt/include" \
         -I"$REPO_ROOT/vstd/include" \
         "$MIXED_SRC_FILE" \
         -o "$TMP_MIXED_BIN_O2"
"$TMP_MIXED_BIN_O2"

if nm "$TMP_MIXED_BIN_O2" | grep -E "objc_msgSend|objc_msg_lookup|__objc_exec_class|_OBJC_CLASS_|_OBJC_METACLASS_|[[:space:]]U[[:space:]]+malloc|[[:space:]]U[[:space:]]+free" >/dev/null; then
    echo "[FAIL] Mixed-size -O2 executable contains forbidden Objective-C runtime or heap symbols!"
    nm "$TMP_MIXED_BIN_O2"
    exit 1
fi

MIXED_DISASM=$("$OBJDUMP_BIN" -d "$TMP_MIXED_BIN_O2")
if grep -qE "objc_msgSend|objc_msg_lookup|__objc_exec_class" <<< "$MIXED_DISASM"; then
    echo "[FAIL] Mixed-size disassembly contains dynamic Objective-C runtime call!"
    exit 1
fi

# Verify one-store scope reset: mixed_scope_epilogue_reset must compile to a single movq store + retq
RESET_BODY=$(awk '/<mixed_scope_epilogue_reset>:/,/^$/' <<< "$MIXED_DISASM" | grep -E "^[[:space:]]+[0-9a-f]+:")
STORE_COUNT=$(grep -c "movq" <<< "$RESET_BODY" || true)
if [[ "$STORE_COUNT" -ne 1 ]]; then
    echo "[FAIL] Expected exactly 1 movq store in mixed_scope_epilogue_reset, got $STORE_COUNT!"
    echo "$RESET_BODY"
    exit 1
fi

# Also verify run_mixed_sealed_scope_batch restores stack->top (offset 0x8) via movq on scope exit
if ! awk '/<run_mixed_sealed_scope_batch>:/,/^$/' <<< "$MIXED_DISASM" | grep -E "movq.*, 0x8\(%r" >/dev/null; then
    echo "[FAIL] Expected VERIOBJC_SCOPED_STACK in run_mixed_sealed_scope_batch to restore stack->top (0x8) via movq!"
    echo "$MIXED_DISASM" | awk '/<run_mixed_sealed_scope_batch>:/,/^$/'
    exit 1
fi

echo "[PASS] Mixed-size @sealed composition test passed (-O0/-O2 runtime, 0 ObjC/heap symbols, 1-store movq scope reset verified)."

# 6. Task 6.0.2 Dangling COMDAT Guard Regression Gate (-O2 -fpass-plugin with live @selector)
COMDAT_SRC="$REPO_ROOT/tests/plugin/positive/test_valid_comdat_selector_guard.m"
echo "[RUN] COMDAT Guard Regression Test: $(basename "$COMDAT_SRC")"
clang-23 -std=gnu23 -O2 -Wall -Wextra -Werror -Wno-objc-root-class \
         -DVERIOBJC_COMDAT_E2E_MAIN \
         -Xclang -load -Xclang "$PLUGIN_PATH" \
         -Xclang -add-plugin -Xclang veriobjc-check \
         -fpass-plugin="$PLUGIN_PATH" \
         -I"$REPO_ROOT/rt/include" \
         "$COMDAT_SRC" \
         -o "$TMP_COMDAT_BIN"
"$TMP_COMDAT_BIN"
echo "[PASS] COMDAT guard regression test compiled, linked without -lobjc, and ran cleanly at -O2."

# 7. Task 6.0.3 Runtime Archive Hygiene Gate (rt/src/veriobjc_runtime.c + libveriobjc_rt.a)
RT_ARCHIVE="$(dirname "$PLUGIN_PATH")/libveriobjc_rt.a"
echo "[RUN] Runtime Archive Hygiene Test: rt/src/veriobjc_runtime.c & $(basename "$RT_ARCHIVE")"
if [ ! -f "$RT_ARCHIVE" ]; then
    echo "[FAIL] Expected static runtime archive $RT_ARCHIVE not found!"
    exit 1
fi
if nm "$RT_ARCHIVE" | grep " U " >/dev/null; then
    echo "[FAIL] libveriobjc_rt.a contains undefined external symbol(s)!"
    nm "$RT_ARCHIVE"
    exit 1
fi
clang-23 -std=gnu23 -O2 -Wall -Wextra -Werror \
         -Xclang -load -Xclang "$PLUGIN_PATH" \
         -Xclang -add-plugin -Xclang veriobjc-check \
         -I"$REPO_ROOT/rt/include" \
         -c "$REPO_ROOT/rt/src/veriobjc_runtime.c" \
         -o "$TMP_RT_CHECK_OBJ"
clang-23 -std=gnu23 -O2 -Wall -Wextra -Werror -Wno-objc-root-class \
         -DVERIOBJC_COMDAT_E2E_MAIN \
         -Xclang -load -Xclang "$PLUGIN_PATH" \
         -Xclang -add-plugin -Xclang veriobjc-check \
         -fpass-plugin="$PLUGIN_PATH" \
         -I"$REPO_ROOT/rt/include" \
         "$COMDAT_SRC" "$RT_ARCHIVE" \
         -o "$TMP_COMDAT_BIN"
"$TMP_COMDAT_BIN"
clang-23 -std=gnu23 -O2 -ffreestanding -nostdlib -DVERIOBJC_ASM_PROBE \
         -I"$REPO_ROOT/rt/include" \
         -c "$REPO_ROOT/rt/src/veriobjc_runtime.c" \
         -o "$TMP_RT_CHECK_OBJ"
if ! nm "$TMP_RT_CHECK_OBJ" | grep "veriobjc_runtime_scope_guard_test" >/dev/null; then
    echo "[FAIL] Expected -DVERIOBJC_ASM_PROBE to retain disassembly probe veriobjc_runtime_scope_guard_test!"
    exit 1
fi
echo "[PASS] Runtime archive hygiene verified (rt/src/veriobjc_runtime.c passes veriobjc-check; libveriobjc_rt.a links cleanly)."

# 8. Task 7f.6b (LG-016 Closed): Multi-TU @sealed/@final -O2 Compilation, Link & Execution
LG016_DIR="$REPO_ROOT/tests/integration/reproducers/lg016_multi_tu_sealed"
TMP_LG016_DIR=$(mktemp -d /tmp/veriobjc_lg016_XXXXXX)
echo "[RUN] LG-016 Multi-TU @sealed/@final -O2 Link & Execution (Task 7f.6b)"
clang-23 -std=gnu23 -O2 -Wall -Wextra -Werror -Wno-objc-root-class -fblocks \
         -Xclang -load -Xclang "$PLUGIN_PATH" \
         -Xclang -add-plugin -Xclang veriobjc-check \
         -fpass-plugin="$PLUGIN_PATH" \
         -I"$REPO_ROOT/rt/include" \
         -c "$LG016_DIR/lg016_sealed_impl.m" \
         -o "$TMP_LG016_DIR/impl_o2.o"
clang-23 -std=gnu23 -O2 -Wall -Wextra -Werror -Wno-objc-root-class -fblocks \
         -Xclang -load -Xclang "$PLUGIN_PATH" \
         -Xclang -add-plugin -Xclang veriobjc-check \
         -fpass-plugin="$PLUGIN_PATH" \
         -I"$REPO_ROOT/rt/include" \
         -c "$LG016_DIR/lg016_sealed_caller.m" \
         -o "$TMP_LG016_DIR/caller_o2.o"
if ! nm "$TMP_LG016_DIR/impl_o2.o" | grep -E "[[:space:]]T[[:space:]]+_i_Lg016LeafNode__evalDirect_" >/dev/null; then
    echo "[FAIL] Task 7f.6b: expected ExternalLinkage ('T') _i_Lg016LeafNode__evalDirect_ retained at -O2 in impl_o2.o!"
    nm "$TMP_LG016_DIR/impl_o2.o"
    rm -rf "$TMP_LG016_DIR"
    exit 1
fi
if ! nm "$TMP_LG016_DIR/impl_o2.o" | grep -E "[[:space:]]T[[:space:]]+_i_Lg016LeafNode__evalPoly_" >/dev/null; then
    echo "[FAIL] Task 7f.6b: expected ExternalLinkage ('T') _i_Lg016LeafNode__evalPoly_ retained at -O2 in impl_o2.o!"
    nm "$TMP_LG016_DIR/impl_o2.o"
    rm -rf "$TMP_LG016_DIR"
    exit 1
fi
for lg_obj in "$TMP_LG016_DIR/impl_o2.o" "$TMP_LG016_DIR/caller_o2.o"; do
    if nm "$lg_obj" | grep -qE "objc_msgSend|objc_msg_lookup|__objc_exec_class|_OBJC_CLASS_|_OBJC_METACLASS_|[[:space:]]U[[:space:]]+malloc|[[:space:]]U[[:space:]]+free"; then
        echo "[FAIL] Task 7f.6b: $lg_obj emitted forbidden ObjC runtime or heap symbol!"
        nm "$lg_obj"
        rm -rf "$TMP_LG016_DIR"
        exit 1
    fi
done
clang-23 "$TMP_LG016_DIR/impl_o2.o" "$TMP_LG016_DIR/caller_o2.o" "$RT_ARCHIVE" -o "$TMP_LG016_DIR/two_tu_bin"
if nm "$TMP_LG016_DIR/two_tu_bin" | grep -qE "objc_msgSend|objc_msg_lookup|__objc_exec_class|_OBJC_CLASS_|_OBJC_METACLASS_|[[:space:]]U[[:space:]]+malloc|[[:space:]]U[[:space:]]+free"; then
    echo "[FAIL] Task 7f.6b: linked two_tu_bin contains forbidden ObjC runtime or heap symbol!"
    nm "$TMP_LG016_DIR/two_tu_bin"
    rm -rf "$TMP_LG016_DIR"
    exit 1
fi
"$TMP_LG016_DIR/two_tu_bin"
rm -rf "$TMP_LG016_DIR"
echo "[PASS] Task 7f.6b multi-TU @sealed/@final reproducer verified (2-TU -O2 compile + link without -lobjc + polymorphic override exit 0)."

# 9. Task 7u.8.2 (LG-014 + VOBJC-META-017): Multi-TU veriObjC(abstract) @sealed ODR Dispatch & Disassembly Audit
TMP_ABS_E2E_DIR=$(mktemp -d /tmp/veriobjc_abs_e2e_XXXXXX)
echo "[RUN] LG-014 Multi-TU veriObjC(abstract) @sealed ODR Dispatch & llvm-objdump Audit (Task 7u.8.2)"
for opt_lvl in O0 O2; do
    clang-23 -std=gnu23 -"$opt_lvl" -Wall -Wextra -Werror -fblocks \
             -Xclang -load -Xclang "$PLUGIN_PATH" \
             -Xclang -add-plugin -Xclang veriobjc-check \
             -fpass-plugin="$PLUGIN_PATH" \
             -I"$REPO_ROOT/rt/include" -I"$REPO_ROOT/vstd/include" \
             -c "$REPO_ROOT/examples/multi_tu/abstract_sealed_leaves.m" \
             -o "$TMP_ABS_E2E_DIR/leaves_${opt_lvl}.o"
    clang-23 -std=gnu23 -"$opt_lvl" -Wall -Wextra -Werror -fblocks \
             -Xclang -load -Xclang "$PLUGIN_PATH" \
             -Xclang -add-plugin -Xclang veriobjc-check \
             -fpass-plugin="$PLUGIN_PATH" \
             -I"$REPO_ROOT/rt/include" -I"$REPO_ROOT/vstd/include" \
             -c "$REPO_ROOT/examples/abstract_sealed_dispatch.m" \
             -o "$TMP_ABS_E2E_DIR/caller_${opt_lvl}.o"
done
if ! nm "$TMP_ABS_E2E_DIR/caller_O0.o" | grep -E "[[:space:]]W[[:space:]]+__veriobjc_dispatch_AbstractPacketPolicy__scorePayload_len_" >/dev/null; then
    echo "[FAIL] Task 7u.8.2: expected LinkOnceODR ('W') __veriobjc_dispatch_AbstractPacketPolicy__scorePayload_len_ in caller_O0.o!"
    nm "$TMP_ABS_E2E_DIR/caller_O0.o"
    rm -rf "$TMP_ABS_E2E_DIR"
    exit 1
fi
ABS_DISASM=$("$OBJDUMP_BIN" -d "$TMP_ABS_E2E_DIR/caller_O0.o")
if echo "$ABS_DISASM" | grep -q "_i_AbstractPacketPolicy__"; then
    echo "[FAIL] Task 7u.8.2: abstract dispatch switch referenced nonexistent _i_AbstractPacketPolicy__* symbol!"
    echo "$ABS_DISASM"
    rm -rf "$TMP_ABS_E2E_DIR"
    exit 1
fi
if ! echo "$ABS_DISASM" | grep -q "_i_SumThresholdPolicy__scorePayload_len_" && \
   ! nm "$TMP_ABS_E2E_DIR/caller_O0.o" | grep -q "U _i_SumThresholdPolicy__scorePayload_len_"; then
    echo "[FAIL] Task 7u.8.2: abstract dispatch switch missing concrete leaf _i_SumThresholdPolicy__scorePayload_len_!"
    nm "$TMP_ABS_E2E_DIR/caller_O0.o"
    rm -rf "$TMP_ABS_E2E_DIR"
    exit 1
fi
clang-23 "$TMP_ABS_E2E_DIR/leaves_O2.o" "$TMP_ABS_E2E_DIR/caller_O2.o" "$RT_ARCHIVE" -o "$TMP_ABS_E2E_DIR/abs_o2_bin"
"$TMP_ABS_E2E_DIR/abs_o2_bin"
rm -rf "$TMP_ABS_E2E_DIR"
echo "[PASS] Task 7u.8.2 multi-TU veriObjC(abstract) ODR dispatch & llvm-objdump audit verified (0 base stub symbols, exit 0)."

echo "=== All Freestanding @sealed Polymorphism Checks Passed! ==="
