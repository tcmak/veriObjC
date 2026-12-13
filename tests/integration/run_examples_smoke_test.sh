#!/bin/bash
set -e

PLUGIN_PATH="$1"
REPO_ROOT="$2"

if [ -z "$REPO_ROOT" ]; then
    SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
    REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
fi

if [ -z "$PLUGIN_PATH" ]; then
    PLUGIN_PATH="$REPO_ROOT/build/libVeriObjCPlugin.so"
fi

if [ ! -f "$PLUGIN_PATH" ]; then
    echo "ERROR: Plugin not found at $PLUGIN_PATH"
    exit 1
fi

echo "=== VeriObjC Examples Smoke & Acceptance Test Suite ==="
echo "Plugin: $PLUGIN_PATH"
echo "Repository Root: $REPO_ROOT"

TMP_OBJ=$(mktemp /tmp/veriobjc_example_XXXXXX.o)
TMP_SEALED_BIN=$(mktemp /tmp/veriobjc_sealed_synth_XXXXXX)
TMP_HFT_CLASSES_DIR=$(mktemp -d /tmp/veriobjc_hft_classes_XXXXXX)
trap 'rm -rf "$TMP_OBJ" "$TMP_SEALED_BIN" "$TMP_HFT_CLASSES_DIR"' EXIT

# 1. Compile and audit Objective-C (.m) examples
for m_file in "$REPO_ROOT"/examples/*.m; do
    base_name=$(basename "$m_file")
    echo "[RUN] Objective-C Example: $base_name"

    clang-23 -std=gnu23 -O2 -Werror -fblocks \
             -Xclang -load -Xclang "$PLUGIN_PATH" \
             -Xclang -add-plugin -Xclang veriobjc-check \
             -I"$REPO_ROOT/rt/include" \
             -I"$REPO_ROOT/vstd/include" \
             -I"$REPO_ROOT/sys0/include" \
             -I"$REPO_ROOT/hw/include" \
             -I"$REPO_ROOT/host/include" \
             -isystem "$REPO_ROOT/tests/plugin/isystem_ext" \
             -c "$m_file" \
             -o "$TMP_OBJ"

    # Verify zero dynamic dispatch, ObjC runtime constructor, or block runtime references
    if nm "$TMP_OBJ" | grep -qE "objc_msgSend|objc_msg_lookup|__objc_exec_class|_OBJC_CLASS_|_OBJC_METACLASS_|objc_enumerationMutation|_NSConcreteStackBlock|_NSConcreteGlobalBlock|_Block_object_assign"; then
        echo "[FAIL] $base_name emitted forbidden dynamic dispatch, ObjC runtime, or block runtime symbol!"
        nm "$TMP_OBJ"
        exit 1
    fi

    # Verify zero heap allocator references (malloc / free)
    if nm "$TMP_OBJ" | grep -qE "U malloc|U free"; then
        echo "[FAIL] $base_name emitted forbidden heap allocator reference!"
        nm "$TMP_OBJ"
        exit 1
    fi

    echo "[PASS] $base_name compiled cleanly (0 warnings, 0 dynamic dispatch calls, 0 heap calls)."
done

# 1b. Task 7f.6b: Compile all 10 examples/lowlatency/classes/Hft*.m files as separate -O2 .o TUs,
#     then compile, nm-audit, link standalone (without -lobjc), and execute examples/lowlatency/*.m
RT_ARCHIVE="$(dirname "$PLUGIN_PATH")/libveriobjc_rt.a"
if [ -e "$REPO_ROOT/examples/lowlatency/classes/hft_oo_unity.m" ]; then
    echo "[FAIL] Task 7f.6b requires examples/lowlatency/classes/hft_oo_unity.m to remain retired!"
    exit 1
fi
if [ -e "$REPO_ROOT/examples/lowlatency/feed_book_pipeline_compat_v1.h" ]; then
    echo "[FAIL] Task 7f.8 requires examples/lowlatency/feed_book_pipeline_compat_v1.h to remain retired!"
    exit 1
fi
if grep -rn --exclude="run_examples_smoke_test.sh" "feed_book_pipeline_compat_v1\.h" \
        "$REPO_ROOT/examples" "$REPO_ROOT/tests" "$REPO_ROOT/rt" "$REPO_ROOT/vstd" \
        "$REPO_ROOT/sys0" "$REPO_ROOT/hw" "$REPO_ROOT/host" >/dev/null 2>&1; then
    echo "[FAIL] Task 7f.8 CI guard: found remaining reference(s) to retired feed_book_pipeline_compat_v1.h!"
    grep -rn --exclude="run_examples_smoke_test.sh" "feed_book_pipeline_compat_v1\.h" \
        "$REPO_ROOT/examples" "$REPO_ROOT/tests" "$REPO_ROOT/rt" "$REPO_ROOT/vstd" \
        "$REPO_ROOT/sys0" "$REPO_ROOT/hw" "$REPO_ROOT/host"
    exit 1
fi
if [ -e "$REPO_ROOT/examples/lowlatency/classes/HftPollable.m" ]; then
    echo "[FAIL] examples/lowlatency/classes/HftPollable.m must remain retired (HftPollable is abstract under LG-014 / Task 7u.8.4)"
    exit 1
fi
ABS_HFT_POLLABLE_SRC="$TMP_HFT_CLASSES_DIR/reject_alloc_abstract_hft_pollable.m"
cat > "$ABS_HFT_POLLABLE_SRC" <<'EOF'
#include "HftPollable.h"
int main(void) {
    uint8_t mem[256] veriObjC(aligned(64));
    struct veriobjc_stack arena;
    veriobjc_stack_init(&arena, mem, sizeof(mem));
    HftPollable *p = veriobjc_alloc_sealed(HftPollable, &arena);
    return p != (HftPollable *)0 ? 0 : 1;
}
EOF
if ABS_HFT_ERR=$(clang-23 -std=gnu23 -O2 -Werror -Wno-objc-root-class -fblocks \
    -Xclang -load -Xclang "$PLUGIN_PATH" \
    -Xclang -add-plugin -Xclang veriobjc-check \
    -fpass-plugin="$PLUGIN_PATH" \
    -I"$REPO_ROOT/examples/lowlatency" \
    -I"$REPO_ROOT/rt/include" \
    -I"$REPO_ROOT/vstd/include" \
    -I"$REPO_ROOT/sys0/include" \
    -I"$REPO_ROOT/hw/include" \
    -I"$REPO_ROOT/host/include" \
    -c "$ABS_HFT_POLLABLE_SRC" \
    -o "$TMP_HFT_CLASSES_DIR/reject_alloc_abstract_hft_pollable.o" 2>&1); then
    echo "[FAIL] Expected veriobjc_alloc_sealed(HftPollable, &arena) to be rejected at compile time (VOBJC-DYN-021)"
    exit 1
fi
if ! printf '%s\n' "$ABS_HFT_ERR" | grep -q '\[VOBJC-DYN-021\]'; then
    echo "[FAIL] Expected [VOBJC-DYN-021] when allocating abstract HftPollable, got:"
    echo "$ABS_HFT_ERR"
    exit 1
fi
echo "[PASS] Abstract HftPollable allocation rejected at compile time with [VOBJC-DYN-021]."

HFT_OO_CLASS_NAMES=(
    "HftOrderBook"
    "HftLedger"
    "HftAuditChannel"
    "HftQuoteTimerPollable"
    "HftMarketDataRxPollable"
    "HftBatchAckPollable"
    "HftPollableRunloop"
    "HftFeedPipeline"
    "HftReplayer"
)
HFT_OO_CLASS_OBJS=()
for hft_cls in "${HFT_OO_CLASS_NAMES[@]}"; do
    hft_cls_src="$REPO_ROOT/examples/lowlatency/classes/${hft_cls}.m"
    hft_cls_obj="$TMP_HFT_CLASSES_DIR/${hft_cls}.o"
    if [ ! -f "$hft_cls_src" ]; then
        echo "[FAIL] Missing OO class TU: $hft_cls_src"
        exit 1
    fi
    echo "[RUN] Block 7b OO Class TU: lowlatency/classes/${hft_cls}.m"
    clang-23 -std=gnu23 -O2 -Werror -Wno-objc-root-class -fblocks \
             -Xclang -load -Xclang "$PLUGIN_PATH" \
             -Xclang -add-plugin -Xclang veriobjc-check \
             -fpass-plugin="$PLUGIN_PATH" \
             -I"$REPO_ROOT/examples/lowlatency" \
             -I"$REPO_ROOT/rt/include" \
             -I"$REPO_ROOT/vstd/include" \
             -I"$REPO_ROOT/sys0/include" \
             -I"$REPO_ROOT/hw/include" \
             -I"$REPO_ROOT/host/include" \
             -c "$hft_cls_src" \
             -o "$hft_cls_obj"
    if nm "$hft_cls_obj" | grep -qE "objc_msgSend|objc_msg_lookup|__objc_exec_class|_OBJC_CLASS_|_OBJC_METACLASS_|objc_enumerationMutation|_NSConcreteStackBlock|_NSConcreteGlobalBlock|_Block_object_assign|U malloc|U free"; then
        echo "[FAIL] lowlatency/classes/${hft_cls}.m emitted forbidden ObjC runtime, block runtime, or heap symbol!"
        nm "$hft_cls_obj"
        exit 1
    fi
    HFT_OO_CLASS_OBJS+=("$hft_cls_obj")
done
echo "[PASS] All ${#HFT_OO_CLASS_OBJS[@]} OO flagship class TUs compiled at -O2 & nm-audited cleanly."

REQUIRED_LOWLATENCY=(
    "pipeline.m"
    "pipeline_oo.m"
    "hft_pipeline_bench.m"
    "blocklist_orderbook.m"
    "arena_trace_sweep.m"
    "false_sharing_bench.m"
    "pipeline_batch_drain.m"
    "pipeline_checkpoint_replay.m"
    "parallel_partitioned_determinism.m"
    "model_product_static_dispatch.m"
)
for req_ll in "${REQUIRED_LOWLATENCY[@]}"; do
    if [ ! -f "$REPO_ROOT/examples/lowlatency/$req_ll" ]; then
        echo "[FAIL] Missing required Block 7b example: examples/lowlatency/$req_ll"
        exit 1
    fi
done

for ll_file in "$REPO_ROOT"/examples/lowlatency/*.m; do
    base_name="lowlatency/$(basename "$ll_file")"
    echo "[RUN] Block 7b Low-Latency Example: $base_name"

    clang-23 -std=gnu23 -O2 -Werror -Wno-objc-root-class -fblocks \
             -Xclang -load -Xclang "$PLUGIN_PATH" \
             -Xclang -add-plugin -Xclang veriobjc-check \
             -fpass-plugin="$PLUGIN_PATH" \
             -I"$REPO_ROOT/rt/include" \
             -I"$REPO_ROOT/vstd/include" \
             -I"$REPO_ROOT/sys0/include" \
             -I"$REPO_ROOT/hw/include" \
             -I"$REPO_ROOT/host/include" \
             -c "$ll_file" \
             -o "$TMP_OBJ"

    if nm "$TMP_OBJ" | grep -qE "objc_msgSend|objc_msg_lookup|__objc_exec_class|_OBJC_CLASS_|_OBJC_METACLASS_|objc_enumerationMutation|_NSConcreteStackBlock|_NSConcreteGlobalBlock|_Block_object_assign|U malloc|U free"; then
        echo "[FAIL] $base_name emitted forbidden ObjC runtime, block runtime, or heap symbol!"
        nm "$TMP_OBJ"
        exit 1
    fi

    clang-23 -std=gnu23 -O2 -Werror -Wno-objc-root-class -fblocks \
             -DVERIOBJC_EXAMPLE_MAIN \
             -Xclang -load -Xclang "$PLUGIN_PATH" \
             -Xclang -add-plugin -Xclang veriobjc-check \
             -fpass-plugin="$PLUGIN_PATH" \
             -I"$REPO_ROOT/rt/include" \
             -I"$REPO_ROOT/vstd/include" \
             -I"$REPO_ROOT/sys0/include" \
             -I"$REPO_ROOT/hw/include" \
             -I"$REPO_ROOT/host/include" \
             "$ll_file" "${HFT_OO_CLASS_OBJS[@]}" "$RT_ARCHIVE" -lpthread \
             -o "$TMP_SEALED_BIN"

    if nm "$TMP_SEALED_BIN" | grep -qE "objc_msgSend|objc_msg_lookup|__objc_exec_class|_OBJC_CLASS_|_OBJC_METACLASS_|[[:space:]]U[[:space:]]+malloc|[[:space:]]U[[:space:]]+free"; then
        echo "[FAIL] $base_name standalone executable contains forbidden ObjC runtime or heap symbols!"
        nm "$TMP_SEALED_BIN"
        exit 1
    fi

    "$TMP_SEALED_BIN"
    echo "[PASS] $base_name compiled, nm-audited, linked without -lobjc, and executed cleanly."
done

# 2. Compile and audit Freestanding C (.c) kernel examples
for c_file in "$REPO_ROOT"/examples/*.c; do
    base_name=$(basename "$c_file")
    echo "[RUN] Freestanding Kernel Example: $base_name"

    clang-23 -O2 -ffreestanding -nostdlib -Werror \
             -Xclang -load -Xclang "$PLUGIN_PATH" \
             -Xclang -add-plugin -Xclang veriobjc-check \
             -I"$REPO_ROOT/rt/include" \
             -I"$REPO_ROOT/sys0/include" \
             -c "$c_file" \
             -o "$TMP_OBJ"

    # Verify zero undefined external symbols (U)
    if nm "$TMP_OBJ" | grep -q " U "; then
        echo "[FAIL] $base_name contains undefined external symbol(s) in freestanding mode!"
        nm "$TMP_OBJ"
        exit 1
    fi

    echo "[PASS] $base_name compiled cleanly in freestanding mode (0 undefined external symbols)."
done

# 3. Link & run standalone @sealed executables end-to-end WITHOUT -lobjc
for standalone_ex in "sealed_synth_hierarchy.m" "sealed_mixed_scope.m" "sealed_pollable_effect_dispatch.m" "batch_cold_drain.m" "steady_phase_barrier.m" "indirect_call_escape_quarantine.m" "probe_shapes_and_opaque_audit.m" "private_class_extension_methods.m" "collaborator_wiring_invariant.m"; do
    echo "[RUN] Standalone Executable Example: $standalone_ex"
    clang-23 -std=gnu23 -O2 -Werror -fblocks \
             -DVERIOBJC_EXAMPLE_MAIN=1 \
             -Xclang -load -Xclang "$PLUGIN_PATH" \
             -Xclang -add-plugin -Xclang veriobjc-check \
             -fpass-plugin="$PLUGIN_PATH" \
             -I"$REPO_ROOT/rt/include" \
             -I"$REPO_ROOT/vstd/include" \
             -I"$REPO_ROOT/sys0/include" \
             "$REPO_ROOT/examples/$standalone_ex" \
             -o "$TMP_SEALED_BIN"

    if nm "$TMP_SEALED_BIN" | grep -qE "objc_msgSend|objc_msg_lookup|__objc_exec_class|_OBJC_CLASS_|_OBJC_METACLASS_|[[:space:]]U[[:space:]]+malloc|[[:space:]]U[[:space:]]+free"; then
        echo "[FAIL] $standalone_ex linked binary contains forbidden ObjC runtime or heap symbols!"
        nm "$TMP_SEALED_BIN"
        exit 1
    fi

    if [[ "$standalone_ex" == "private_class_extension_methods.m" ]]; then
        if nm "$TMP_SEALED_BIN" | grep -qE "[[:space:]]T[[:space:]]+_i_BracketOrderBook__(wipeSlotsCold|findActiveSlot_|findEmptySlot|deactivateSlot_)"; then
            echo "[FAIL] private_class_extension_methods.m globally exported a .m-private class-extension method!"
            nm "$TMP_SEALED_BIN"
            exit 1
        fi
    fi

    "$TMP_SEALED_BIN"
    echo "[PASS] $standalone_ex linked without -lobjc and executed end-to-end cleanly."
done

# 3b. Task 7f.6b: Compile, nm-audit, link (without -lobjc), and execute 2-TU @sealed/@final example
echo "[RUN] Multi-TU @sealed/@final Executable Example: multi_tu_sealed_dispatch.m + multi_tu/multi_tu_sealed_impl.m"
TMP_MTU_DIR=$(mktemp -d /tmp/veriobjc_mtu_ex_XXXXXX)
clang-23 -std=gnu23 -O2 -Werror -fblocks \
         -Xclang -load -Xclang "$PLUGIN_PATH" \
         -Xclang -add-plugin -Xclang veriobjc-check \
         -fpass-plugin="$PLUGIN_PATH" \
         -I"$REPO_ROOT/rt/include" \
         -c "$REPO_ROOT/examples/multi_tu/multi_tu_sealed_impl.m" \
         -o "$TMP_MTU_DIR/multi_tu_sealed_impl.o"
clang-23 -std=gnu23 -O2 -Werror -fblocks \
         -DVERIOBJC_EXAMPLE_MAIN=1 \
         -Xclang -load -Xclang "$PLUGIN_PATH" \
         -Xclang -add-plugin -Xclang veriobjc-check \
         -fpass-plugin="$PLUGIN_PATH" \
         -I"$REPO_ROOT/rt/include" \
         -c "$REPO_ROOT/examples/multi_tu_sealed_dispatch.m" \
         -o "$TMP_MTU_DIR/multi_tu_sealed_dispatch.o"
for mtu_obj in "$TMP_MTU_DIR/multi_tu_sealed_impl.o" "$TMP_MTU_DIR/multi_tu_sealed_dispatch.o"; do
    if nm "$mtu_obj" | grep -qE "objc_msgSend|objc_msg_lookup|__objc_exec_class|_OBJC_CLASS_|_OBJC_METACLASS_|[[:space:]]U[[:space:]]+malloc|[[:space:]]U[[:space:]]+free"; then
        echo "[FAIL] $(basename "$mtu_obj") emitted forbidden ObjC runtime or heap symbol!"
        nm "$mtu_obj"
        rm -rf "$TMP_MTU_DIR"
        exit 1
    fi
done
clang-23 "$TMP_MTU_DIR/multi_tu_sealed_impl.o" "$TMP_MTU_DIR/multi_tu_sealed_dispatch.o" "$RT_ARCHIVE" \
         -o "$TMP_MTU_DIR/multi_tu_sealed_bin"
if nm "$TMP_MTU_DIR/multi_tu_sealed_bin" | grep -qE "objc_msgSend|objc_msg_lookup|__objc_exec_class|_OBJC_CLASS_|_OBJC_METACLASS_|[[:space:]]U[[:space:]]+malloc|[[:space:]]U[[:space:]]+free"; then
    echo "[FAIL] multi_tu_sealed_bin contains forbidden ObjC runtime or heap symbol!"
    nm "$TMP_MTU_DIR/multi_tu_sealed_bin"
    rm -rf "$TMP_MTU_DIR"
    exit 1
fi
"$TMP_MTU_DIR/multi_tu_sealed_bin"
rm -rf "$TMP_MTU_DIR"
echo "[PASS] multi_tu_sealed_dispatch.m + multi_tu/multi_tu_sealed_impl.m compiled (-O2), linked without -lobjc, and exited 0."

# 3c. Task 7u.8.2 (LG-014 + VOBJC-META-017): Multi-TU veriObjC(abstract) @sealed 2-TU compile, nm/objdump audit, link & run
echo "[RUN] Multi-TU veriObjC(abstract) @sealed Executable Example: abstract_sealed_dispatch.m + multi_tu/abstract_sealed_leaves.m"
TMP_ABS_DIR=$(mktemp -d /tmp/veriobjc_abs_ex_XXXXXX)
clang-23 -std=gnu23 -O2 -Werror -fblocks \
         -Xclang -load -Xclang "$PLUGIN_PATH" \
         -Xclang -add-plugin -Xclang veriobjc-check \
         -fpass-plugin="$PLUGIN_PATH" \
         -I"$REPO_ROOT/rt/include" \
         -I"$REPO_ROOT/vstd/include" \
         -c "$REPO_ROOT/examples/multi_tu/abstract_sealed_leaves.m" \
         -o "$TMP_ABS_DIR/abstract_sealed_leaves.o"
clang-23 -std=gnu23 -O2 -Werror -fblocks \
         -Xclang -load -Xclang "$PLUGIN_PATH" \
         -Xclang -add-plugin -Xclang veriobjc-check \
         -fpass-plugin="$PLUGIN_PATH" \
         -I"$REPO_ROOT/rt/include" \
         -I"$REPO_ROOT/vstd/include" \
         -c "$REPO_ROOT/examples/abstract_sealed_dispatch.m" \
         -o "$TMP_ABS_DIR/abstract_sealed_dispatch.o"
for abs_obj in "$TMP_ABS_DIR/abstract_sealed_leaves.o" "$TMP_ABS_DIR/abstract_sealed_dispatch.o"; do
    if nm "$abs_obj" | grep -qE "objc_msgSend|objc_msg_lookup|__objc_exec_class|_OBJC_CLASS_|_OBJC_METACLASS_|_i_AbstractPacketPolicy__|[[:space:]]U[[:space:]]+malloc|[[:space:]]U[[:space:]]+free"; then
        echo "[FAIL] $(basename "$abs_obj") emitted forbidden ObjC runtime, heap, or abstract base _i_AbstractPacketPolicy__* symbol!"
        nm "$abs_obj"
        rm -rf "$TMP_ABS_DIR"
        exit 1
    fi
done
if nm "$TMP_ABS_DIR/abstract_sealed_leaves.o" | grep -qE "[[:space:]]T[[:space:]]+_i_SumThresholdPolicy__clampByte_"; then
    echo "[FAIL] abstract_sealed_leaves.o globally exported private extension method _i_SumThresholdPolicy__clampByte_!"
    nm "$TMP_ABS_DIR/abstract_sealed_leaves.o"
    rm -rf "$TMP_ABS_DIR"
    exit 1
fi
clang-23 "$TMP_ABS_DIR/abstract_sealed_leaves.o" "$TMP_ABS_DIR/abstract_sealed_dispatch.o" "$RT_ARCHIVE" \
         -o "$TMP_ABS_DIR/abstract_sealed_bin"
if nm "$TMP_ABS_DIR/abstract_sealed_bin" | grep -qE "objc_msgSend|objc_msg_lookup|__objc_exec_class|_OBJC_CLASS_|_OBJC_METACLASS_|_i_AbstractPacketPolicy__|[[:space:]]U[[:space:]]+malloc|[[:space:]]U[[:space:]]+free"; then
    echo "[FAIL] abstract_sealed_bin contains forbidden ObjC runtime, heap, or abstract base symbol!"
    nm "$TMP_ABS_DIR/abstract_sealed_bin"
    rm -rf "$TMP_ABS_DIR"
    exit 1
fi
"$TMP_ABS_DIR/abstract_sealed_bin"
rm -rf "$TMP_ABS_DIR"
echo "[PASS] abstract_sealed_dispatch.m + multi_tu/abstract_sealed_leaves.m compiled (-O2), emitted 0 _i_AbstractPacketPolicy__* symbols, linked without -lobjc, and exited 0."

# 4. Verify real Z3 SMT contract proof on examples/vcontracts_bounds_proof.m
echo "[RUN] Z3 SMT Contract Proof Example: vcontracts_bounds_proof.m"
Z3_EX_OUT=$(clang-23 -std=gnu23 -O2 -Werror -fblocks \
                     -Xclang -load -Xclang "$PLUGIN_PATH" \
                     -Xclang -add-plugin -Xclang veriobjc-check \
                     -Xclang -plugin-arg-veriobjc-check -Xclang --smt-verify \
                     -Xclang -plugin-arg-veriobjc-check -Xclang --smt-report \
                     -I"$REPO_ROOT/rt/include" \
                     -I"$REPO_ROOT/vstd/include" \
                     -fsyntax-only "$REPO_ROOT/examples/vcontracts_bounds_proof.m" 2>&1)
for proven_fn in "clamp_limit_price" "round_up_dma_frame_64"; do
    if ! echo "$Z3_EX_OUT" | grep -q "Function: $proven_fn | .*Solver: Z3 version .* | Status: UNSAT_PROVEN"; then
        echo "[FAIL] Expected Z3 to prove $proven_fn UNSAT_PROVEN in vcontracts_bounds_proof.m!"
        echo "$Z3_EX_OUT"
        exit 1
    fi
done
echo "[PASS] vcontracts_bounds_proof.m verified UNSAT_PROVEN by real Z3."

echo "[RUN] Z3 SMT Contract Proof Example: canonical_veriobjc_annotations.m"
Z3_CANON_OUT=$(clang-23 -std=gnu23 -O2 -Werror -fblocks \
                        -Xclang -load -Xclang "$PLUGIN_PATH" \
                        -Xclang -add-plugin -Xclang veriobjc-check \
                        -Xclang -plugin-arg-veriobjc-check -Xclang --smt-verify \
                        -Xclang -plugin-arg-veriobjc-check -Xclang --smt-report \
                        -I"$REPO_ROOT/rt/include" \
                        -I"$REPO_ROOT/vstd/include" \
                        -fsyntax-only "$REPO_ROOT/examples/canonical_veriobjc_annotations.m" 2>&1)
if ! echo "$Z3_CANON_OUT" | grep -q "Function: canonical_apply_venue_spread | .*Solver: Z3 version .* | Status: UNSAT_PROVEN"; then
    echo "[FAIL] Expected Z3 to prove canonical_apply_venue_spread UNSAT_PROVEN in canonical_veriobjc_annotations.m!"
    echo "$Z3_CANON_OUT"
    exit 1
fi
echo "[PASS] canonical_veriobjc_annotations.m verified UNSAT_PROVEN by real Z3."

# 5. Task 7f.1 Live Survivor Baseline Diff & Injected-Survivor Self-Test on examples/lowlatency/pipeline.m
echo "[RUN] Live Survivor Baseline Diff: examples/lowlatency/pipeline.m"
SURV_BASELINE="$REPO_ROOT/fixtures/survivor_7b_pipeline_v1.txt"
if [ ! -f "$SURV_BASELINE" ]; then
    echo "[FAIL] Missing committed survivor baseline: $SURV_BASELINE"
    exit 1
fi
TMP_SURV_LIVE=$(mktemp /tmp/veriobjc_surv_live_XXXXXX.txt)
TMP_SURV_BAD_SRC=$(mktemp /tmp/veriobjc_surv_bad_XXXXXX.m)
TMP_SURV_BAD_OUT=$(mktemp /tmp/veriobjc_surv_bad_out_XXXXXX.txt)
clang-23 -std=gnu23 -O2 -Werror -Wno-objc-root-class -fblocks \
         -Xclang -load -Xclang "$PLUGIN_PATH" \
         -Xclang -add-plugin -Xclang veriobjc-check \
         -Xclang -plugin-arg-veriobjc-check -Xclang --effects-report \
         -Xclang -plugin-arg-veriobjc-check -Xclang --branch-report \
         -Xclang -plugin-arg-veriobjc-check -Xclang --mono-report \
         -I"$REPO_ROOT/rt/include" \
         -I"$REPO_ROOT/vstd/include" \
         -I"$REPO_ROOT/sys0/include" \
         -I"$REPO_ROOT/hw/include" \
         -I"$REPO_ROOT/host/include" \
         -fsyntax-only "$REPO_ROOT/examples/lowlatency/pipeline.m" 2> "$TMP_SURV_LIVE"
if ! diff -u "$SURV_BASELINE" "$TMP_SURV_LIVE"; then
    rm -f "$TMP_SURV_LIVE" "$TMP_SURV_BAD_SRC" "$TMP_SURV_BAD_OUT"
    echo "[FAIL] Live --effects-report / --branch-report output drifted from $SURV_BASELINE!"
    exit 1
fi

# Negative self-test: inject an extra @io call site into a copy of pipeline.m and verify diff fails
{
    cat "$REPO_ROOT/examples/lowlatency/pipeline.m"
    printf '\nveriObjC(effect_io) static void __injected_io_probe(void) {}\nveriObjC(cold, effect_io) void __injected_caller(void) { __injected_io_probe(); }\n'
} > "$TMP_SURV_BAD_SRC"
clang-23 -std=gnu23 -O2 -Werror -Wno-objc-root-class -fblocks \
         -Xclang -load -Xclang "$PLUGIN_PATH" \
         -Xclang -add-plugin -Xclang veriobjc-check \
         -Xclang -plugin-arg-veriobjc-check -Xclang --effects-report \
         -Xclang -plugin-arg-veriobjc-check -Xclang --branch-report \
         -Xclang -plugin-arg-veriobjc-check -Xclang --mono-report \
         -I"$REPO_ROOT/examples/lowlatency" \
         -I"$REPO_ROOT/rt/include" \
         -I"$REPO_ROOT/vstd/include" \
         -I"$REPO_ROOT/sys0/include" \
         -I"$REPO_ROOT/hw/include" \
         -I"$REPO_ROOT/host/include" \
         -fsyntax-only "$TMP_SURV_BAD_SRC" 2> "$TMP_SURV_BAD_OUT"
if diff -u "$SURV_BASELINE" "$TMP_SURV_BAD_OUT" >/dev/null 2>&1; then
    rm -f "$TMP_SURV_LIVE" "$TMP_SURV_BAD_SRC" "$TMP_SURV_BAD_OUT"
    echo "[FAIL] Survivor diff self-test failed: injected @io survivor was NOT caught!"
    exit 1
fi
rm -f "$TMP_SURV_LIVE" "$TMP_SURV_BAD_SRC" "$TMP_SURV_BAD_OUT"
echo "[PASS] Live survivor report matches committed baseline (injected @io regression rejected)."

# 6. Step 1 Encapsulation Compile-Fail Self-Tests: outside code cannot reach a live HftOrderBook slot
echo "[RUN] HftOrderBook Live-Slot Encapsulation Compile-Fail Checks"
TMP_ENCAP_SRC=$(mktemp /tmp/veriobjc_encap_XXXXXX.m)
cat > "$TMP_ENCAP_SRC" << 'EOF'
#include "feed_book_pipeline_oo.h"
veriObjC(nolatency)
void illegal_reach_live_slot(HftOrderBook *book) {
    if (book) {
        (void)[book findActiveOrderId:101ULL];
    }
}
EOF
if clang-23 -std=gnu23 -O2 -Werror -fblocks \
            -Xclang -load -Xclang "$PLUGIN_PATH" \
            -Xclang -add-plugin -Xclang veriobjc-check \
            -I"$REPO_ROOT/examples/lowlatency" \
            -I"$REPO_ROOT/rt/include" \
            -I"$REPO_ROOT/vstd/include" \
            -I"$REPO_ROOT/sys0/include" \
            -fsyntax-only "$TMP_ENCAP_SRC" >/dev/null 2>&1; then
    rm -f "$TMP_ENCAP_SRC"
    echo "[FAIL] Outside code was able to reach a live HftOrderBook slot via findActiveOrderId:!"
    exit 1
fi

cat > "$TMP_ENCAP_SRC" << 'EOF'
#include "feed_book_pipeline_oo.h"
veriObjC(nolatency)
void illegal_reach_private_ivar(HftOrderBook *book) {
    if (book) {
        (void)vblocklist_len(&book->orders);
    }
}
EOF
if clang-23 -std=gnu23 -O2 -Werror -fblocks \
            -Xclang -load -Xclang "$PLUGIN_PATH" \
            -Xclang -add-plugin -Xclang veriobjc-check \
            -I"$REPO_ROOT/examples/lowlatency" \
            -I"$REPO_ROOT/rt/include" \
            -I"$REPO_ROOT/vstd/include" \
            -I"$REPO_ROOT/sys0/include" \
            -fsyntax-only "$TMP_ENCAP_SRC" >/dev/null 2>&1; then
    rm -f "$TMP_ENCAP_SRC"
    echo "[FAIL] Outside code was able to access @private HftOrderBook->orders!"
    exit 1
fi

cat > "$TMP_ENCAP_SRC" << 'EOF'
#include "feed_book_pipeline_oo.h"
veriObjC(nolatency)
void illegal_call_private_ledger_append(HftLedger *ledger, const uint8_t *buf) {
    if (ledger && buf) {
        (void)[ledger appendJournalSource:1u sourceId:1u payload:buf bytes:8u at:(vticks){ .raw = 1ULL }];
    }
}
EOF
if clang-23 -std=gnu23 -O2 -Werror -fblocks \
            -Xclang -load -Xclang "$PLUGIN_PATH" \
            -Xclang -add-plugin -Xclang veriobjc-check \
            -I"$REPO_ROOT/examples/lowlatency" \
            -I"$REPO_ROOT/rt/include" \
            -I"$REPO_ROOT/vstd/include" \
            -I"$REPO_ROOT/sys0/include" \
            -fsyntax-only "$TMP_ENCAP_SRC" >/dev/null 2>&1; then
    rm -f "$TMP_ENCAP_SRC"
    echo "[FAIL] Outside code was able to call private HftLedger appendJournalSource:...!"
    exit 1
fi

cat > "$TMP_ENCAP_SRC" << 'EOF'
#include "feed_book_pipeline_oo.h"
veriObjC(cold)
void illegal_reach_replayer_book(HftReplayer *replayer) {
    if (replayer) {
        (void)[replayer book];
    }
}
EOF
if clang-23 -std=gnu23 -O2 -Werror -fblocks \
            -Xclang -load -Xclang "$PLUGIN_PATH" \
            -Xclang -add-plugin -Xclang veriobjc-check \
            -I"$REPO_ROOT/examples/lowlatency" \
            -I"$REPO_ROOT/rt/include" \
            -I"$REPO_ROOT/vstd/include" \
            -I"$REPO_ROOT/sys0/include" \
            -fsyntax-only "$TMP_ENCAP_SRC" >/dev/null 2>&1; then
    rm -f "$TMP_ENCAP_SRC"
    echo "[FAIL] Outside code was able to extract HftReplayer's private HftOrderBook collaborator via [replayer book]!"
    exit 1
fi
rm -f "$TMP_ENCAP_SRC"
echo "[PASS] Outside code cannot reach a live HftOrderBook slot, private HftLedger append, HftReplayer book, or @private ivars."

# 7. Step 4 Header-Split Gate: zero @implementation blocks in any .h under examples/lowlatency/
echo "[RUN] Low-Latency Per-Class Header Split Audit"
for ll_hdr in "$REPO_ROOT"/examples/lowlatency/*.h; do
    if grep -qE "^[[:space:]]*@implementation\\b" "$ll_hdr"; then
        echo "[FAIL] Header $(basename "$ll_hdr") contains an @implementation block!"
        exit 1
    fi
done
for ll_cls_hdr in \
    "hft_oo_types.h" \
    "HftOrderBook.h" \
    "HftLedger.h" \
    "HftAuditChannel.h" \
    "HftPollable.h" \
    "HftQuoteTimerPollable.h" \
    "HftMarketDataRxPollable.h" \
    "HftBatchAckPollable.h" \
    "HftPollableRunloop.h" \
    "HftFeedPipeline.h" \
    "HftReplayer.h"; do
    if [ ! -f "$REPO_ROOT/examples/lowlatency/$ll_cls_hdr" ]; then
        echo "[FAIL] Missing per-class header examples/lowlatency/$ll_cls_hdr!"
        exit 1
    fi
    clang-23 -std=gnu23 -O2 -Werror -Wno-objc-root-class -fblocks \
             -Xclang -load -Xclang "$PLUGIN_PATH" \
             -Xclang -add-plugin -Xclang veriobjc-check \
             -I"$REPO_ROOT/examples/lowlatency" \
             -I"$REPO_ROOT/rt/include" \
             -I"$REPO_ROOT/vstd/include" \
             -I"$REPO_ROOT/sys0/include" \
             -x objective-c-header -fsyntax-only "$REPO_ROOT/examples/lowlatency/$ll_cls_hdr"
done
echo "[PASS] Zero @implementation blocks in examples/lowlatency/*.h; all 11 split headers parse standalone."

# 8. Step 8 Satellite OO Migration Gate: satellites drive HftFeedPipeline, never frozen feed_book_pipeline.h
if grep -nE 'feed_book_pipeline\.h|hft_pipeline_ctx' \
    "$REPO_ROOT/examples/lowlatency/pipeline_batch_drain.m" \
    "$REPO_ROOT/examples/lowlatency/pipeline_checkpoint_replay.m" >/dev/null 2>&1; then
    echo "[FAIL] Satellite low-latency example still depends on frozen callback baseline feed_book_pipeline.h!"
    grep -nE 'feed_book_pipeline\.h|hft_pipeline_ctx' \
        "$REPO_ROOT/examples/lowlatency/pipeline_batch_drain.m" \
        "$REPO_ROOT/examples/lowlatency/pipeline_checkpoint_replay.m" || true
    exit 1
fi
echo "[PASS] Both low-latency pipeline satellites drive HftFeedPipeline (zero feed_book_pipeline.h dependency)."

# 9. Task 7f.6 --opaque-report Zero-Unanalyzed-Construct Steady-Path Gate & Injected-Regression Self-Test
echo "[RUN] --opaque-report Zero-Unanalyzed-Construct Steady-Path Audit"
TMP_OPQ_OUT=$(mktemp /tmp/veriobjc_opaque_oo_XXXXXX.txt)
TMP_OPQ_BAD_SRC=$(mktemp /tmp/veriobjc_opaque_bad_XXXXXX.m)
TMP_OPQ_BAD_OUT=$(mktemp /tmp/veriobjc_opaque_bad_out_XXXXXX.txt)
: > "$TMP_OPQ_OUT"
for opq_tu in \
    "$REPO_ROOT/examples/lowlatency/pipeline_oo.m" \
    "$REPO_ROOT"/examples/lowlatency/classes/Hft*.m; do
    clang-23 -std=gnu23 -O2 -Werror -Wno-objc-root-class -fblocks \
             -Xclang -load -Xclang "$PLUGIN_PATH" \
             -Xclang -add-plugin -Xclang veriobjc-check \
             -Xclang -plugin-arg-veriobjc-check -Xclang --opaque-report \
             -I"$REPO_ROOT/examples/lowlatency" \
             -I"$REPO_ROOT/rt/include" \
             -I"$REPO_ROOT/vstd/include" \
             -I"$REPO_ROOT/sys0/include" \
             -I"$REPO_ROOT/hw/include" \
             -I"$REPO_ROOT/host/include" \
             -fsyntax-only "$opq_tu" 2>> "$TMP_OPQ_OUT"
done

for steady_fn in \
    "-[HftFeedPipeline enqueueWireFrame:]" \
    "-[HftFeedPipeline stepSteady]" \
    "-[HftFeedPipeline hotStep:]" \
    "-[HftPollableRunloop stepAt:trace:]" \
    "-[HftQuoteTimerPollable poll:budget:]" \
    "-[HftMarketDataRxPollable poll:budget:]" \
    "-[HftBatchAckPollable poll:budget:]" \
    "-[HftOrderBook applyDecodedEvent:at:]" \
    "-[HftOrderBook computeSnapshot:]"; do
    if ! grep -qF "[VeriObjC --opaque-report] Function: $steady_fn | Opaque: 0 (fully-analyzed)" "$TMP_OPQ_OUT"; then
        echo "[FAIL] Steady flagship callable '$steady_fn' did not report Opaque: 0 (fully-analyzed)!"
        cat "$TMP_OPQ_OUT"
        rm -f "$TMP_OPQ_OUT" "$TMP_OPQ_BAD_SRC" "$TMP_OPQ_BAD_OUT"
        exit 1
    fi
done

# Negative self-test: inject inline asm into a steady function and verify --opaque-report catches it
cat > "$TMP_OPQ_BAD_SRC" << 'EOF'
#include "veriobjc_runtime.h"
veriObjC(steady_begin);
veriObjC(nolatency)
int __injected_opaque_asm_probe(int x) {
    __asm__ __volatile__("" ::: "memory");
    return x;
}
veriObjC(steady_end);
EOF
clang-23 -std=gnu23 -O2 -Werror -fblocks \
         -Xclang -load -Xclang "$PLUGIN_PATH" \
         -Xclang -add-plugin -Xclang veriobjc-check \
         -Xclang -plugin-arg-veriobjc-check -Xclang --opaque-report \
         -I"$REPO_ROOT/rt/include" \
         -fsyntax-only "$TMP_OPQ_BAD_SRC" 2> "$TMP_OPQ_BAD_OUT"
if ! grep -qF "[VeriObjC --opaque-report] Function: __injected_opaque_asm_probe | " "$TMP_OPQ_BAD_OUT" || \
   ! grep -qF "@inline-asm" "$TMP_OPQ_BAD_OUT"; then
    echo "[FAIL] --opaque-report self-test failed: injected @inline-asm construct was NOT reported!"
    cat "$TMP_OPQ_BAD_OUT"
    rm -f "$TMP_OPQ_OUT" "$TMP_OPQ_BAD_SRC" "$TMP_OPQ_BAD_OUT"
    exit 1
fi
rm -f "$TMP_OPQ_OUT" "$TMP_OPQ_BAD_SRC" "$TMP_OPQ_BAD_OUT"
echo "[PASS] Flagship steady path reports Opaque: 0 (fully-analyzed) across all steady methods (injected @inline-asm caught)."

echo "=== All Examples Smoke & Acceptance Tests Passed! ==="
exit 0
