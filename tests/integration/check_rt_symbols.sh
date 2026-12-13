#!/usr/bin/env bash
set -euo pipefail

ARCHIVE_PATH="${1:-build/libveriobjc_rt.a}"
REPO_ROOT="$(cd "${2:-.}" && pwd)"
GOLDEN_FILE="$REPO_ROOT/rt/abi/libveriobjc_rt_v1.symbols"
RT_SRC_FILE="$REPO_ROOT/rt/src/veriobjc_runtime.c"

echo "=== VeriObjC Task 7d.4 Freestanding Runtime ABI & Symbol Freeze Gate ==="
echo "Archive: $ARCHIVE_PATH"
echo "Golden:  $GOLDEN_FILE"

# Discover llvm-nm / nm portably (never hardcode /usr/lib/llvm-* paths)
NM_BIN=""
for cand in llvm-nm-23 llvm-nm nm; do
    if command -v "$cand" >/dev/null 2>&1; then
        NM_BIN="$cand"
        break
    fi
done
if [ -z "$NM_BIN" ]; then
    echo "[FAIL] Neither llvm-nm nor nm found on PATH!"
    exit 1
fi

AR_BIN=""
for cand in llvm-ar-23 llvm-ar ar; do
    if command -v "$cand" >/dev/null 2>&1; then
        AR_BIN="$cand"
        break
    fi
done
if [ -z "$AR_BIN" ]; then
    echo "[FAIL] Neither llvm-ar nor ar found on PATH!"
    exit 1
fi

CLANG_BIN=""
for cand in clang-23 clang; do
    if command -v "$cand" >/dev/null 2>&1; then
        CLANG_BIN="$cand"
        break
    fi
done

audit_archive_against_golden() {
    local target_archive="$1"
    local target_golden="$2"
    local target_rt_src="$3"

    if [ ! -f "$target_archive" ]; then
        echo "[FAIL] Missing runtime archive: $target_archive"
        return 1
    fi
    if [ ! -f "$target_golden" ]; then
        echo "[FAIL] Missing committed ABI symbol golden: $target_golden"
        return 1
    fi
    if [ ! -f "$target_rt_src" ]; then
        echo "[FAIL] Missing runtime source anchor: $target_rt_src"
        return 1
    fi

    # 1. Verify ABI_VERSION header in golden matches veriobjc_rt_abi_version in rt/src/veriobjc_runtime.c
    local golden_abi_ver src_abi_ver
    golden_abi_ver="$(awk '/^#[[:space:]]*ABI_VERSION:[[:space:]]*[0-9]+/ { print $3; exit }' "$target_golden")"
    src_abi_ver="$(sed -n -E 's/^[[:space:]]*const[[:space:]]+uint32_t[[:space:]]+veriobjc_rt_abi_version[[:space:]]*=[[:space:]]*([0-9]+)u?[[:space:]]*;.*/\1/p' "$target_rt_src" | head -n 1)"
    if [ -z "$golden_abi_ver" ] || [ -z "$src_abi_ver" ] || [ "$golden_abi_ver" != "$src_abi_ver" ]; then
        echo "[FAIL] ABI version mismatch between golden ('$golden_abi_ver') and $target_rt_src ('$src_abi_ver')!"
        return 1
    fi

    # 2. Assert zero undefined external symbols in freestanding archive
    local undef_out
    undef_out="$("$NM_BIN" -u "$target_archive" | awk 'NF >= 2 && $0 !~ /:$/ { print }')"
    if [ -n "$undef_out" ]; then
        echo "[FAIL] Freestanding archive $target_archive contains undefined external symbol(s):"
        printf '%s\n' "$undef_out"
        return 1
    fi

    # 3. Assert zero forbidden heap / libc / dynamic ObjC / block runtime symbols anywhere in archive
    local all_syms
    all_syms="$("$NM_BIN" "$target_archive" | awk 'NF >= 2 && $0 !~ /:$/ { print $NF }')"
    if grep -qE "^_?(malloc|free|calloc|realloc|objc_msgSend|objc_msg_lookup|__objc_exec_class|_OBJC_|_NSConcrete|_Block_)" <<< "$all_syms"; then
        echo "[FAIL] Archive $target_archive contains forbidden heap or dynamic ObjC/block symbol!"
        printf '%s\n' "$all_syms"
        return 1
    fi

    # 4. Compare normalized exported defined symbols against committed golden
    local actual_defined expected_defined
    actual_defined="$(
        LC_ALL=C "$NM_BIN" -g --defined-only "$target_archive" \
            | awk 'NF >= 3 && $0 !~ /:$/ { print $(NF-1) " " $NF }' \
            | LC_ALL=C sort
    )"
    expected_defined="$(
        awk '!/^[[:space:]]*($|#)/ { print $1 " " $2 }' "$target_golden" \
            | LC_ALL=C sort
    )"

    if [ "$actual_defined" != "$expected_defined" ]; then
        echo "[FAIL] Exported symbol surface of $target_archive drifted from $target_golden!"
        echo "--- Expected ---"
        printf '%s\n' "$expected_defined"
        echo "--- Actual ---"
        printf '%s\n' "$actual_defined"
        return 1
    fi

    return 0
}

# Primary gate check on build/libveriobjc_rt.a
audit_archive_against_golden "$ARCHIVE_PATH" "$GOLDEN_FILE" "$RT_SRC_FILE"
echo "[PASS] libveriobjc_rt.a matches $GOLDEN_FILE (ABI_VERSION matched, 0 undefined symbols, 0 forbidden symbols)."

# Built-in negative self-tests (fail-closed verification of the gate itself)
if [ -n "$CLANG_BIN" ]; then
    TMP_DIR="$(mktemp -d /tmp/veriobjc_rtsym_audit_XXXXXX)"
    trap 'rm -rf "$TMP_DIR"' EXIT

    # Self-test 1: unexpected exported global symbol must be rejected
    cat > "$TMP_DIR/rogue_export.c" << 'EOF'
#include <stdint.h>
const uint32_t veriobjc_rt_abi_version = 2u;
const uint32_t __veriobjc_rogue_export = 42u;
EOF
    "$CLANG_BIN" -ffreestanding -mno-sse -c "$TMP_DIR/rogue_export.c" -o "$TMP_DIR/rogue_export.o"
    "$AR_BIN" rcs "$TMP_DIR/libbad_export.a" "$TMP_DIR/rogue_export.o"
    if audit_archive_against_golden "$TMP_DIR/libbad_export.a" "$GOLDEN_FILE" "$RT_SRC_FILE" >/dev/null 2>&1; then
        echo "[FAIL] Negative self-test 1 failed: unapproved exported symbol escaped check_rt_symbols.sh!"
        exit 1
    fi

    # Self-test 2: undefined external malloc symbol must be rejected
    cat > "$TMP_DIR/bad_malloc.c" << 'EOF'
#include <stddef.h>
#include <stdint.h>
extern void *malloc(size_t n);
const uint32_t veriobjc_rt_abi_version = 2u;
void *__veriobjc_bad_helper(void) { return malloc(8u); }
EOF
    "$CLANG_BIN" -ffreestanding -mno-sse -c "$TMP_DIR/bad_malloc.c" -o "$TMP_DIR/bad_malloc.o"
    "$AR_BIN" rcs "$TMP_DIR/libbad_malloc.a" "$TMP_DIR/bad_malloc.o"
    if audit_archive_against_golden "$TMP_DIR/libbad_malloc.a" "$GOLDEN_FILE" "$RT_SRC_FILE" >/dev/null 2>&1; then
        echo "[FAIL] Negative self-test 2 failed: undefined malloc reference escaped check_rt_symbols.sh!"
        exit 1
    fi

    # Self-test 3: forbidden objc_msgSend symbol must be rejected
    cat > "$TMP_DIR/bad_msgsend.c" << 'EOF'
#include <stdint.h>
const uint32_t veriobjc_rt_abi_version = 2u;
void objc_msgSend(void) {}
EOF
    "$CLANG_BIN" -ffreestanding -mno-sse -c "$TMP_DIR/bad_msgsend.c" -o "$TMP_DIR/bad_msgsend.o"
    "$AR_BIN" rcs "$TMP_DIR/libbad_msgsend.a" "$TMP_DIR/bad_msgsend.o"
    if audit_archive_against_golden "$TMP_DIR/libbad_msgsend.a" "$GOLDEN_FILE" "$RT_SRC_FILE" >/dev/null 2>&1; then
        echo "[FAIL] Negative self-test 3 failed: forbidden objc_msgSend symbol escaped check_rt_symbols.sh!"
        exit 1
    fi

    # Self-test 4: ABI version drift without golden update must be rejected
    sed 's/ABI_VERSION: 2/ABI_VERSION: 99/' "$GOLDEN_FILE" > "$TMP_DIR/bad_ver.symbols"
    if audit_archive_against_golden "$ARCHIVE_PATH" "$TMP_DIR/bad_ver.symbols" "$RT_SRC_FILE" >/dev/null 2>&1; then
        echo "[FAIL] Negative self-test 4 failed: ABI_VERSION mismatch escaped check_rt_symbols.sh!"
        exit 1
    fi

    echo "[PASS] Negative self-tests 1–4 verified (rogue export, undefined malloc, objc_msgSend, and ABI_VERSION drift rejected)."
fi

# 5. CI Toolchain Portability Guard: apt.llvm.org on Ubuntu CI installs versioned binaries
#    (llvm-objdump-23, llvm-nm-23, etc.) without unversioned /usr/bin/llvm-* symlinks.
#    Reject bare unversioned llvm-* invocations in tests/**/*.sh even on dev machines with symlinks.
audit_test_scripts_llvm_portability() {
    local scan_dir="$1"
    local sh_file
    while IFS= read -r -d '' sh_file; do
        if awk '
            /^[[:space:]]*#/ { next }
            /^[[:space:]]*(echo|printf)[[:space:]]/ { next }
            /^[[:space:]]*for[[:space:]]+[A-Za-z_][A-Za-z0-9_]*[[:space:]]+in[[:space:]]/ { next }
            /(^|[[:space:]$(\x60;|&!])llvm-(objdump|nm|ar|ranlib|cov|profdata|config|readelf|readobj|strip|symbolizer)([[:space:]")`\x27;|]|$)/ {
                printf "%s:%d: %s\n", FILENAME, FNR, $0
                bad = 1
            }
            END { exit(bad ? 0 : 1) }
        ' "$sh_file"; then
            echo "[FAIL] Bare unversioned llvm-* tool invocation in $sh_file (use versioned *-23 with portable fallback for Ubuntu apt.llvm.org CI)!"
            return 1
        fi
    done < <(find "$scan_dir" -type f -name '*.sh' -print0)
    return 0
}

audit_test_scripts_llvm_portability "$REPO_ROOT/tests"
TMP_LINT_DIR="$(mktemp -d /tmp/veriobjc_llvm_lint_XXXXXX)"
printf '#!/usr/bin/env bash\nOUT=$(%s-%s -d foo.o)\n' "llvm" "objdump" > "$TMP_LINT_DIR/bad_unversioned.sh"
if audit_test_scripts_llvm_portability "$TMP_LINT_DIR" >/dev/null 2>&1; then
    rm -rf "$TMP_LINT_DIR"
    echo "[FAIL] Negative self-test 5 failed: bare 'llvm-objdump' in shell script escaped portability guard!"
    exit 1
fi
rm -rf "$TMP_LINT_DIR"
echo "[PASS] Test script LLVM tool portability verified across tests/**/*.sh (self-test 5 caught bare llvm-objdump)."

echo "=== All Task 7d.4 Runtime ABI & Symbol Freeze Checks Passed! ==="
exit 0
