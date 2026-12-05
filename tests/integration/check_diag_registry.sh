#!/usr/bin/env bash
set -euo pipefail

PLUGIN_PATH="${1:-build/libVeriObjCPlugin.so}"
REPO_ROOT="$(cd "${2:-.}" && pwd)"
VERIFIER_PY="$REPO_ROOT/scripts/verify_diag_registry.py"

echo "=== VeriObjC Task 7d.3 Diagnostic & Ban-Registry Compliance Gate ==="
echo "Plugin:     $PLUGIN_PATH"
echo "Repo Root:  $REPO_ROOT"

if [ ! -f "$PLUGIN_PATH" ]; then
    echo "[FAIL] Missing plugin shared library: $PLUGIN_PATH"
    exit 1
fi

if [ ! -f "$VERIFIER_PY" ]; then
    echo "[FAIL] Missing diagnostic registry verifier: $VERIFIER_PY"
    exit 1
fi

python3 "$VERIFIER_PY" --repo-root "$REPO_ROOT" --plugin "$PLUGIN_PATH" --self-test
echo "=== All Task 7d.3 Diagnostic & Ban-Registry Compliance Checks Passed! ==="
