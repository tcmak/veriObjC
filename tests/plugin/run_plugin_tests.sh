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

echo "=== VeriObjC Plugin Test Runner ==="
echo "Testing Plugin: $PLUGIN_PATH"
echo "Repository Root: $REPO_ROOT"

# 1. Positive Tests (Must pass and emit ZERO objc_msgSend / objc_msg_lookup references)
TMP_OBJ=$(mktemp /tmp/veriobjc_pos_XXXXXX.o)
trap 'rm -f "$TMP_OBJ"' EXIT

for pos_file in "$REPO_ROOT"/tests/plugin/positive/*.m; do
    echo "[RUN] Positive Test: $(basename "$pos_file")"
    clang-23 -std=gnu23 -fblocks \
             -Xclang -load -Xclang "$PLUGIN_PATH" \
             -Xclang -add-plugin -Xclang veriobjc-check \
             -I"$REPO_ROOT/rt/include" \
             -I"$REPO_ROOT/vstd/include" \
             -I"$REPO_ROOT/sys0/include" \
             -I"$REPO_ROOT/hw/include" \
             -I"$REPO_ROOT/host/include" \
             -isystem "$REPO_ROOT/tests/plugin/isystem_ext" \
             -c "$pos_file" \
             -o "$TMP_OBJ"
    if nm "$TMP_OBJ" | grep -qE "objc_msgSend|objc_msg_lookup|__objc_exec_class|_OBJC_CLASS_|_OBJC_METACLASS_|objc_enumerationMutation|_NSConcreteStackBlock|_NSConcreteGlobalBlock|_Block_object_assign"; then
        echo "[FAIL] Positive Test $(basename "$pos_file") emitted forbidden dynamic dispatch, ObjC runtime, or block runtime symbol!"
        nm "$TMP_OBJ"
        exit 1
    fi
    if [[ "$(basename "$pos_file")" == "test_valid_range_for.m" ]]; then
        AST_OUT=$(clang-23 -Xclang -load -Xclang "$PLUGIN_PATH" -Xclang -add-plugin -Xclang veriobjc-check -I"$REPO_ROOT/rt/include" -Xclang -ast-dump -fsyntax-only "$pos_file")
        if echo "$AST_OUT" | grep -q "ObjCForCollectionStmt"; then
            echo "[FAIL] ObjCForCollectionStmt was not lowered in test_valid_range_for.m!"
            exit 1
        fi
        if ! echo "$AST_OUT" | grep -q "__veriobjc_it"; then
            echo "[FAIL] Expected lowered pointer iterator __veriobjc_it in AST of test_valid_range_for.m!"
            exit 1
        fi
    fi
    if [[ "$(basename "$pos_file")" == "test_valid_vregex.m" ]]; then
        if ! nm "$TMP_OBJ" | grep -q "__veriobjc_dfa_trans_"; then
            echo "[FAIL] Expected lowered .rodata DFA transition table __veriobjc_dfa_trans_ in test_valid_vregex.m!"
            nm "$TMP_OBJ"
            exit 1
        fi
    fi
    if [[ "$(basename "$pos_file")" == "test_valid_ternary_dot.m" ]]; then
        if UNK_OUT=$(clang-23 -std=gnu23 -fblocks -Xclang -load -Xclang "$PLUGIN_PATH" -Xclang -add-plugin -Xclang veriobjc-check -Xclang -plugin-arg-veriobjc-check -Xclang --unsupported-plugin-flag -I"$REPO_ROOT/rt/include" -I"$REPO_ROOT/vstd/include" -fsyntax-only "$pos_file" 2>&1); then
            echo "[FAIL] Expected VeriObjCPlugin to reject unknown plugin argument!"
            exit 1
        fi
        if ! echo "$UNK_OUT" | grep -q "VeriObjC Plugin: unknown argument"; then
            echo "[FAIL] Expected unknown plugin argument diagnostic!"
            echo "$UNK_OUT"
            exit 1
        fi
    fi
    if [[ "$(basename "$pos_file")" == "test_valid_vvector_header_and_caps.m" ]]; then
        if ! strings "$TMP_OBJ" | grep -Fxq "vvector<int, 4>"; then
            echo "[FAIL] String literal 'vvector<int, 4>' was corrupted or missing in test_valid_vvector_header_and_caps.m!"
            strings "$TMP_OBJ"
            exit 1
        fi
    fi
    if [[ "$(basename "$pos_file")" == "test_valid_effect_system.m" ]]; then
        EFF_OUT=$(clang-23 -std=gnu23 -fblocks -Xclang -load -Xclang "$PLUGIN_PATH" -Xclang -add-plugin -Xclang veriobjc-check -Xclang -plugin-arg-veriobjc-check -Xclang --effects-report -I"$REPO_ROOT/rt/include" -fsyntax-only "$pos_file" 2>&1)
        if ! echo "$EFF_OUT" | grep -q "Function: compute_checksum | Survivors: 0 (effect-free)"; then
            echo "[FAIL] Expected --effects-report to report 0 survivors for @pure compute_checksum!"
            echo "$EFF_OUT"
            exit 1
        fi
        if ! echo "$EFF_OUT" | grep -q "Function: cold_audit_entry | .*@io (cold_diag_log)"; then
            echo "[FAIL] Expected --effects-report to list surviving @io (cold_diag_log) in cold_audit_entry!"
            echo "$EFF_OUT"
            exit 1
        fi
        BR_OUT=$(clang-23 -std=gnu23 -fblocks -Xclang -load -Xclang "$PLUGIN_PATH" -Xclang -add-plugin -Xclang veriobjc-check -Xclang -plugin-arg-veriobjc-check -Xclang --branch-report -I"$REPO_ROOT/rt/include" -fsyntax-only "$pos_file" 2>&1)
        if ! echo "$BR_OUT" | grep -q "Function: fast_ring_publish | Proven: 1 | Hinted: 1 | Unproven: 1"; then
            echo "[FAIL] Expected --branch-report to classify Proven: 1 | Hinted: 1 | Unproven: 1 in fast_ring_publish!"
            echo "$BR_OUT"
            exit 1
        fi
    fi
    if [[ "$(basename "$pos_file")" == "test_valid_sealed_method_effects.m" ]]; then
        METH_EFF_OUT=$(clang-23 -std=gnu23 -fblocks -Xclang -load -Xclang "$PLUGIN_PATH" -Xclang -add-plugin -Xclang veriobjc-check -Xclang -plugin-arg-veriobjc-check -Xclang --effects-report -I"$REPO_ROOT/rt/include" -I"$REPO_ROOT/vstd/include" -fsyntax-only "$pos_file" 2>&1)
        for clean_entry in \
            "Function: step0_run_steady_poll_slice | Survivors: 0 (effect-free)" \
            "Function: -[Step0QuoteTimerPollable pollAtTick:budget:] | Survivors: 0 (effect-free)" \
            "Function: -[Step0PureAckPollable pollAtTick:budget:] | Survivors: 0 (effect-free)"; do
            if ! echo "$METH_EFF_OUT" | grep -qF "$clean_entry"; then
                echo "[FAIL] Expected --effects-report to contain '$clean_entry' in test_valid_sealed_method_effects.m!"
                echo "$METH_EFF_OUT"
                exit 1
            fi
        done
        if ! echo "$METH_EFF_OUT" | grep -qF "Function: -[Step0QuoteTimerPollable configureCold:] | " || \
           ! echo "$METH_EFF_OUT" | grep -qF "@io (step0_cold_log_seed)"; then
            echo "[FAIL] Expected --effects-report to report surviving @io in -[Step0QuoteTimerPollable configureCold:]!"
            echo "$METH_EFF_OUT"
            exit 1
        fi
    fi
    if [[ "$(basename "$pos_file")" == "test_valid_ffi_export.m" ]]; then
        HDR_OUT=$(clang-23 -std=gnu23 -fblocks -Xclang -load -Xclang "$PLUGIN_PATH" -Xclang -add-plugin -Xclang veriobjc-check -Xclang -plugin-arg-veriobjc-check -Xclang --export-header-stdout -I"$REPO_ROOT/rt/include" -fsyntax-only "$pos_file" 2>&1)
        if ! echo "$HDR_OUT" | grep -q "@pre(hdr.msg_len <= 1400)"; then
            echo "[FAIL] Expected --export-header-stdout to emit @pre contract comment!"
            echo "$HDR_OUT"
            exit 1
        fi
        if ! echo "$HDR_OUT" | grep -q "export_ingest_wire_order"; then
            echo "[FAIL] Expected --export-header-stdout to emit C prototype for export_ingest_wire_order!"
            echo "$HDR_OUT"
            exit 1
        fi
        SMT_OUT=$(clang-23 -std=gnu23 -fblocks -Xclang -load -Xclang "$PLUGIN_PATH" -Xclang -add-plugin -Xclang veriobjc-check -Xclang -plugin-arg-veriobjc-check -Xclang --smt-report -I"$REPO_ROOT/rt/include" -fsyntax-only "$pos_file" 2>&1)
        if ! echo "$SMT_OUT" | grep -q "\[VeriObjC --smt-report\] Function: export_ingest_wire_order | Pre: (assert (hdr.msg_len <= 1400)) | Post: (assert (not (return.generation != 0))) | Solver: Z3 version .* | Status: SAT_COUNTEREXAMPLE"; then
            echo "[FAIL] Expected --smt-report to invoke real Z3 and report Status: SAT_COUNTEREXAMPLE on unconstrained session_h.generation in export_ingest_wire_order!"
            echo "$SMT_OUT"
            exit 1
        fi
    fi
    if [[ "$(basename "$pos_file")" == "test_valid_smt_z3_proof.m" ]]; then
        Z3_PROVE_OUT=$(clang-23 -std=gnu23 -fblocks \
                                -Xclang -load -Xclang "$PLUGIN_PATH" \
                                -Xclang -add-plugin -Xclang veriobjc-check \
                                -Xclang -plugin-arg-veriobjc-check -Xclang --smt-verify \
                                -Xclang -plugin-arg-veriobjc-check -Xclang --smt-report \
                                -I"$REPO_ROOT/rt/include" -I"$REPO_ROOT/vstd/include" \
                                -fsyntax-only "$pos_file" 2>&1)
        for fn_name in "scale_order_lot_fee" "clamp_fee_bps" "align_dma_len_64"; do
            if ! echo "$Z3_PROVE_OUT" | grep -q "Function: $fn_name | .*Solver: Z3 version .* | Status: UNSAT_PROVEN"; then
                echo "[FAIL] Expected Z3 --smt-verify/--smt-report to prove $fn_name UNSAT_PROVEN!"
                echo "$Z3_PROVE_OUT"
                exit 1
            fi
        done

        # Missing / invalid --z3-path must fail closed with Z3_SOLVER_UNAVAILABLE
        if BAD_Z3_OUT=$(clang-23 -std=gnu23 -fblocks \
                                 -Xclang -load -Xclang "$PLUGIN_PATH" \
                                 -Xclang -add-plugin -Xclang veriobjc-check \
                                 -Xclang -plugin-arg-veriobjc-check -Xclang --smt-verify \
                                 -Xclang -plugin-arg-veriobjc-check -Xclang --z3-path=/nonexistent/veriobjc/z3 \
                                 -I"$REPO_ROOT/rt/include" -I"$REPO_ROOT/vstd/include" \
                                 -fsyntax-only "$pos_file" 2>&1); then
            echo "[FAIL] Expected bad --z3-path to fail closed!"
            exit 1
        fi
        if ! echo "$BAD_Z3_OUT" | grep -q "Z3_SOLVER_UNAVAILABLE" || ! echo "$BAD_Z3_OUT" | grep -q "/nonexistent/veriobjc/z3"; then
            echo "[FAIL] Expected Z3_SOLVER_UNAVAILABLE diagnostic naming bad --z3-path!"
            echo "$BAD_Z3_OUT"
            exit 1
        fi

        # Exceeded timeout (--smt-timeout-ms=5 on non-wrapping 62-bit prime QF_BV obligation) must fail closed with Z3_UNKNOWN_TIMEOUT
        TMP_TIMEOUT_M=$(mktemp /tmp/veriobjc_z3_timeout_XXXXXX.m)
        cat > "$TMP_TIMEOUT_M" << 'EOF'
#include "veriobjc_runtime.h"
#include "vstd/contracts.h"
veriObjC(export, pure,
         pre("a > 1 && a <= 4294967295 && b > 1 && b <= 4294967295"),
         post("result != 4611686018427387847"))
uint64_t hard_factor_gate(uint64_t a, uint64_t b) {
    return a * b;
}
EOF
        if TIMEOUT_OUT=$(clang-23 -std=gnu23 -fblocks \
                                  -Xclang -load -Xclang "$PLUGIN_PATH" \
                                  -Xclang -add-plugin -Xclang veriobjc-check \
                                  -Xclang -plugin-arg-veriobjc-check -Xclang --smt-verify \
                                  -Xclang -plugin-arg-veriobjc-check -Xclang --smt-timeout-ms=5 \
                                  -I"$REPO_ROOT/rt/include" -I"$REPO_ROOT/vstd/include" \
                                  -fsyntax-only "$TMP_TIMEOUT_M" 2>&1); then
            rm -f "$TMP_TIMEOUT_M"
            echo "[FAIL] Expected --smt-timeout-ms=15 on hard_factor_gate to fail closed!"
            exit 1
        fi
        rm -f "$TMP_TIMEOUT_M"
        if ! echo "$TIMEOUT_OUT" | grep -q "Z3_UNKNOWN_TIMEOUT"; then
            echo "[FAIL] Expected Z3_UNKNOWN_TIMEOUT diagnostic when solver timeout is exceeded!"
            echo "$TIMEOUT_OUT"
            exit 1
        fi
    fi
    if [[ "$(basename "$pos_file")" == "test_valid_mono_dedup.m" ]]; then
        MONO_COUNT=$(nm "$TMP_OBJ" | grep -c "__veriobjc_mono_block_" || true)
        if [[ "$MONO_COUNT" -ne 1 ]]; then
            echo "[FAIL] Expected identical blocks in test_valid_mono_dedup.m to deduplicate to 1 symbol, got $MONO_COUNT!"
            nm "$TMP_OBJ"
            exit 1
        fi
        MONO_OUT=$(clang-23 -std=gnu23 -fblocks -Xclang -load -Xclang "$PLUGIN_PATH" -Xclang -add-plugin -Xclang veriobjc-check -Xclang -plugin-arg-veriobjc-check -Xclang --mono-report -I"$REPO_ROOT/rt/include" -fsyntax-only "$pos_file" 2>&1)
        if ! echo "$MONO_OUT" | grep -q "ClampGeneric<int32_t> | Instantiations: 1 (Deduplicated: 1)"; then
            echo "[FAIL] Expected --mono-report to show deduplicated ClampGeneric<int32_t>!"
            echo "$MONO_OUT"
            exit 1
        fi
    fi
    if [[ "$(basename "$pos_file")" == "test_valid_probe_shapes_7f6.m" ]]; then
        OPAQUE_OUT=$(clang-23 -std=gnu23 -fblocks -Xclang -load -Xclang "$PLUGIN_PATH" -Xclang -add-plugin -Xclang veriobjc-check -Xclang -plugin-arg-veriobjc-check -Xclang --opaque-report -I"$REPO_ROOT/rt/include" -I"$REPO_ROOT/vstd/include" -I"$REPO_ROOT/sys0/include" -fsyntax-only "$pos_file" 2>&1)
        for clean_fn in \
            "Function: valid_vresult_cfg_guard_clauses | Opaque: 0 (fully-analyzed)" \
            "Function: -[ValidProbeGainStage apply:] | Opaque: 0 (fully-analyzed)" \
            "Function: -[ValidProbeComposite runSteady:] | Opaque: 0 (fully-analyzed)" \
            "Function: valid_recursive_helpers_both_orders | Opaque: 0 (fully-analyzed)"; do
            if ! echo "$OPAQUE_OUT" | grep -qF "$clean_fn"; then
                echo "[FAIL] Expected --opaque-report to contain '$clean_fn' in test_valid_probe_shapes_7f6.m!"
                echo "$OPAQUE_OUT"
                exit 1
            fi
        done
        if ! echo "$OPAQUE_OUT" | grep -qF "Function: cold_opaque_audit_probe | " || \
           ! echo "$OPAQUE_OUT" | grep -qF "@bodyless-extern (cold_external_audit_sink)" || \
           ! echo "$OPAQUE_OUT" | grep -qF "@unqualified-indirect-call (hook)"; then
            echo "[FAIL] Expected --opaque-report to list @bodyless-extern and @unqualified-indirect-call in cold_opaque_audit_probe!"
            echo "$OPAQUE_OUT"
            exit 1
        fi
    fi
    echo "[PASS] Positive Test $(basename "$pos_file") succeeded (0 dynamic dispatch calls)."
done

# 2. Negative Tests (Must fail with specific diagnostic)
for test_file in "$REPO_ROOT"/tests/plugin/negative/*.m; do
    base_name=$(basename "$test_file")
    echo "[RUN] Negative Test: $base_name"

    EXPECTED_MSG=""
    if [[ "$base_name" == test_banned_id* ]]; then
        EXPECTED_MSG="VeriObjC Violation: Banned use of generic 'id' type"
    elif [[ "$base_name" == test_banned_nsobject* ]]; then
        EXPECTED_MSG="VeriObjC Violation: Banned inheritance from 'NSObject'"
    elif [[ "$base_name" == test_banned_reflection* ]]; then
        EXPECTED_MSG="Banned use of dynamic runtime reflection"
    elif [[ "$base_name" == test_banned_untyped_msg* ]]; then
        EXPECTED_MSG="VeriObjC Violation: Dynamic message dispatch requires an explicitly typed receiver"
    elif [[ "$base_name" == test_banned_unresolved_msg* ]]; then
        EXPECTED_MSG="VeriObjC Violation: Unresolved selector"
    elif [[ "$base_name" == test_banned_unsealed_inheritance* ]]; then
        EXPECTED_MSG="VeriObjC Violation: Polymorphic class"
    elif [[ "$base_name" == test_banned_final_inheritance* ]]; then
        EXPECTED_MSG="VeriObjC Violation: Cannot inherit from final class"
    elif [[ "$base_name" == test_banned_unsealed_protocol* ]]; then
        EXPECTED_MSG="VeriObjC Violation: Protocol"
    elif [[ "$base_name" == test_banned_use_after_move* ]] || [[ "$base_name" == test_banned_double_free* ]]; then
        EXPECTED_MSG="VeriObjC Violation: Use of consumed linear variable"
    elif [[ "$base_name" == test_banned_escape_via_indirect_call* ]]; then
        EXPECTED_MSG="cannot be passed to indirect function-pointer call"
    elif [[ "$base_name" == test_banned_escaping_stack_ref* ]] || [[ "$base_name" == test_banned_escape_* ]]; then
        EXPECTED_MSG="VeriObjC Violation: Escaping data-stack reference"
    elif [[ "$base_name" == test_banned_zero_dsp_helper_mul* ]]; then
        EXPECTED_MSG="0 DSPs"
    elif [[ "$base_name" == test_banned_nonflat_channel* ]]; then
        EXPECTED_MSG="VeriObjC Violation: Non-flat channel payload type"
    elif [[ "$base_name" == test_banned_unbounded_for_in* ]]; then
        EXPECTED_MSG="VeriObjC Violation: Range-based for loop requires a container with a statically bounded array field"
    elif [[ "$base_name" == test_banned_uncaught_err_from* ]]; then
        EXPECTED_MSG="VeriObjC Violation: Uncaught multi-frame error return"
    elif [[ "$base_name" == test_banned_escaping_block* ]]; then
        EXPECTED_MSG="Escaping function block is banned"
    elif [[ "$base_name" == test_banned_unconstrained_generic* ]]; then
        EXPECTED_MSG="Generic type parameter"
    elif [[ "$base_name" == test_banned_vconstexpr_fuel* ]] || [[ "$base_name" == test_banned_vconstexpr_forward_proto_fuel* ]]; then
        EXPECTED_MSG="vconstexpr evaluation"
    elif [[ "$base_name" == test_banned_vconstexpr_missing_body* ]]; then
        EXPECTED_MSG="whole-TU vconstexpr evaluation requires a statically visible function definition"
    elif [[ "$base_name" == test_banned_fn_effect_unqualified_indirect_call* ]]; then
        EXPECTED_MSG="VeriObjC Violation: Unqualified indirect call via"
    elif [[ "$base_name" == test_banned_fn_effect_* ]]; then
        EXPECTED_MSG="VeriObjC Violation: Incompatible function-effect conversion"
    elif [[ "$base_name" == test_banned_backref_regex* ]]; then
        EXPECTED_MSG="Banned backreference or lookaround in vregex pattern"
    elif [[ "$base_name" == test_banned_auto_param* ]] || [[ "$base_name" == test_banned_auto_export* ]]; then
        EXPECTED_MSG="Banned inference in signature position"
    elif [[ "$base_name" == test_banned_stream_width_mismatch* ]]; then
        EXPECTED_MSG="Stream width mismatch"
    elif [[ "$base_name" == test_banned_context_overflow* ]]; then
        EXPECTED_MSG="Context cap exceeded — compile error"
    elif [[ "$base_name" == test_banned_nil_msg* ]]; then
        EXPECTED_MSG="Banned nil messaging on unproven pointer"
    elif [[ "$base_name" == test_banned_swizzling* ]]; then
        EXPECTED_MSG="Banned runtime method surgery"
    elif [[ "$base_name" == test_banned_category* ]]; then
        EXPECTED_MSG="Banned categories"
    elif [[ "$base_name" == test_banned_kvc* ]]; then
        EXPECTED_MSG="Banned key-value coding/observation"
    elif [[ "$base_name" == test_banned_dynamic_prop* ]]; then
        EXPECTED_MSG="Banned dynamic property synthesis"
    elif [[ "$base_name" == test_banned_perform_selector* ]]; then
        EXPECTED_MSG="Banned deferred dynamic dispatch"
    elif [[ "$base_name" == test_banned_nsarray_generics* ]]; then
        EXPECTED_MSG="Banned erased generic hints"
    elif [[ "$base_name" == test_banned_runtime_spawn* ]]; then
        EXPECTED_MSG="Banned runtime scheduling on constrained paths"
    elif [[ "$base_name" == test_banned_try_catch* ]]; then
        EXPECTED_MSG="Banned exception unwinding"
    elif [[ "$base_name" == test_banned_heap_nolatency* ]]; then
        EXPECTED_MSG="@alloc not permitted in @nolatency context"
    elif [[ "$base_name" == test_cold_ffi_call* ]]; then
        EXPECTED_MSG="defaults to @cold"
    elif [[ "$base_name" == test_ffi_stack_ref_export* ]]; then
        EXPECTED_MSG="Banned cross-boundary ownership"
    elif [[ "$base_name" == test_banned_alloc_mixing* ]]; then
        EXPECTED_MSG="Banned allocator mixing"
    elif [[ "$base_name" == test_banned_specialization* ]]; then
        EXPECTED_MSG="Banned specialization/probing"
    elif [[ "$base_name" == test_banned_computation_macro* ]]; then
        EXPECTED_MSG="Banned computation macro"
    elif [[ "$base_name" == test_regex_state_explosion* ]]; then
        EXPECTED_MSG="Byte budget exceeded"
    elif [[ "$base_name" == test_banned_blocking_io* ]]; then
        EXPECTED_MSG="Banned blocking I/O in @nolatency context"
    elif [[ "$base_name" == test_banned_effectful_call_in_pure* ]]; then
        EXPECTED_MSG="is not permitted in a @pure context"
    elif [[ "$base_name" == test_banned_shared_nolatency* ]]; then
        EXPECTED_MSG="@shared retain permitted only in @cold"
    elif [[ "$base_name" == test_banned_ffi_nonflat_export* ]]; then
        EXPECTED_MSG="Banned cross-boundary ownership"
    elif [[ "$base_name" == test_banned_nonexhaustive_match* ]]; then
        EXPECTED_MSG="Non-exhaustive vmatch on vvariant"
    elif [[ "$base_name" == test_banned_mono_budget* ]]; then
        EXPECTED_MSG="Monomorphization budget exceeded"
    elif [[ "$base_name" == test_banned_dag_cycle* ]]; then
        EXPECTED_MSG="Cycle detected in static task DAG"
    elif [[ "$base_name" == test_banned_temp_copy_inplace* ]]; then
        EXPECTED_MSG="Intermediate copy of built-in-place type"
    elif [[ "$base_name" == test_banned_view_escapes_root* ]]; then
        EXPECTED_MSG="Escaping data-stack reference"
    elif [[ "$base_name" == test_banned_unchecked_vresult* ]] || [[ "$base_name" == test_banned_vresult_nonaborting_guard* ]]; then
        EXPECTED_MSG="Unchecked vresult access"
    elif [[ "$base_name" == test_banned_two_stack_arrays* ]]; then
        EXPECTED_MSG="Second live vstack_array"
    elif [[ "$base_name" == test_banned_vvector_macro_overflow8* ]]; then
        EXPECTED_MSG="vvector push exceeds static capacity 8 on 'vec8'"
    elif [[ "$base_name" == test_banned_vvector_overflow* ]]; then
        EXPECTED_MSG="vvector push exceeds static capacity"
    elif [[ "$base_name" == test_banned_vvector_unsealed_arg* ]]; then
        EXPECTED_MSG="Invalid vgeneric type argument"
    elif [[ "$base_name" == test_banned_nonflat_interface_by_value* ]]; then
        EXPECTED_MSG="cannot be allocated or returned by value: only @flat @final @sealed interfaces support value semantics (VG-006)"
    elif [[ "$base_name" == test_banned_vhash_load_ceiling* ]]; then
        EXPECTED_MSG="vhash_flat load-factor ceiling exceeded"
    elif [[ "$base_name" == test_banned_vvariant_added_case* ]]; then
        EXPECTED_MSG="Non-exhaustive vmatch on vvariant"
    elif [[ "$base_name" == test_banned_spsc_two_producers* ]]; then
        EXPECTED_MSG="SPSC invariant violated on channel"
    elif [[ "$base_name" == test_banned_unacquired_vatomic* ]]; then
        EXPECTED_MSG="Direct vatomic payload access without linear acquire guard"
    elif [[ "$base_name" == test_banned_kv_arena_overflow* ]]; then
        EXPECTED_MSG="Context cap exceeded — compile error"
    elif [[ "$base_name" == test_banned_dma_ring_overflow* ]]; then
        EXPECTED_MSG="DMA ring capacity exceeded"
    elif [[ "$base_name" == test_banned_vasync_poll_ring* ]]; then
        EXPECTED_MSG="Banned polling ring in vasync pipeline"
    elif [[ "$base_name" == test_banned_raw_simd_intrinsic* ]]; then
        EXPECTED_MSG="Raw SIMD intrinsic in @nolatency code is banned"
    elif [[ "$base_name" == test_banned_smt_z3_counterexample* ]]; then
        EXPECTED_MSG="Z3_SAT_COUNTEREXAMPLE"
    elif [[ "$base_name" == test_banned_unknown_veriobjc_annotate* ]]; then
        EXPECTED_MSG="VeriObjC Violation: Unknown VeriObjC annotation"
    elif [[ "$base_name" == test_banned_noncanonical_annotation_spelling* ]]; then
        EXPECTED_MSG="VeriObjC Violation: Non-canonical VeriObjC annotation spelling"
    elif [[ "$base_name" == test_banned_user_runloop_def_macro* ]] || [[ "$base_name" == test_banned_spoofed_kit_def_macro* ]]; then
        EXPECTED_MSG="VeriObjC Violation: Non-canonical VeriObjC annotation spelling"
    elif [[ "$base_name" == test_banned_host_io_in_default_fn* ]]; then
        EXPECTED_MSG="@cold function 'veriobjc_host_load_file_staged' cannot be called from non-@cold function"
    elif [[ "$base_name" == test_banned_escape_via_pointee_field* ]]; then
        EXPECTED_MSG="Escaping data-stack reference 'stack_wire_bytes'"
    elif [[ "$base_name" == test_banned_escape_via_helper_global* ]]; then
        EXPECTED_MSG="Escaping data-stack reference"
    elif [[ "$base_name" == test_banned_forward_proto_escape_helper* ]]; then
        EXPECTED_MSG="Escaping data-stack reference 'inner_ptr'"
    elif [[ "$base_name" == test_banned_use_after_move_field_alias* ]]; then
        EXPECTED_MSG="Use of consumed linear variable"
    elif [[ "$base_name" == test_banned_hw_kernel_fnptr_call* ]]; then
        EXPECTED_MSG="closed-world 0-DSP verification requires statically visible callee bodies"
    elif [[ "$base_name" == test_banned_hw_kernel_extern_call* ]]; then
        EXPECTED_MSG="closed-world 0-DSP verification requires statically visible callee bodies"
    elif [[ "$base_name" == test_banned_raw_cast_to_sealed* ]] || [[ "$base_name" == test_banned_sealed_alloc_bad_size_or_tag* ]]; then
        EXPECTED_MSG="Banned raw or unchecked pointer cast to @sealed/@final class"
    elif [[ "$base_name" == test_banned_isystem_c99_in_nolatency* ]]; then
        EXPECTED_MSG="defaults to @cold and cannot be called from a @nolatency context"
    elif [[ "$base_name" == test_banned_clock_domain_mix* ]]; then
        EXPECTED_MSG="incompatible"
    elif [[ "$base_name" == test_banned_capability_direct_access* ]]; then
        EXPECTED_MSG="Direct vatomic payload access without linear acquire guard"
    elif [[ "$base_name" == test_banned_capability_forged_init* ]]; then
        EXPECTED_MSG="@cold function 'sys0_boot_reserve_arena' cannot be called from non-@cold function"
    elif [[ "$base_name" == test_banned_timer_blocking_in_nolatency* ]]; then
        EXPECTED_MSG="Banned blocking I/O in @nolatency context"
    elif [[ "$base_name" == test_banned_runloop_blocking_in_step* ]]; then
        EXPECTED_MSG="Banned blocking I/O in @nolatency context"
    elif [[ "$base_name" == test_banned_runloop_alloc_in_step* ]]; then
        EXPECTED_MSG="@alloc not permitted in @nolatency context"
    elif [[ "$base_name" == test_banned_journal_host_load_in_nolatency* ]]; then
        EXPECTED_MSG="@cold function 'veriobjc_host_load_file_staged' cannot be called from non-@cold function"
    elif [[ "$base_name" == test_banned_blocklist_capacity_overflow* ]]; then
        EXPECTED_MSG="vblocklist push exceeds static capacity"
    elif [[ "$base_name" == test_banned_blocklist_ptr_across_rewind* ]]; then
        EXPECTED_MSG="Dangling vblocklist pointer used after vblocklist_rewind"
    elif [[ "$base_name" == test_banned_blocklist_rewind_past_newer_mark* ]]; then
        EXPECTED_MSG="vblocklist rewind violates LIFO mark order"
    elif [[ "$base_name" == test_banned_unpadded_partitioned_struct* ]]; then
        EXPECTED_MSG="Cross-thread @partitioned struct"
    elif [[ "$base_name" == test_banned_checkpoint_replay_in_nolatency* ]]; then
        EXPECTED_MSG="@cold function 'rt_journal_replay_from_checkpoint_vobj' cannot be called from non-@cold function"
    elif [[ "$base_name" == test_banned_batch_wait_in_steady* ]]; then
        EXPECTED_MSG="@cold function 'vbatch_cold_drain_batch_raw_' cannot be called from non-@cold function"
    elif [[ "$base_name" == test_banned_batch_submit_blocking* ]]; then
        EXPECTED_MSG="Banned blocking I/O in @nolatency context"
    elif [[ "$base_name" == test_banned_partition_dynamic_spawn* ]]; then
        EXPECTED_MSG="Banned runtime scheduling on constrained paths"
    elif [[ "$base_name" == test_banned_pipeline_cold_drain_in_steady* ]]; then
        EXPECTED_MSG="@cold function 'pipeline_cold_audit_drain' cannot be called from non-@cold function"
    elif [[ "$base_name" == test_banned_forward_proto_cold_in_nolatency* ]]; then
        EXPECTED_MSG="@cold function 'sneaky_forward_cold_drain' cannot be called from non-@cold function"
    elif [[ "$base_name" == test_banned_redecl_guarantee_intersection* ]]; then
        EXPECTED_MSG="@cold function 'cold_helper' cannot be called from non-@cold function"
    elif [[ "$base_name" == test_banned_sealed_dispatch_effects* ]]; then
        EXPECTED_MSG="VeriObjC Violation: Sealed message send"
    elif [[ "$base_name" == test_banned_sealed_clock_blocking_now* ]]; then
        EXPECTED_MSG="VeriObjC Violation: Sealed message send"
    elif [[ "$base_name" == test_banned_sealed_runloop_blocking_poll* ]]; then
        EXPECTED_MSG="VeriObjC Violation: Sealed message send"
    elif [[ "$base_name" == test_banned_override_missing_effect_annotation* ]]; then
        EXPECTED_MSG="VeriObjC Violation: Method override contract mismatch"
    elif [[ "$base_name" == test_banned_cap_initlist_forgery* ]]; then
        EXPECTED_MSG="VeriObjC Violation: Forged opaque capability aggregate initializer"
    elif [[ "$base_name" == test_banned_steady_region_* ]]; then
        EXPECTED_MSG="VeriObjC Violation: Steady-region phase barrier violated"
    elif [[ "$base_name" == test_banned_out_of_header_sealed_subclass* ]]; then
        EXPECTED_MSG="VeriObjC Violation: Out-of-file @sealed subclass"
    elif [[ "$base_name" == test_banned_effectful_call_in_pure* ]]; then
        EXPECTED_MSG="VeriObjC Violation: Effectful call"
    elif [[ "$base_name" == test_banned_invalid_class_extension* ]] || [[ "$base_name" == test_banned_private_extension_external_call* ]]; then
        EXPECTED_MSG="VeriObjC Violation: Invalid anonymous class extension"
    elif [[ "$base_name" == test_banned_abstract_sealed_violations* ]] || [[ "$base_name" == test_banned_abstract_interaction_meta017_mem031* ]]; then
        EXPECTED_MSG="VeriObjC Violation: Abstract @sealed contract violated"
    elif [[ "$base_name" == test_banned_collaborator_unwired_init_paths* ]] || [[ "$base_name" == test_banned_unwired_alloc_steady_send* ]]; then
        EXPECTED_MSG="VeriObjC Violation: Collaborator wiring invariant violated"
    else
        echo "[FAIL] Unmapped negative test $base_name in run_plugin_tests.sh!"
        exit 1
    fi

    EXTRA_PLUGIN_ARGS=()
    if [[ "$base_name" == test_banned_smt_z3_counterexample* ]]; then
        EXTRA_PLUGIN_ARGS=(-Xclang -plugin-arg-veriobjc-check -Xclang --smt-verify)
    elif [[ "$base_name" == test_banned_collaborator_unwired_init_paths* ]]; then
        EXTRA_PLUGIN_ARGS=(-Xclang -plugin-arg-veriobjc-check -Xclang --opaque-report)
    fi

    if COMP_OK_OUT=$(clang-23 -std=gnu23 -fblocks -fobjc-exceptions \
                              -Xclang -load -Xclang "$PLUGIN_PATH" \
                              -Xclang -add-plugin -Xclang veriobjc-check \
                              "${EXTRA_PLUGIN_ARGS[@]}" \
                              -I"$REPO_ROOT/rt/include" \
                              -I"$REPO_ROOT/vstd/include" \
                              -I"$REPO_ROOT/sys0/include" \
                              -I"$REPO_ROOT/hw/include" \
                              -I"$REPO_ROOT/host/include" \
                              -isystem "$REPO_ROOT/tests/plugin/isystem_ext" \
                              -c "$test_file" \
                              -o /dev/null 2>&1); then
        echo "[FAIL] Negative Test $base_name unexpectedly SUCCEEDED under veriobjc-check!"
        exit 1
    fi
    OUTPUT="$COMP_OK_OUT"

    if echo "$OUTPUT" | grep -q "$EXPECTED_MSG"; then
        if [[ "$base_name" == test_banned_smt_z3_counterexample* ]]; then
            for req_tok in "unchecked_add_margin_i32" "10:32" "@post(result > price)" "price =" "margin =" "result ="; do
                if ! echo "$OUTPUT" | grep -qF "$req_tok"; then
                    echo "[FAIL] Missing Goose-style witness/location token '$req_tok' in $base_name!"
                    echo "$OUTPUT"
                    exit 1
                fi
            done
        fi
        if [[ "$base_name" == test_banned_unknown_veriobjc_annotate* ]]; then
            for req_tok in "veriObjC(cold)" "legacy_init_loader" "objc_purr" "veriObjC(pure)"; do
                if ! echo "$OUTPUT" | grep -qF "$req_tok"; then
                    echo "[FAIL] Missing canonical suggestion/identifier token '$req_tok' in $base_name!"
                    echo "$OUTPUT"
                    exit 1
                fi
            done
        fi
        if [[ "$base_name" == test_banned_noncanonical_annotation_spelling* ]]; then
            for req_tok in "RawSealedClass" "veriObjC(sealed)" "raw_annotate_hot_fn" "veriObjC(nolatency)" "direct_private_plumbing_fn" "_VERIOBJC_ATTR_pure" "veriObjC(pure)" "local_alias_cold_fn" "veriObjC(cold)" "raw_type_attr_cb_t" "priv_type_attr_cb_t" "veriObjC(fn_effect("; do
                if ! echo "$OUTPUT" | grep -qF "$req_tok"; then
                    echo "[FAIL] Missing non-canonical spelling rejection token '$req_tok' in $base_name!"
                    echo "$OUTPUT"
                    exit 1
                fi
            done
        fi
        if [[ "$base_name" == test_banned_sealed_dispatch_effects* ]]; then
            for req_tok in "run_steady_base_poll" "BlockingSocketPollable" "read" "run_default_event_dispatch" "ColdDiagPollable" "cold_boot_audit_trace" "run_pure_metric_fold" "FenceMetricPollable" "fence_mmio_doorbell" "Banned blocking I/O in @nolatency context: 'usleep'"; do
                if ! echo "$OUTPUT" | grep -qF "$req_tok"; then
                    echo "[FAIL] Missing sealed-dispatch effect rejection token '$req_tok' in $base_name!"
                    echo "$OUTPUT"
                    exit 1
                fi
            done
        fi
        if [[ "$base_name" == test_banned_override_missing_effect_annotation* ]]; then
            for req_tok in "SilentUnannotatedOverride" "ImplOnlyUnannotatedOverride" "veriObjC(nolatency)" "WidenedEffectOverride" "veriObjC(effect_io)" "veriObjC(cold)" "UnannotatedProtocolNode" "PureMetricProtocol" "veriObjC(pure)"; do
                if ! echo "$OUTPUT" | grep -qF "$req_tok"; then
                    echo "[FAIL] Missing override-restatement rejection token '$req_tok' in $base_name!"
                    echo "$OUTPUT"
                    exit 1
                fi
            done
        fi
        if [[ "$base_name" == test_banned_host_io_in_default_fn* ]]; then
            for req_tok in "illegal_call_host_loader_in_default_fn" "illegal_call_host_loader_in_nolatency_fn" "Banned cross-boundary ownership"; do
                if ! echo "$OUTPUT" | grep -qF "$req_tok"; then
                    echo "[FAIL] Missing expected diagnostic token '$req_tok' in $base_name!"
                    echo "$OUTPUT"
                    exit 1
                fi
            done
        fi
        if [[ "$base_name" == test_banned_isystem_c99_in_nolatency* ]]; then
            for req_tok in "synth_c99_external_audit_crc" "Banned computation macro"; do
                if ! echo "$OUTPUT" | grep -qF "$req_tok"; then
                    echo "[FAIL] Missing expected diagnostic token '$req_tok' in $base_name!"
                    echo "$OUTPUT"
                    exit 1
                fi
            done
        fi
        if [[ "$base_name" == test_banned_escape_via_helper_global* ]]; then
            for req_tok in "illegal_escape_via_helper_global_chain" "g_escaped_cursor" "illegal_escape_via_helper_out_param" "outer_box" "caller_out"; do
                if ! echo "$OUTPUT" | grep -qF "$req_tok"; then
                    echo "[FAIL] Missing expected helper-sink escape token '$req_tok' in $base_name!"
                    echo "$OUTPUT"
                    exit 1
                fi
            done
        fi
        if [[ "$base_name" == test_banned_use_after_move_field_alias* ]]; then
            for req_tok in "qty_alias" "env" "buf_alias" "holder.buf"; do
                if ! echo "$OUTPUT" | grep -qF "$req_tok"; then
                    echo "[FAIL] Missing expected field-alias use-after-move token '$req_tok' in $base_name!"
                    echo "$OUTPUT"
                    exit 1
                fi
            done
        fi
        if [[ "$base_name" == test_banned_hw_kernel_fnptr_call* ]]; then
            for req_tok in "illegal_hw_kernel_direct_fnptr" "illegal_hw_kernel_transitive_fnptr" "helper_dispatch_indirect"; do
                if ! echo "$OUTPUT" | grep -qF "$req_tok"; then
                    echo "[FAIL] Missing expected 0-DSP fnptr rejection token '$req_tok' in $base_name!"
                    echo "$OUTPUT"
                    exit 1
                fi
            done
        fi
        if [[ "$base_name" == test_banned_hw_kernel_extern_call* ]]; then
            for req_tok in "illegal_hw_kernel_direct_extern" "illegal_hw_kernel_transitive_extern" "external_opaque_dsp_mac"; do
                if ! echo "$OUTPUT" | grep -qF "$req_tok"; then
                    echo "[FAIL] Missing expected 0-DSP extern rejection token '$req_tok' in $base_name!"
                    echo "$OUTPUT"
                    exit 1
                fi
            done
        fi
        if [[ "$base_name" == test_banned_raw_cast_to_sealed* ]]; then
            for req_tok in "ForgedSealedNode" "ForgedFinalLeaf" "veriobjc_alloc_sealed"; do
                if ! echo "$OUTPUT" | grep -qF "$req_tok"; then
                    echo "[FAIL] Missing expected raw-cast-to-sealed rejection token '$req_tok' in $base_name!"
                    echo "$OUTPUT"
                    exit 1
                fi
            done
        fi
        if [[ "$base_name" == test_banned_blocklist_ptr_across_rewind* ]]; then
            for req_tok in "illegal_use_elem_ptr_after_rewind" "held_ptr" "illegal_use_vspan_view_after_rewind" "held_span"; do
                if ! echo "$OUTPUT" | grep -qF "$req_tok"; then
                    echo "[FAIL] Missing expected blocklist pointer/view rewind invalidation token '$req_tok' in $base_name!"
                    echo "$OUTPUT"
                    exit 1
                fi
            done
        fi
        if [[ "$base_name" == test_banned_unpadded_partitioned_struct* ]]; then
            for req_tok in "BadAdjacentScalarPartitions" "worker0_count" "BadUnpaddedWorkerArray" "workers" "shares cache line"; do
                if ! echo "$OUTPUT" | grep -qF "$req_tok"; then
                    echo "[FAIL] Missing expected @partitioned false-sharing token '$req_tok' in $base_name!"
                    echo "$OUTPUT"
                    exit 1
                fi
            done
        fi
        if [[ "$base_name" == test_banned_sealed_clock_blocking_now* ]]; then
            for req_tok in "BlockingSleepClock" "usleep" "Banned blocking I/O in @nolatency context: 'usleep'"; do
                if ! echo "$OUTPUT" | grep -qF "$req_tok"; then
                    echo "[FAIL] Missing sealed-clock blocking rejection token '$req_tok' in $base_name!"
                    echo "$OUTPUT"
                    exit 1
                fi
            done
        fi
        if [[ "$base_name" == test_banned_sealed_runloop_blocking_poll* ]]; then
            for req_tok in "BadSealedRunloop2" "BlockingRlPollable" "usleep" "Banned blocking I/O in @nolatency context: 'usleep'"; do
                if ! echo "$OUTPUT" | grep -qF "$req_tok"; then
                    echo "[FAIL] Missing sealed-runloop blocking rejection token '$req_tok' in $base_name!"
                    echo "$OUTPUT"
                    exit 1
                fi
            done
        fi
        if [[ "$base_name" == test_banned_user_runloop_def_macro* ]]; then
            for req_tok in "user_custom_runloop_def" "UserCustomRunloop2" "veriObjC(sealed)" "veriObjC(final)" "veriObjC(cold)" "veriObjC(nolatency)"; do
                if ! echo "$OUTPUT" | grep -qF "$req_tok"; then
                    echo "[FAIL] Missing non-canonical user runloop macro rejection token '$req_tok' in $base_name!"
                    echo "$OUTPUT"
                    exit 1
                fi
            done
        fi
        if [[ "$base_name" == test_banned_cap_initlist_forgery* ]]; then
            for req_tok in "vcore_set" "varena_cap" "vmap_cap" "sys0_boot_"; do
                if ! echo "$OUTPUT" | grep -qF "$req_tok"; then
                    echo "[FAIL] Missing expected opaque-cap forgery diagnostic token '$req_tok' in $base_name!"
                    echo "$OUTPUT"
                    exit 1
                fi
            done
        fi
        if [[ "$base_name" == test_banned_steady_region_cold_def* ]]; then
            for req_tok in "reconfigureCold:" "steady_region_explicit_cold_def" "steady_region_transitive_cold_call" "steady_region_transitive_io_call" "steady_region_unannotated_extern_call" "steady_region_sealed_io_dispatch"; do
                if ! echo "$OUTPUT" | grep -qF "$req_tok"; then
                    echo "[FAIL] Missing expected steady-region callable violation token '$req_tok' in $base_name!"
                    echo "$OUTPUT"
                    exit 1
                fi
            done
        fi
        if [[ "$base_name" == test_banned_steady_region_indirect_blocking* ]]; then
            for req_tok in "steady_region_calls_kit_blocking_wait_ptr" "steady_region_calls_io_qualified_ptr" "steady_region_calls_unqualified_ptr"; do
                if ! echo "$OUTPUT" | grep -qF "$req_tok"; then
                    echo "[FAIL] Missing expected steady-region indirect-call violation token '$req_tok' in $base_name!"
                    echo "$OUTPUT"
                    exit 1
                fi
            done
        fi
        if [[ "$base_name" == test_banned_steady_region_static_leak* ]]; then
            for req_tok in "leak" "shallow_const_ptr" "mutable_ptr_to_const" "kWrappedMutPtr" "kVolatileMmioShadow" "kAtomicCounter" "kTlsConstSlot" "local_persist_seq" "g_outside_mutable_side_door"; do
                if ! echo "$OUTPUT" | grep -qF "$req_tok"; then
                    echo "[FAIL] Missing expected steady-region static/global leak token '$req_tok' in $base_name!"
                    echo "$OUTPUT"
                    exit 1
                fi
            done
        fi
        if [[ "$base_name" == test_banned_steady_region_malformed_bounds* ]]; then
            for req_tok in "steady_region_unclosed_helper.h" "unmatched 'veriObjC(steady_end)'" "nested 'veriObjC(steady_begin)'" "unclosed 'veriObjC(steady_begin)'"; do
                if ! echo "$OUTPUT" | grep -qF "$req_tok"; then
                    echo "[FAIL] Missing expected malformed steady-region boundary token '$req_tok' in $base_name!"
                    echo "$OUTPUT"
                    exit 1
                fi
            done
        fi
        if [[ "$base_name" == test_banned_escape_via_indirect_call* ]]; then
            for req_tok in "scoped_slot" "sink" "escape_stack_alloc_via_unqualified_fn_ptr" "local_wire" "ptr_cb" "view" "span_cb" "pkt" "obj_cb" "ptr_cb" "<fn-ptr>" "escape_via_conditional_fn_ptr_expr"; do
                if ! echo "$OUTPUT" | grep -qF "$req_tok"; then
                    echo "[FAIL] Missing expected indirect-call escape token '$req_tok' in $base_name!"
                    echo "$OUTPUT"
                    exit 1
                fi
            done
        fi
        if [[ "$base_name" == test_banned_escape_recursive_helpers* ]]; then
            for req_tok in "scoped_a" "g_rec_global_sink" "illegal_escape_order_b_primed_then_a" "scoped_cyc" "g_alt_global_sink" "illegal_escape_three_way_recursive_cycle" "scoped_out" "outer_slot" "illegal_escape_recursive_out_param" "scoped_ret" "outer_ret" "illegal_escape_recursive_return"; do
                if ! echo "$OUTPUT" | grep -qF "$req_tok"; then
                    echo "[FAIL] Missing expected recursive-helper escape token '$req_tok' in $base_name!"
                    echo "$OUTPUT"
                    exit 1
                fi
            done
        fi
        if [[ "$base_name" == test_banned_use_after_move_array_slot* ]]; then
            for req_tok in "illegal_read_array_slot_after_move_original" "illegal_read_initlist_array_slot_after_move" "illegal_read_original_after_move_array_slot" "illegal_read_array_slot_after_pool_free"; do
                if ! echo "$OUTPUT" | grep -qF "$req_tok"; then
                    echo "[FAIL] Missing expected array-slot use-after-move token '$req_tok' in $base_name!"
                    echo "$OUTPUT"
                    exit 1
                fi
            done
        fi
        if [[ "$base_name" == test_banned_sealed_alloc_bad_size_or_tag* ]]; then
            SEALED_BAD_CNT=$(echo "$OUTPUT" | grep -cF "Banned raw or unchecked pointer cast to @sealed/@final class 'ProbeAllocTarget'" || true)
            if [[ "$SEALED_BAD_CNT" -ne 5 ]]; then
                echo "[FAIL] Expected 5 VOBJC-DYN-018 diagnostics in $base_name, got $SEALED_BAD_CNT!"
                echo "$OUTPUT"
                exit 1
            fi
        fi
        if [[ "$base_name" == test_banned_vresult_nonaborting_guard* ]]; then
            for req_tok in "Unchecked vresult access on 'r'" "Unchecked vresult access on 'cur'" "Unchecked vresult access on 'first'"; do
                if ! echo "$OUTPUT" | grep -qF "$req_tok"; then
                    echo "[FAIL] Missing expected vresult CFG guard violation token '$req_tok' in $base_name!"
                    echo "$OUTPUT"
                    exit 1
                fi
            done
        fi
        if [[ "$base_name" == test_banned_escape_objc_ivar_and_method_sink* ]]; then
            for req_tok in "inner_self" "stashed_ptr" "illegalDirectSelfIvarEscape:" "inner_obj" "illegal_direct_obj_ivar_escape" "inner_msg" "illegal_method_ivar_summary_escape" "inner_poly" "illegal_sealed_poly_method_escape" "inner_echo" "g_objc_method_global_sink" "illegal_method_return_and_global_escape" "illegal_factory_escape_past_active_scoped_mark" "g_leaked_param_arena_holder" "illegal_param_arena_alloc_to_global"; do
                if ! echo "$OUTPUT" | grep -qF "$req_tok"; then
                    echo "[FAIL] Missing expected ObjC ivar/method/arena escape token '$req_tok' in $base_name!"
                    echo "$OUTPUT"
                    exit 1
                fi
            done
        fi
        if [[ "$base_name" == test_banned_spoofed_kit_def_macro* ]]; then
            for req_tok in "vblocklist_def" "SpoofedBlocklist" "vrunloop_sealed_def" "SpoofedRunloop"; do
                if ! echo "$OUTPUT" | grep -qF "$req_tok"; then
                    echo "[FAIL] Missing expected spoofed kit-macro rejection token '$req_tok' in $base_name!"
                    echo "$OUTPUT"
                    exit 1
                fi
            done
        fi
        if [[ "$base_name" == test_banned_out_of_header_sealed_subclass* ]]; then
            for req_tok in "RogueCrossHeaderLeaf" "ClosedHeaderRoot" "sealed_family_rogue_sub_7f6b.h" "sealed_family_root_7f6b.h" "RogueTuLocalLeaf" "test_banned_out_of_header_sealed_subclass.m" "RogueChainedLeaf" "ChainedHeaderRoot" "MethodBearingMarkerSub" "MarkerRoot7f6b"; do
                if ! echo "$OUTPUT" | grep -qF "$req_tok"; then
                    echo "[FAIL] Missing expected VOBJC-META-017 token '$req_tok' in $base_name!"
                    echo "$OUTPUT"
                    exit 1
                fi
            done
            SEALED_OOF_CNT=$(echo "$OUTPUT" | grep -cF "VeriObjC Violation: Out-of-file @sealed subclass" || true)
            if [[ "$SEALED_OOF_CNT" -ne 4 ]]; then
                echo "[FAIL] Expected 4 VOBJC-META-017 diagnostics in $base_name, got $SEALED_OOF_CNT!"
                echo "$OUTPUT"
                exit 1
            fi
        fi
        if [[ "$base_name" == test_banned_invalid_class_extension* ]]; then
            for req_tok in "HeaderSplitExtCls" "OrphanNoImplExtCls" "IvarAndProtoExtCls" "UnimplMethodExtCls" "missingBodyHelper:" "ShadowSubExtCls" "evalStep:" "ownPublicStep:"; do
                if ! echo "$OUTPUT" | grep -qF "$req_tok"; then
                    echo "[FAIL] Missing expected VOBJC-DYN-020 token '$req_tok' in $base_name!"
                    echo "$OUTPUT"
                    exit 1
                fi
            done
        fi
        if [[ "$base_name" == test_banned_private_extension_external_call* ]]; then
            for req_tok in "secretAdjust:" "PrivEncapBox" "VOBJC-DYN-020" "secretColdReset:" "VOBJC-MEM-031" "inner_slot" "VOBJC-MEM-001"; do
                if ! echo "$OUTPUT" | grep -qF "$req_tok"; then
                    echo "[FAIL] Missing expected private-extension enforcement token '$req_tok' in $base_name!"
                    echo "$OUTPUT"
                    exit 1
                fi
            done
        fi
        if [[ "$base_name" == test_banned_abstract_sealed_violations* ]]; then
            for req_tok in "MissingOverrideLeaf" "MissingImplBodyLeaf" "AbsBaseWithIllegalBody" "FinalWithAbstractCls" "UnsealedWithAbstractCls" "privAbstractHelper" "illegal_abstract_c_function" "AbsStageRoot" "AbsIntermediateStage"; do
                if ! echo "$OUTPUT" | grep -qF "$req_tok"; then
                    echo "[FAIL] Missing expected VOBJC-DYN-021 token '$req_tok' in $base_name!"
                    echo "$OUTPUT"
                    exit 1
                fi
            done
        fi
        if [[ "$base_name" == test_banned_abstract_interaction_meta017_mem031* ]]; then
            for req_tok in "VOBJC-META-017" "RogueOutOfHeaderAbstractSub" "VOBJC-DYN-021" "InteractionAbstractRoot" "VOBJC-MEM-031" "InteractionBlockingLeaf"; do
                if ! echo "$OUTPUT" | grep -qF "$req_tok"; then
                    echo "[FAIL] Missing expected composed abstract interaction token '$req_tok' in $base_name!"
                    echo "$OUTPUT"
                    exit 1
                fi
            done
        fi
        if [[ "$base_name" == test_banned_collaborator_unwired_init_paths* ]]; then
            for req_tok in "PartialBranchBoolOwner" "NullOnVResultOkOwner" "EarlyReturnVoidOwner" "MissingSecondPtrInitOwner" "ZeroInitCollabOwner" "PostInitNullClobberOwner" "OpaqueIndirectInitOwner" "@opaque-ivar-addr (&self->book)"; do
                if ! echo "$OUTPUT" | grep -qF "$req_tok"; then
                    echo "[FAIL] Missing expected VOBJC-MEM-036 / --opaque-report token '$req_tok' in $base_name!"
                    echo "$OUTPUT"
                    exit 1
                fi
            done
        fi
        if [[ "$base_name" == test_banned_unwired_alloc_steady_send* ]]; then
            for req_tok in "raw_owner" "unchecked_owner" "fallthrough_owner" "null_arg_owner" "leaked_unwired"; do
                if ! echo "$OUTPUT" | grep -qF "$req_tok"; then
                    echo "[FAIL] Missing expected VOBJC-MEM-036 unwired-allocation token '$req_tok' in $base_name!"
                    echo "$OUTPUT"
                    exit 1
                fi
            done
        fi
        echo "[PASS] Successfully caught violation in $base_name"
    else
        echo "[FAIL] Negative Test did NOT produce expected error diagnostic in $base_name!"
        echo "Expected: $EXPECTED_MSG"
        echo "Compiler output:"
        echo "$OUTPUT"
        exit 1
    fi
done

# 3. Task 7c.2 (§2.1) Guardrail: Typo'd region token fails hard even under `-w`
TMP_TYPO_M=$(mktemp /tmp/veriobjc_steady_typo_XXXXXX.m)
cat > "$TMP_TYPO_M" << 'EOF'
#include "veriobjc_runtime.h"
veriObjC(steady_begn);
static int f(int x) { return x; }
veriObjC(steady_end);
EOF
if clang-23 -std=gnu23 -w -I"$REPO_ROOT/rt/include" -fsyntax-only "$TMP_TYPO_M" >/dev/null 2>&1; then
    rm -f "$TMP_TYPO_M"
    echo "[FAIL] Typo'd veriObjC(steady_begn) unexpectedly compiled under stock clang-23 -w!"
    exit 1
fi
if clang-23 -std=gnu23 -w -Xclang -load -Xclang "$PLUGIN_PATH" -Xclang -add-plugin -Xclang veriobjc-check -I"$REPO_ROOT/rt/include" -fsyntax-only "$TMP_TYPO_M" >/dev/null 2>&1; then
    rm -f "$TMP_TYPO_M"
    echo "[FAIL] Typo'd veriObjC(steady_begn) unexpectedly compiled under veriobjc-check -w!"
    exit 1
fi
rm -f "$TMP_TYPO_M"
echo "[PASS] Typo'd veriObjC(steady_begn) fails hard even under -w (stock Clang & plugin)."

echo "=== All Plugin Tests Passed! ==="
exit 0
