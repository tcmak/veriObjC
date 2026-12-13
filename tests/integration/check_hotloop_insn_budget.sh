#!/usr/bin/env bash
# Task 7f.7 — Deterministic Hot-Loop Instruction & Zero-Indirect-Call Budget CI Gate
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

echo "=== VeriObjC Task 7f.7 Deterministic Hot-Loop Instruction Budget Gate ==="
echo "Plugin:    $PLUGIN_PATH"
echo "Repo Root: $REPO_ROOT"

if [ ! -f "$REPO_ROOT/scripts/check_hotloop_insn_budget.py" ]; then
    echo "[FAIL] Missing deterministic hot-loop instruction budget checker: scripts/check_hotloop_insn_budget.py" >&2
    exit 1
fi
if [ ! -f "$REPO_ROOT/examples/lowlatency/hft_pipeline_bench.m" ]; then
    echo "[FAIL] Missing committed lowlatency_7b_hft_pipeline_8step_v1 reproducer: examples/lowlatency/hft_pipeline_bench.m" >&2
    exit 1
fi

python3 "$REPO_ROOT/scripts/check_hotloop_insn_budget.py" \
    --repo-root "$REPO_ROOT" \
    --plugin "$PLUGIN_PATH" \
    --budget-json "$REPO_ROOT/fixtures/hotloop_insn_budget_v1.json" \
    --self-test

echo "=== All Task 7f.7 Hot-Loop Instruction Budget & Injected-Regression Self-Tests Passed! ==="
