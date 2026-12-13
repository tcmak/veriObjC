#!/usr/bin/env bash
# Task 7f.9 — 1-Command Pre-Phase-8 v1 Benchmark Recorder (Decision A3)
#
# Builds the 3 hardened Block 7b / 7f.7 CPU benchmark reproducers at -O2:
#   1. examples/lowlatency/hft_pipeline_bench.m (+ 10 separate classes/Hft*.m TUs)
#   2. examples/lowlatency/false_sharing_bench.m (4 concurrent spin-barrier threads)
#   3. examples/lowlatency/parallel_partitioned_determinism.m (4 concurrent lanes)
#
# Runs each across 10,000 samples (--samples-10k --print-record, p50/p99/p99.9)
# and routes output strictly by detected machine provenance (Decision A3):
#   - Bare-metal + isolated cores (isolcpus=...) -> fixtures/bench_7b3_lowlatency_v1.txt
#   - VM/container or un-isolated cores          -> fixtures/bench_7b3_lowlatency_v1_vm_provisional.txt
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
PLUGIN_PATH="${1:-$REPO_ROOT/build/libVeriObjCPlugin.so}"
RT_ARCHIVE="$(dirname "$PLUGIN_PATH")/libveriobjc_rt.a"
CLANG_BIN="${VERIOBJC_CLANG:-clang-23}"
if ! command -v "$CLANG_BIN" >/dev/null 2>&1; then
    CLANG_BIN="clang"
fi

if [ ! -f "$PLUGIN_PATH" ]; then
    echo "[ERROR] Missing plugin shared library: $PLUGIN_PATH (build target VeriObjCPlugin first)" >&2
    exit 1
fi
if [ ! -f "$RT_ARCHIVE" ]; then
    echo "[ERROR] Missing freestanding runtime archive: $RT_ARCHIVE (build target veriobjc_rt_static first)" >&2
    exit 1
fi

# 1. Detect machine provenance (cpu_model, environment, core_isolation, compiler, date)
CPU_MODEL="$(grep -m1 '^model name' /proc/cpuinfo 2>/dev/null | cut -d: -f2- | sed 's/^[[:space:]]*//; s/[[:space:]]*$//; s/[[:space:]]\+/_/g' || true)"
if [ -z "$CPU_MODEL" ]; then
    CPU_MODEL="$(uname -m)"
fi

ENVIRONMENT="bare-metal"
if [ -f "/.dockerenv" ] || [ -f "/run/.containerenv" ]; then
    ENVIRONMENT="vm-container"
elif grep -qE '(^|[[:space:]])hypervisor([[:space:]]|$)' /proc/cpuinfo 2>/dev/null; then
    ENVIRONMENT="vm-container"
elif grep -qE 'docker|lxc|containerd|kubepods' /proc/1/cgroup 2>/dev/null; then
    ENVIRONMENT="vm-container"
elif command -v systemd-detect-virt >/dev/null 2>&1 && systemd-detect-virt --quiet 2>/dev/null; then
    ENVIRONMENT="vm-container"
fi

CORE_ISOLATION="none"
if [ -r "/proc/cmdline" ]; then
    ISOL_TOK="$(grep -oE '(^|[[:space:]])isolcpus=[^[:space:]]+' /proc/cmdline | head -n1 | sed 's/^[[:space:]]*isolcpus=//' || true)"
    if [ -n "$ISOL_TOK" ]; then
        CORE_ISOLATION="isolcpus_${ISOL_TOK}"
    fi
fi

COMPILER_BASE="$(basename "$CLANG_BIN")"
COMPILER_TOK="${COMPILER_BASE}_-std=gnu23_-O2"
RECORDED_DATE="${VERIOBJC_BENCH_DATE:-$(date -u +%Y-%m-%d)}"
SAMPLES="10000"

if [ "$ENVIRONMENT" = "bare-metal" ] && [ "$CORE_ISOLATION" != "none" ]; then
    OUT_FIXTURE="$REPO_ROOT/fixtures/bench_7b3_lowlatency_v1.txt"
    PROVISIONAL_MODE=0
else
    OUT_FIXTURE="$REPO_ROOT/fixtures/bench_7b3_lowlatency_v1_vm_provisional.txt"
    PROVISIONAL_MODE=1
fi

TMP_DIR="$(mktemp -d /tmp/veriobjc_record_bench_v1_XXXXXX)"
trap 'rm -rf "$TMP_DIR"' EXIT

COMMON_FLAGS=(
    -std=gnu23
    -O2
    -Wall
    -Wextra
    -Werror
    -Wno-objc-root-class
    -fblocks
    -Xclang -load -Xclang "$PLUGIN_PATH"
    -Xclang -add-plugin -Xclang veriobjc-check
    -fpass-plugin="$PLUGIN_PATH"
    -I"$REPO_ROOT/examples/lowlatency"
    -I"$REPO_ROOT/rt/include"
    -I"$REPO_ROOT/vstd/include"
    -I"$REPO_ROOT/sys0/include"
    -I"$REPO_ROOT/hw/include"
    -I"$REPO_ROOT/host/include"
)

echo "=== VeriObjC Task 7f.9 Pre-Phase-8 v1 Benchmark Recorder ==="
echo "Environment:    $ENVIRONMENT (core_isolation=$CORE_ISOLATION)"
echo "CPU Model:      $CPU_MODEL"
echo "Target Fixture: $OUT_FIXTURE"

# 2. Compile the 10 separate Hft*.m OO class TUs + 3 benchmark executables at -O2
HFT_CLASS_OBJS=()
for cls_src in "$REPO_ROOT"/examples/lowlatency/classes/Hft*.m; do
    cls_name="$(basename "$cls_src" .m)"
    cls_obj="$TMP_DIR/${cls_name}.o"
    "$CLANG_BIN" "${COMMON_FLAGS[@]}" -c "$cls_src" -o "$cls_obj"
    HFT_CLASS_OBJS+=("$cls_obj")
done

"$CLANG_BIN" "${COMMON_FLAGS[@]}" -DVERIOBJC_EXAMPLE_MAIN=1 \
    "$REPO_ROOT/examples/lowlatency/hft_pipeline_bench.m" \
    "${HFT_CLASS_OBJS[@]}" "$RT_ARCHIVE" -lpthread \
    -o "$TMP_DIR/hft_pipeline_bench"

"$CLANG_BIN" "${COMMON_FLAGS[@]}" -DVERIOBJC_EXAMPLE_MAIN=1 \
    "$REPO_ROOT/examples/lowlatency/false_sharing_bench.m" \
    "$RT_ARCHIVE" -lpthread \
    -o "$TMP_DIR/false_sharing_bench"

"$CLANG_BIN" "${COMMON_FLAGS[@]}" -DVERIOBJC_EXAMPLE_MAIN=1 \
    "$REPO_ROOT/examples/lowlatency/parallel_partitioned_determinism.m" \
    "$RT_ARCHIVE" -lpthread \
    -o "$TMP_DIR/parallel_partitioned_determinism"

# 3. Execute all 3 benchmarks across 10,000 samples (--samples-10k --print-record)
PIPE_LINE="$("$TMP_DIR/hft_pipeline_bench" --samples-10k --print-record)"
FS_LINES="$("$TMP_DIR/false_sharing_bench" --samples-10k --print-record)"
PPD_LINE="$("$TMP_DIR/parallel_partitioned_determinism" --samples-10k --print-record)"

# 4. Write provenance-stamped v1 artifact
{
    if [ "$PROVISIONAL_MODE" -eq 1 ]; then
        echo "# Task 7f.9 Pre-Phase-8 Provisional VM/Container Host Benchmark Artifact (v1)"
        echo "# Decision A3 Claim Gate: Recorded in a virtualized/un-isolated environment."
        echo "# Cycle distributions below are recorded-only; Phase 8 and Task 7b.5 (v2) may"
        echo "# cite deterministic -O2 instruction counts from fixtures/hotloop_insn_budget_v1.json,"
        echo "# NEVER cycle deltas from this provisional file until isolated bare-metal"
        echo "# fixtures/bench_7b3_lowlatency_v1.txt supersedes it."
    else
        echo "# Task 7f.9 Pre-Phase-8 Isolated Bare-Metal Host Benchmark Artifact (v1)"
        echo "# Rule 6 (Zero Certification Theater): raw cycle observations recorded via"
        echo "# <host/bench_harness.h> (10,000 samples, p50/p99/p99.9, recorded-only)."
    fi
    echo "# Reproduce: bash scripts/record_bench_v1.sh"
    echo "provenance: cpu_model=${CPU_MODEL} environment=${ENVIRONMENT} core_isolation=${CORE_ISOLATION} samples=${SAMPLES} compiler=${COMPILER_TOK} date=${RECORDED_DATE}"
    echo "$PIPE_LINE"
    echo "$FS_LINES"
    echo "$PPD_LINE"
} > "$OUT_FIXTURE"

echo "[WROTE] $OUT_FIXTURE"
cat "$OUT_FIXTURE"
