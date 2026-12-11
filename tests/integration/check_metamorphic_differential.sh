#!/usr/bin/env bash
set -euo pipefail

PLUGIN_PATH="${1:-}"
REPO_ROOT="${2:-}"

if [ -z "$REPO_ROOT" ]; then
    SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
    REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
else
    REPO_ROOT="$(cd "$REPO_ROOT" && pwd)"
fi

if [ -z "$PLUGIN_PATH" ]; then
    PLUGIN_PATH="$REPO_ROOT/build/libVeriObjCPlugin.so"
fi

VERIFIER_PY="$REPO_ROOT/scripts/check_metamorphic_differential.py"

echo "=== VeriObjC Task 9.1.2 Metamorphic & Differential Semantics Gate ==="
echo "Plugin:     $PLUGIN_PATH"
echo "Repo Root:  $REPO_ROOT"

if [ ! -f "$PLUGIN_PATH" ]; then
    echo "[FAIL] Missing plugin shared library: $PLUGIN_PATH"
    exit 1
fi

if [ ! -f "$VERIFIER_PY" ]; then
    echo "[FAIL] Missing metamorphic/differential verifier: $VERIFIER_PY"
    exit 1
fi

python3 "$VERIFIER_PY" --repo-root "$REPO_ROOT" --plugin "$PLUGIN_PATH" --self-test
echo "=== All Task 9.1.2 Metamorphic & Differential Semantics Checks Passed! ==="
