#!/usr/bin/env bash
# Task 7d.2 & 7d.6 — Stability Matrix & Per-Symbol Tier Inversion CI Gate
# Zero-argument compatible for .github/workflows/ci.yml (`bash tests/integration/check_stability_tiers.sh`).
set -euo pipefail

REPO_ROOT="${1:-}"
if [ -z "$REPO_ROOT" ]; then
    SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
    REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
else
    REPO_ROOT="$(cd "$REPO_ROOT" && pwd)"
fi

VERIFIER="$REPO_ROOT/scripts/check_stability_tiers.py"

echo "=== VeriObjC Stability Matrix & Per-Symbol Tier Guard (Tasks 7d.2 & 7d.6) ==="
echo "Repository Root: $REPO_ROOT"

if [ ! -f "$VERIFIER" ]; then
    echo "[FAIL] Missing verifier script: $VERIFIER" >&2
    exit 1
fi

# 1. Verify live repository stability matrix, completeness, and zero upward inversions
python3 "$VERIFIER" --repo-root "$REPO_ROOT"

# 2. Verify self-diff idempotence (`--diff` baseline vs itself -> 0 regressions)
python3 "$VERIFIER" --diff "$REPO_ROOT/docs/spec/stability.json" "$REPO_ROOT/docs/spec/stability.json"

# 3. Built-in Negative Self-Tests (verify every failure mode fails closed)
TMP_WS="$(mktemp -d /tmp/veriobjc_stability_selftest_XXXXXX)"
trap 'rm -rf "$TMP_WS"' EXIT

make_shadow_repo() {
    local dst="$1"
    mkdir -p "$dst/docs/spec/dialect-v0" "$dst/tools" "$dst/fixtures" "$dst/compiler/src"
    cp "$REPO_ROOT/docs/stability.md" "$dst/docs/stability.md"
    cp "$REPO_ROOT/docs/spec/stability.json" "$dst/docs/spec/stability.json"
    cp "$REPO_ROOT/docs/spec/dialect-v0/checks.json" "$dst/docs/spec/dialect-v0/checks.json"
    cp "$REPO_ROOT/tools/veriobjc-cc.in" "$dst/tools/veriobjc-cc.in"
    cp "$REPO_ROOT/compiler/src/PluginMain.cpp" "$dst/compiler/src/PluginMain.cpp"
    cp "$REPO_ROOT/compiler/src/AstBanChecks.cpp" "$dst/compiler/src/AstBanChecks.cpp"
    ln -s "$REPO_ROOT/fixtures/vobj_v1" "$dst/fixtures/vobj_v1"
    ln -s "$REPO_ROOT/fixtures/journal_v1" "$dst/fixtures/journal_v1"
    cp -r "$REPO_ROOT/rt" "$REPO_ROOT/vstd" "$REPO_ROOT/sys0" "$REPO_ROOT/hw" "$REPO_ROOT/host" "$dst/"
}

# Negative Self-Test A: Ungraded public header on disk must fail closed
SHADOW_A="$TMP_WS/shadow_ungraded_hdr"
make_shadow_repo "$SHADOW_A"
cat > "$SHADOW_A/vstd/include/vstd/ungraded_probe.h" <<'EOF'
#pragma once
#include "veriobjc_runtime.h"
static inline int vstd_ungraded_probe(void) { return 0; }
EOF
if OUT_A=$(python3 "$VERIFIER" --repo-root "$SHADOW_A" 2>&1); then
    echo "[FAIL] Negative self-test A passed unexpectedly on ungraded header!" >&2
    exit 1
fi
if ! grep -q "Ungraded public header 'vstd/include/vstd/ungraded_probe.h'" <<< "$OUT_A"; then
    echo "[FAIL] Negative self-test A failed with unexpected message: $OUT_A" >&2
    exit 1
fi
echo "[PASS] Self-test A: ungraded public header rejected."

# Negative Self-Test B: Ungraded dialect check in checks.json must fail closed
SHADOW_B="$TMP_WS/shadow_ungraded_check"
make_shadow_repo "$SHADOW_B"
python3 - "$SHADOW_B/docs/spec/dialect-v0/checks.json" <<'PY'
import json, sys
p = sys.argv[1]
d = json.load(open(p))
d["checks"].append({
    "id": "VOBJC-DYN-999",
    "category": "dynamic_dispatch",
    "stage": "AST",
    "source_file": "compiler/src/AstBanChecks.cpp",
    "summary": "Synthetic ungraded check",
    "diagnostic_substring": "synthetic",
    "plugin_negative_tests": [],
    "ban_corpus_tests": [],
    "replacement": "none"
})
json.dump(d, open(p, "w"), indent=2)
PY
if OUT_B=$(python3 "$VERIFIER" --repo-root "$SHADOW_B" 2>&1); then
    echo "[FAIL] Negative self-test B passed unexpectedly on ungraded dialect check!" >&2
    exit 1
fi
if ! grep -q "VOBJC-DYN-999" <<< "$OUT_B"; then
    echo "[FAIL] Negative self-test B failed with unexpected message: $OUT_B" >&2
    exit 1
fi
echo "[PASS] Self-test B: ungraded dialect check ID rejected."

# Negative Self-Test C: Header-level upward #include inversion (Stable -> Experimental header)
SHADOW_C="$TMP_WS/shadow_hdr_inversion"
make_shadow_repo "$SHADOW_C"
printf '\n#include <vstd/stream.h>\n' >> "$SHADOW_C/vstd/include/vstd/span.h"
if OUT_C=$(python3 "$VERIFIER" --repo-root "$SHADOW_C" 2>&1); then
    echo "[FAIL] Negative self-test C passed unexpectedly on Stable -> Experimental #include!" >&2
    exit 1
fi
if ! grep -q "Header tier inversion" <<< "$OUT_C"; then
    echo "[FAIL] Negative self-test C failed with unexpected message: $OUT_C" >&2
    exit 1
fi
echo "[PASS] Self-test C: Stable -> Experimental #include inversion rejected."

# Negative Self-Test D: Per-symbol upward inversion across mixed-tier header
# (<vstd/span.h> is Stable and #includes mixed-tier veriobjc_runtime.h for Stable types,
#  but calling Experimental veriobjc_clog2 must fail closed!)
SHADOW_D="$TMP_WS/shadow_sym_inversion"
make_shadow_repo "$SHADOW_D"
cat >> "$SHADOW_D/vstd/include/vstd/span.h" <<'EOF'
static inline uint32_t vspan_illegal_experimental_probe(uint32_t w) {
    return veriobjc_clog2(w);
}
EOF
if OUT_D=$(python3 "$VERIFIER" --repo-root "$SHADOW_D" 2>&1); then
    echo "[FAIL] Negative self-test D passed unexpectedly on Stable -> Experimental symbol consumption!" >&2
    exit 1
fi
if ! grep -q "Symbol tier inversion" <<< "$OUT_D"; then
    echo "[FAIL] Negative self-test D failed with unexpected message: $OUT_D" >&2
    exit 1
fi
echo "[PASS] Self-test D: per-symbol Stable -> Experimental inversion across mixed-tier header rejected."

# Negative Self-Test E: Per-symbol Frozen -> Stable inversion inside rt/include/veriobjc_runtime.h
SHADOW_E="$TMP_WS/shadow_frozen_inversion"
make_shadow_repo "$SHADOW_E"
python3 - "$SHADOW_E/rt/include/veriobjc_runtime.h" <<'PY'
import sys
p = sys.argv[1]
txt = open(p).read()
needle = "extern const uint32_t veriobjc_rt_abi_version;"
probe = """
static inline size_t veriobjc_tape_bad_frozen_helper(struct veriobjc_stack *s) {
    return veriobjc_stack_used(s);
}
""" + needle
assert needle in txt
open(p, "w").write(txt.replace(needle, probe, 1))
PY
python3 - "$SHADOW_E/docs/spec/stability.json" <<'PY'
import json, sys
p = sys.argv[1]
d = json.load(open(p))
for h in d["headers"]:
    if h["path"] == "rt/include/veriobjc_runtime.h":
        h["symbol_tiers"]["veriobjc_tape_bad_frozen_helper"] = "Frozen"
json.dump(d, open(p, "w"), indent=2)
PY
if OUT_E=$(python3 "$VERIFIER" --repo-root "$SHADOW_E" 2>&1); then
    echo "[FAIL] Negative self-test E passed unexpectedly on Frozen -> Stable symbol consumption!" >&2
    exit 1
fi
if ! grep -q "Frozen symbol 'veriobjc_tape_bad_frozen_helper' consumes Stable symbol 'veriobjc_stack" <<< "$OUT_E"; then
    echo "[FAIL] Negative self-test E failed with unexpected message: $OUT_E" >&2
    exit 1
fi
echo "[PASS] Self-test E: per-symbol Frozen -> Stable inversion rejected."

# Negative Self-Test F: Tier-diff regression (`--diff` catches silent Stable -> Experimental demotion)
CAND_BAD="$TMP_WS/stability_demoted.json"
python3 - "$REPO_ROOT/docs/spec/stability.json" "$CAND_BAD" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
for h in d["headers"]:
    if h["path"] == "vstd/include/vstd/vector.h":
        h["default_tier"] = "Experimental"
json.dump(d, open(sys.argv[2], "w"), indent=2)
PY
if OUT_F=$(python3 "$VERIFIER" --diff "$REPO_ROOT/docs/spec/stability.json" "$CAND_BAD" 2>&1); then
    echo "[FAIL] Negative self-test F passed unexpectedly on silent Stable -> Experimental demotion!" >&2
    exit 1
fi
if ! grep -q "Tier regression" <<< "$OUT_F"; then
    echo "[FAIL] Negative self-test F failed with unexpected message: $OUT_F" >&2
    exit 1
fi
echo "[PASS] Self-test F: silent Stable -> Experimental tier demotion rejected by --diff."

# Negative Self-Test G: Ungraded dialect_surface annotation tag must fail closed (Task 7f.3)
SHADOW_G="$TMP_WS/shadow_ungraded_surface"
make_shadow_repo "$SHADOW_G"
python3 - "$SHADOW_G/docs/spec/stability.json" <<'PY'
import json, sys
p = sys.argv[1]
d = json.load(open(p))
d["dialect_surface"]["annotations"] = [
    a for a in d["dialect_surface"]["annotations"] if a.get("plugin_tag") != "objc_cold"
]
json.dump(d, open(p, "w"), indent=2)
PY
if OUT_G=$(python3 "$VERIFIER" --repo-root "$SHADOW_G" 2>&1); then
    echo "[FAIL] Negative self-test G passed unexpectedly when 'objc_cold' was removed from dialect_surface!" >&2
    exit 1
fi
if ! grep -q "missing from dialect_surface" <<< "$OUT_G"; then
    echo "[FAIL] Negative self-test G failed with unexpected message: $OUT_G" >&2
    exit 1
fi
echo "[PASS] Self-test G: ungraded dialect_surface annotation tag rejected."

echo "=== All Stability Matrix & Tier Guard Checks Passed! ==="
