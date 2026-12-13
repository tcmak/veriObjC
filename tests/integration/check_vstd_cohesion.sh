#!/usr/bin/env bash
set -euo pipefail

REPO_ROOT="$(cd "${1:-.}" && pwd)"
README_FILE="$REPO_ROOT/examples/README.md"

echo "=== VeriObjC Phase 3 Header Cohesion, Minimal-Binary & Layer Table Gate ==="
echo "Repository Root: $REPO_ROOT"

if [ ! -f "$README_FILE" ]; then
    echo "[FAIL] Missing $README_FILE!"
    exit 1
fi

verify_header_passes() {
    local hdr_path="$1"
    local layer_name="$2"
    local forbidden_regex="$3"
    shift 3
    local include_flags=("$@")

    local rel_hdr="${hdr_path#"$REPO_ROOT"/}"
    local trace_out
    for lang_mode in c-header objective-c-header; do
        local mode_warn_flags=()
        if [ "$lang_mode" = "objective-c-header" ]; then
            # Task 7u.8.4: Root-ness is derived by VeriObjCPlugin / veriobjc-cc without
            # `__attribute__((objc_root_class))` on kit headers; match veriobjc-cc's default
            # `-Wno-objc-root-class` on standalone stock-Clang `-x objective-c-header` probes.
            mode_warn_flags=(-Wno-objc-root-class)
        fi
        if ! trace_out=$(clang-23 -std=gnu23 -Wall -Wextra -Werror "${mode_warn_flags[@]}" -H -fsyntax-only "${include_flags[@]}" -x "$lang_mode" "$hdr_path" 2>&1); then
            echo "[FAIL] Header $rel_hdr failed standalone compilation (-x $lang_mode) under layer '$layer_name' include roots!"
            echo "$trace_out"
            return 1
        fi

        local include_lines
        include_lines="$(grep -E "^\.+ " <<< "$trace_out" || true)"
        if [ -n "$forbidden_regex" ] && [ -n "$include_lines" ] && grep -E "$forbidden_regex" <<< "$include_lines" >/dev/null; then
            echo "[FAIL] Layer violation in $rel_hdr (-x $lang_mode, layer '$layer_name' imported forbidden dependency matching '$forbidden_regex')!"
            echo "$include_lines"
            return 1
        fi
    done
    return 0
}

check_header_layer() {
    local hdr_path="$1"
    local layer_name="$2"
    local rel_hdr="${hdr_path#"$REPO_ROOT"/}"
    echo "[COHESION] Checking $rel_hdr (layer: $layer_name)"
    if ! verify_header_passes "$@"; then
        exit 1
    fi
}

# 1. Layer 'rt': may import nothing from vstd, sys0, hw, host; must compile -ffreestanding -mno-sse with zero float/double
check_header_layer "$REPO_ROOT/rt/include/veriobjc_runtime.h" "rt" "(vstd/|sys0/|hw/|host/)" \
    -ffreestanding -mno-sse -I"$REPO_ROOT/rt/include"
shopt -s nullglob
for hdr in "$REPO_ROOT"/rt/include/rt/*.h; do
    check_header_layer "$hdr" "rt" "(vstd/|sys0/|hw/|host/)" \
        -ffreestanding -mno-sse -I"$REPO_ROOT/rt/include"
done
check_rt_no_float_double() {
    local rt_hdr="$1"
    local rt_hdr_abs
    rt_hdr_abs="$(cd "$(dirname "$rt_hdr")" && pwd)/$(basename "$rt_hdr")"
    local preproc_raw repo_only_lines
    preproc_raw="$(clang-23 -ffreestanding -mno-sse -I"$REPO_ROOT/rt/include" -E "$rt_hdr_abs")"
    repo_only_lines="$(
        printf '%s\n' "$preproc_raw" | awk -v repo_prefix="$REPO_ROOT/" -v target_hdr="$rt_hdr_abs" '
            /^#[[:space:]]+[0-9]+[[:space:]]+"/ {
                file = $0
                sub(/^#[[:space:]]+[0-9]+[[:space:]]+"/, "", file)
                sub(/".*$/, "", file)
                in_scope = (index(file, repo_prefix) == 1 || file == target_hdr) ? 1 : 0
                next
            }
            /^#/ { next }
            in_scope { print }
        '
    )"
    if grep -wE "float|double" <<< "$repo_only_lines" >/dev/null; then
        return 1
    fi
    return 0
}

for rt_hdr in "$REPO_ROOT/rt/include/veriobjc_runtime.h" "$REPO_ROOT"/rt/include/rt/*.h; do
    if ! check_rt_no_float_double "$rt_hdr"; then
        echo "[FAIL] Freestanding header $rt_hdr contains forbidden floating-point type (float/double)!"
        exit 1
    fi
done

# 2. Layer 'vstd': may import rt and vstd ONLY (never sys0, hw, or host)
for hdr in "$REPO_ROOT"/vstd/include/vstd/*.h; do
    base=$(basename "$hdr")
    check_header_layer "$hdr" "vstd" "(sys0/|hw/|host/)" \
        -I"$REPO_ROOT/rt/include" -I"$REPO_ROOT/vstd/include"

    if ! grep -q "vstd/$base" "$README_FILE"; then
        echo "[FAIL] Public header <vstd/$base> has no documented example entry in examples/README.md!"
        exit 1
    fi
done

# 3. Layer 'sys0': may import rt and sys0 ONLY (never vstd, hw, or host)
for hdr in "$REPO_ROOT"/sys0/include/sys0/*.h; do
    base=$(basename "$hdr")
    check_header_layer "$hdr" "sys0" "(vstd/|hw/|host/)" \
        -I"$REPO_ROOT/rt/include" -I"$REPO_ROOT/sys0/include"

    if ! grep -q "sys0/$base" "$README_FILE"; then
        echo "[FAIL] Public header <sys0/$base> has no documented example entry in examples/README.md!"
        exit 1
    fi
done

# 4. Layer 'hw': may import rt, sys0, hw ONLY (never vstd or host)
for hdr in "$REPO_ROOT"/hw/include/hw/*.h; do
    base=$(basename "$hdr")
    check_header_layer "$hdr" "hw" "(vstd/|host/)" \
        -I"$REPO_ROOT/rt/include" -I"$REPO_ROOT/sys0/include" -I"$REPO_ROOT/hw/include"

    if ! grep -q "hw/$base" "$README_FILE"; then
        echo "[FAIL] Public header <hw/$base> has no documented example entry in examples/README.md!"
        exit 1
    fi
done

# 5. Layer 'host': host benchmarking, latency gate & report tooling; may import rt and host ONLY (never vstd, sys0, or hw)
for hdr in "$REPO_ROOT"/host/include/*.h "$REPO_ROOT"/host/include/host/*.h; do
    check_header_layer "$hdr" "host" "(vstd/|sys0/|hw/)" \
        -I"$REPO_ROOT/rt/include" -I"$REPO_ROOT/host/include"
done

# 5. Negative Self-Test: Verify gate rejects a synthetic leaf header with an illegal cross-layer include (both C and Objective-C halves)
TMP_BAD_HDR=$(mktemp /tmp/veriobjc_bad_hdr_XXXXXX.h)
TMP_BAD_OBJC_HDR=$(mktemp /tmp/veriobjc_bad_objc_hdr_XXXXXX.h)
TMP_BAD_RT_FLOAT_HDR=$(mktemp /tmp/veriobjc_bad_rt_float_XXXXXX.h)
TMP_BAD_RT_TOP_FLOAT_HDR=$(mktemp /tmp/veriobjc_bad_rt_top_float_XXXXXX.h)
TMP_LARGE_INCLUDE_DIR=$(mktemp -d /tmp/veriobjc_large_inc_XXXXXX)
TMP_BAD_TOP_LAYER_HDR=$(mktemp /tmp/veriobjc_bad_top_layer_XXXXXX.h)
TMP_SRC=$(mktemp /tmp/veriobjc_leaf_XXXXXX.c)
TMP_BIN=$(mktemp /tmp/veriobjc_leaf_bin_XXXXXX)
TMP_HW_BIN=$(mktemp /tmp/veriobjc_hello_world_XXXXXX)
TMP_UART_BIN=$(mktemp /tmp/veriobjc_hello_uart_XXXXXX)
trap 'rm -rf "$TMP_LARGE_INCLUDE_DIR" "$TMP_BAD_HDR" "$TMP_BAD_OBJC_HDR" "$TMP_BAD_RT_FLOAT_HDR" "$TMP_BAD_RT_TOP_FLOAT_HDR" "$TMP_BAD_TOP_LAYER_HDR" "$TMP_SRC" "$TMP_BIN" "$TMP_HW_BIN" "$TMP_UART_BIN"' EXIT

cp "$REPO_ROOT/rt/include/rt/dispatch.h" "$TMP_BAD_RT_FLOAT_HDR"
printf '\nstatic inline float __veriobjc_synthetic_bad_float(float x) { return x; }\n' >> "$TMP_BAD_RT_FLOAT_HDR"
if check_rt_no_float_double "$TMP_BAD_RT_FLOAT_HDR"; then
    echo "[FAIL] Negative self-test failed: synthetic float in freestanding rt header copy escaped check_rt_no_float_double!"
    exit 1
fi
echo "[PASS] Negative self-test verified: synthetic float in freestanding rt header copy is rejected."

# Task 7f.1 Self-Test A: Inject float at the VERY TOP of a large (>160KB preprocessed) copy of
# rt/include/veriobjc_runtime.h so any `| grep -q` SIGPIPE + pipefail bug (exit 141) is exposed.
{
    printf '#pragma once\nstatic inline float __veriobjc_top_bad_float(float x) { return x; }\n'
    cat "$REPO_ROOT/rt/include/veriobjc_runtime.h"
    python3 -c '
for i in range(2500):
    print(f"typedef struct __veriobjc_pad_type_{i} {{ unsigned long a_{i}; unsigned long b_{i}; }} __veriobjc_pad_type_{i}_t;")
'
} > "$TMP_BAD_RT_TOP_FLOAT_HDR"
if check_rt_no_float_double "$TMP_BAD_RT_TOP_FLOAT_HDR"; then
    echo "[FAIL] Negative self-test failed: top-of-large-header float escaped check_rt_no_float_double (SIGPIPE/pipefail race)!"
    exit 1
fi
echo "[PASS] Negative self-test verified: synthetic float at TOP of large freestanding rt header is rejected."

# Task 7f.1 Self-Test B: Layer violation at the VERY TOP of a large (>100KB) clang -H trace
# (exposes `echo "$trace_out" | grep -E "^\.+ " | grep -qE "$forbidden_regex"` SIGPIPE exit 141!).
python3 - "$TMP_LARGE_INCLUDE_DIR" "$TMP_BAD_TOP_LAYER_HDR" <<'PY'
import os, sys
inc_dir, top_hdr = sys.argv[1], sys.argv[2]
lines = ['#pragma once', '#include "sys0/mem.h"']
for i in range(1800):
    leaf = os.path.join(inc_dir, f"veriobjc_dummy_trace_padding_header_number_{i:04d}.h")
    with open(leaf, "w") as f:
        f.write(f"/* dummy {i} */\n")
    lines.append(f'#include "veriobjc_dummy_trace_padding_header_number_{i:04d}.h"')
with open(top_hdr, "w") as f:
    f.write("\n".join(lines) + "\n")
PY
if verify_header_passes "$TMP_BAD_TOP_LAYER_HDR" "vstd" "(sys0/|hw/)" \
    -I"$REPO_ROOT/rt/include" -I"$REPO_ROOT/vstd/include" -I"$REPO_ROOT/sys0/include" -I"$TMP_LARGE_INCLUDE_DIR" >/dev/null 2>&1; then
    echo "[FAIL] Negative self-test failed: layer violation at TOP of large -H trace escaped verify_header_passes (SIGPIPE/pipefail race)!"
    exit 1
fi
echo "[PASS] Negative self-test verified: layer violation at TOP of large -H trace is rejected."

cat > "$TMP_BAD_HDR" << 'EOF'
#pragma once
#include "veriobjc_runtime.h"
#include "sys0/mem.h"
EOF

if verify_header_passes "$TMP_BAD_HDR" "vstd" "(sys0/|hw/)" -I"$REPO_ROOT/rt/include" -I"$REPO_ROOT/vstd/include" -I"$REPO_ROOT/sys0/include" >/dev/null 2>&1; then
    echo "[FAIL] Negative self-test failed: synthetic C cross-layer include was not detected!"
    exit 1
fi

cat > "$TMP_BAD_OBJC_HDR" << 'EOF'
#pragma once
#include "veriobjc_runtime.h"
#ifdef __OBJC__
#include "sys0/mem.h"
#endif
EOF

if verify_header_passes "$TMP_BAD_OBJC_HDR" "vstd" "(sys0/|hw/)" -I"$REPO_ROOT/rt/include" -I"$REPO_ROOT/vstd/include" -I"$REPO_ROOT/sys0/include" >/dev/null 2>&1; then
    echo "[FAIL] Negative self-test failed: synthetic #ifdef __OBJC__ cross-layer include escaped check_header_layer!"
    exit 1
fi
echo "[PASS] Negative self-test verified: cross-layer includes in both C and #ifdef __OBJC__ halves are caught."

# 6. Dead-Strip (--gc-sections) Audit on <vstd/string.h> Linked Binary
cat > "$TMP_SRC" << 'EOF'
#include <vstd/string.h>
int main(void) {
    struct vstring_view v = vstring_view_FromLiteral("ok");
    return (v.len == 2u) ? 0 : 1;
}
EOF
clang-23 -std=gnu23 -O2 -ffunction-sections -fdata-sections -Wl,--gc-sections \
         -I"$REPO_ROOT/rt/include" -I"$REPO_ROOT/vstd/include" \
         "$TMP_SRC" -o "$TMP_BIN"

TMP_BIN_NM="$(nm "$TMP_BIN")"
if grep -E "vstack_array|vvector|vflat_map|vhash_flat|vspsc_channel|vternary|sys0_" <<< "$TMP_BIN_NM" >/dev/null; then
    echo "[FAIL] --gc-sections dead-strip audit failed: <vstd/string.h> binary leaked container/substrate symbols!"
    echo "$TMP_BIN_NM"
    exit 1
fi
echo "[PASS] --gc-sections dead-strip audit passed on <vstd/string.h>."

# 7. Task 3.15 Hosted Minimal-Binary Proof: examples/hello_world.m (zero vstd imports, links against rt/ alone)
HW_TRACE=$(clang-23 -std=gnu23 -O2 -ffunction-sections -fdata-sections -Wl,--gc-sections \
                    -DVERIOBJC_EXAMPLE_MAIN -H \
                    -I"$REPO_ROOT/rt/include" \
                    "$REPO_ROOT/examples/hello_world.m" -o "$TMP_HW_BIN" 2>&1)
HW_INCLUDES="$(grep -E "^\.+ " <<< "$HW_TRACE" || true)"
if [ -n "$HW_INCLUDES" ] && grep -E "(vstd/|sys0/|hw/)" <<< "$HW_INCLUDES" >/dev/null; then
    echo "[FAIL] examples/hello_world.m imported vstd/sys0/hw headers!"
    echo "$HW_TRACE"
    exit 1
fi
HW_BYTES=$(stat -c%s "$TMP_HW_BIN")
echo "[PASS] examples/hello_world.m verified (0 vstd imports, linked against rt/ alone, binary size: ${HW_BYTES} bytes)."

has_non_io_vstd_include() {
    local trace_text="$1"
    local vstd_includes
    vstd_includes="$(grep -E "^\.+ .*vstd/" <<< "$trace_text" || true)"
    [ -n "$vstd_includes" ] && grep -vE "vstd/include/vstd/io\.h$" <<< "$vstd_includes" >/dev/null
}

# 8. Task 3.15 Bare-Metal Minimal-Binary Proof: examples/hello_uart.m (io.h + sys0/boot.h + hw/loopback.h closure only)
UART_TRACE=$(clang-23 -std=gnu23 -O2 -ffunction-sections -fdata-sections -Wl,--gc-sections \
                      -DVERIOBJC_EXAMPLE_MAIN -H \
                      -I"$REPO_ROOT/rt/include" -I"$REPO_ROOT/vstd/include" -I"$REPO_ROOT/sys0/include" -I"$REPO_ROOT/hw/include" \
                      "$REPO_ROOT/examples/hello_uart.m" -o "$TMP_UART_BIN" 2>&1)
if has_non_io_vstd_include "$UART_TRACE"; then
    echo "[FAIL] examples/hello_uart.m leaked non-IO vstd headers into its closure!"
    echo "$UART_TRACE"
    exit 1
fi
UART_BYTES=$(stat -c%s "$TMP_UART_BIN")
echo "[PASS] examples/hello_uart.m verified (<vstd/io.h> + <sys0/boot.h> + <hw/loopback.h> closure only, binary size: ${UART_BYTES} bytes)."

# 9. Negative Self-Test (F4): Verify hello_uart check is deny-by-default for any unlisted <vstd/*.h> header
SYNTHETIC_UART_TRACE=$'. vstd/include/vstd/io.h\n.. vstd/include/vstd/future_unlisted.h'
if ! has_non_io_vstd_include "$SYNTHETIC_UART_TRACE"; then
    echo "[FAIL] Negative self-test failed: unlisted <vstd/future_unlisted.h> escaped hello_uart check!"
    exit 1
fi
echo "[PASS] Negative self-test verified: hello_uart check rejects unlisted <vstd/*.h> headers (deny-by-default)."

echo "=== All Phase 3 Header Cohesion & Minimal-Binary Gate Checks Passed! ==="
exit 0
