#!/usr/bin/env bash
# Task 9.1.3 (brought forward in Task 7f.9) — Plugin Totality Fuzzing CI Gate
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

echo "=== VeriObjC Task 9.1.3 Plugin Totality Fuzzing Gate ==="
echo "Plugin:    $PLUGIN_PATH"
echo "Repo Root: $REPO_ROOT"

python3 "$REPO_ROOT/scripts/check_plugin_totality_fuzz.py" \
    --repo-root "$REPO_ROOT" \
    --plugin "$PLUGIN_PATH" \
    --cases 240 \
    --self-test

echo "=== All Task 9.1.3 Plugin Totality Fuzzing & Self-Tests Passed! ==="
