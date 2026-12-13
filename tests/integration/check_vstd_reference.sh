#!/usr/bin/env bash
set -euo pipefail

BUILD_DIR="${1:-}"
REPO_ROOT="${2:-}"

if [ -z "$REPO_ROOT" ]; then
    SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
    REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
fi
REPO_ROOT="$(cd "$REPO_ROOT" && pwd)"

if [ -z "$BUILD_DIR" ]; then
    BUILD_DIR="$REPO_ROOT/build"
fi
BUILD_DIR="$(cd "$BUILD_DIR" && pwd)"

VERIOBJC_CC="$BUILD_DIR/bin/veriobjc-cc"
GEN_PY="$REPO_ROOT/scripts/gen_vstd_reference.py"

echo "=== VeriObjC Task 7u.7 vstd/ Reference & Docblock Compilation Gate ==="
echo "Driver:    $VERIOBJC_CC"
echo "Repo Root: $REPO_ROOT"

if [ ! -x "$VERIOBJC_CC" ]; then
    echo "[FAIL] Missing veriobjc-cc compiler driver: $VERIOBJC_CC"
    exit 1
fi
if [ ! -f "$GEN_PY" ]; then
    echo "[FAIL] Missing vstd reference generator: $GEN_PY"
    exit 1
fi

python3 "$GEN_PY" \
    --repo-root "$REPO_ROOT" \
    --veriobjc-cc "$VERIOBJC_CC" \
    --check \
    --compile-examples \
    --self-test

# Verify canonical vvector_def(...) works for positive code AND enforces VOBJC-MEM-016 on static overflow
TMP_VVEC="$(mktemp -d /tmp/veriobjc_7u7_vvec_XXXXXX)"
trap 'rm -rf "$TMP_VVEC"' EXIT

cat > "$TMP_VVEC/ok_vvec.m" <<'EOF'
#include <veriobjc_runtime.h>
#include <vstd/vector.h>

vvector_def(SmallLots2, int32_t, 2);

int main(void) {
    SmallLots2 v;
    vvector_init(&v);
    if (!vvector_push(&v, 10) || !vvector_push(&v, 20)) {
        return 1;
    }
    int32_t *a = vvector_at(&v, 0u);
    int32_t *b = vvector_at(&v, 1u);
    return (a && b && (*a + *b) == 30 && vvector_len(&v) == 2u) ? 0 : 2;
}
EOF

"$VERIOBJC_CC" -O2 -Wall -Wextra -Werror "$TMP_VVEC/ok_vvec.m" -o "$TMP_VVEC/ok_vvec"
"$TMP_VVEC/ok_vvec"

cat > "$TMP_VVEC/bad_vvec.m" <<'EOF'
#include <veriobjc_runtime.h>
#include <vstd/vector.h>

vvector_def(SmallLots2, int32_t, 2);

void overflow_canonical_vvec(void) {
    SmallLots2 v;
    vvector_init(&v);
    vvector_push(&v, 1);
    vvector_push(&v, 2);
    vvector_push(&v, 3);
}
EOF

if BAD_OUT="$("$VERIOBJC_CC" -fsyntax-only "$TMP_VVEC/bad_vvec.m" 2>&1)"; then
    echo "[FAIL] Expected vvector_def static overflow to be rejected by VOBJC-MEM-016!"
    exit 1
fi
if ! grep -q "\[VOBJC-MEM-016\]" <<< "$BAD_OUT"; then
    echo "[FAIL] Expected [VOBJC-MEM-016] on vvector_def overflow!"
    echo "$BAD_OUT"
    exit 1
fi

echo "[PASS] Canonical vvector_def(...) runtime execution and [VOBJC-MEM-016] static capacity gate verified."
echo "=== All Task 7u.7 vstd/ Reference Checks Passed! ==="
