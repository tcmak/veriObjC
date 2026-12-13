#!/usr/bin/env bash
# Task 9.3.3 (brought forward in Task 7f.9) — ThreadSanitizer Concurrency CI Gate
#
# Compiles and executes VeriObjC's lock-free multi-threaded concurrency substrates
# under `clang-23 -fsanitize=thread -O1 -g -fno-omit-frame-pointer -Werror`:
#   1. Negative self-test: proves `-fsanitize=thread` catches an intentional 2-thread
#      unsynchronized shared-counter data race fail-closed (`exit 66` + `data race`).
#   2. `tests/integration/tsan_batch_partition_harness.c`: 40-trial 2-thread SPSC
#      `<vstd/batch.h>` + `<host/batch_worker.h>` roundtrip AND 100-run 4-thread
#      `<vstd/partition.h>` + `<vstd/pad.h>` disjoint-arena / 64B-slot determinism.
#   3. `examples/lowlatency/false_sharing_bench.m` AND
#      `examples/lowlatency/parallel_partitioned_determinism.m` compiled WITH
#      `libVeriObjCPlugin.so` (`veriobjc-check` + `-fpass-plugin`) + `-fsanitize=thread`,
#      exercising `rt_bench_run_contended_lanes` 4-thread spin-barrier epochs!
#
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

CLANG_BIN="${VERIOBJC_CLANG:-clang-23}"
if ! command -v "$CLANG_BIN" >/dev/null 2>&1; then
    CLANG_BIN="clang"
fi

if [ ! -f "$PLUGIN_PATH" ]; then
    echo "[FAIL] Missing plugin shared library: $PLUGIN_PATH" >&2
    exit 1
fi

echo "=== VeriObjC Task 9.3.3 ThreadSanitizer Concurrency Verification Gate ==="
echo "Compiler:  $CLANG_BIN"
echo "Plugin:    $PLUGIN_PATH"
echo "Repo Root: $REPO_ROOT"

TMP_DIR="$(mktemp -d /tmp/veriobjc_tsan_XXXXXX)"
trap 'rm -rf "$TMP_DIR"' EXIT

export TSAN_OPTIONS="halt_on_error=1:second_deadlock_stack=1:exitcode=66"

# Helper that transparently retries under `setarch -R` if the host kernel uses
# 32-bit mmap ASLR entropy (`ThreadSanitizer: unexpected memory mapping` on Ubuntu 24.04).
run_tsan_binary() {
    local bin="$1"
    shift
    local out_file="$TMP_DIR/tsan_run.log"
    set +e
    "$bin" "$@" >"$out_file" 2>&1
    local rc=$?
    if [ $rc -ne 0 ] && grep -q "unexpected memory mapping" "$out_file" && command -v setarch >/dev/null 2>&1; then
        setarch "$(uname -m)" -R "$bin" "$@" >"$out_file" 2>&1
        rc=$?
    fi
    set -e
    LAST_TSAN_RC=$rc
    LAST_TSAN_LOG="$(cat "$out_file")"
}

TSAN_CFLAGS=(
    -std=gnu23
    -fsanitize=thread
    -O1
    -g
    -fno-omit-frame-pointer
    -Wall
    -Wextra
    -Werror
)

INC_FLAGS=(
    -I"$REPO_ROOT/examples/lowlatency"
    -I"$REPO_ROOT/rt/include"
    -I"$REPO_ROOT/vstd/include"
    -I"$REPO_ROOT/sys0/include"
    -I"$REPO_ROOT/hw/include"
    -I"$REPO_ROOT/host/include"
)

# 0. Compile freestanding runtime sources WITH `-fsanitize=thread` so TSan tracks all rt/ accesses
"$CLANG_BIN" "${TSAN_CFLAGS[@]}" "${INC_FLAGS[@]}" \
    -c "$REPO_ROOT/rt/src/veriobjc_runtime.c" -o "$TMP_DIR/veriobjc_runtime_tsan.o"
"$CLANG_BIN" "${TSAN_CFLAGS[@]}" -fno-builtin "${INC_FLAGS[@]}" \
    -c "$REPO_ROOT/rt/src/veriobjc_mem.c" -o "$TMP_DIR/veriobjc_mem_tsan.o"

# 1. Negative Self-Test: intentional 2-thread unsynchronized shared write MUST be caught by TSan!
cat > "$TMP_DIR/tsan_negative_race.c" <<'EOF'
#include <pthread.h>
#include <stdint.h>

static uint64_t g_racy_counter = 0ULL;

static void *racy_worker(void *arg) {
    (void)arg;
    for (uint32_t i = 0u; i < 4096u; ++i) {
        g_racy_counter++;
    }
    return NULL;
}

int main(void) {
    pthread_t t0, t1;
    if (pthread_create(&t0, NULL, racy_worker, NULL) != 0) return 1;
    if (pthread_create(&t1, NULL, racy_worker, NULL) != 0) return 1;
    pthread_join(t0, NULL);
    pthread_join(t1, NULL);
    return (g_racy_counter == 0ULL) ? 2 : 0;
}
EOF

"$CLANG_BIN" "${TSAN_CFLAGS[@]}" "$TMP_DIR/tsan_negative_race.c" -lpthread \
    -o "$TMP_DIR/tsan_negative_race"
LAST_TSAN_RC=0
LAST_TSAN_LOG=""
run_tsan_binary "$TMP_DIR/tsan_negative_race"
if [ "$LAST_TSAN_RC" -ne 66 ] || ! grep -q "ThreadSanitizer: data race" <<< "$LAST_TSAN_LOG"; then
    echo "[FAIL] TSan negative self-test failed to detect an intentional 2-thread data race (rc=$LAST_TSAN_RC)!" >&2
    echo "$LAST_TSAN_LOG" >&2
    exit 1
fi
echo "[PASS] Self-test passed: ThreadSanitizer caught intentional 2-thread data race (exitcode=66)."

# 2. `<vstd/batch.h>` (2-thread SPSC exchange) + `<vstd/partition.h>` (4-thread disjoint arenas/slots)
"$CLANG_BIN" "${TSAN_CFLAGS[@]}" "${INC_FLAGS[@]}" \
    "$REPO_ROOT/tests/integration/tsan_batch_partition_harness.c" \
    "$TMP_DIR/veriobjc_runtime_tsan.o" \
    "$TMP_DIR/veriobjc_mem_tsan.o" \
    -lpthread -o "$TMP_DIR/tsan_batch_partition_harness"

run_tsan_binary "$TMP_DIR/tsan_batch_partition_harness"
if [ "$LAST_TSAN_RC" -ne 0 ] || grep -q "ThreadSanitizer:" <<< "$LAST_TSAN_LOG"; then
    echo "[FAIL] tsan_batch_partition_harness reported failure or TSan race (rc=$LAST_TSAN_RC)!" >&2
    echo "$LAST_TSAN_LOG" >&2
    exit 1
fi
echo "[PASS] <vstd/batch.h> (40x32 2-thread SPSC) & <vstd/partition.h> (100x4-thread parallel determinism): 0 TSan races."

# 3. Objective-C Multi-Threaded Examples (`false_sharing_bench.m` & `parallel_partitioned_determinism.m`)
#    compiled WITH `veriobjc-check` + `-fpass-plugin` + `-fsanitize=thread`!
for ex_rel in \
    "examples/lowlatency/false_sharing_bench.m" \
    "examples/lowlatency/parallel_partitioned_determinism.m"; do
    ex_base="$(basename "$ex_rel" .m)"
    ex_bin="$TMP_DIR/${ex_base}_tsan"
    "$CLANG_BIN" "${TSAN_CFLAGS[@]}" -Wno-objc-root-class -fblocks \
        -DVERIOBJC_EXAMPLE_MAIN=1 \
        -Xclang -load -Xclang "$PLUGIN_PATH" \
        -Xclang -add-plugin -Xclang veriobjc-check \
        -fpass-plugin="$PLUGIN_PATH" \
        "${INC_FLAGS[@]}" \
        "$REPO_ROOT/$ex_rel" \
        "$TMP_DIR/veriobjc_runtime_tsan.o" \
        "$TMP_DIR/veriobjc_mem_tsan.o" \
        -lpthread -o "$ex_bin"

    run_tsan_binary "$ex_bin"
    if [ "$LAST_TSAN_RC" -ne 0 ] || grep -q "ThreadSanitizer:" <<< "$LAST_TSAN_LOG"; then
        echo "[FAIL] $ex_rel failed or triggered ThreadSanitizer (rc=$LAST_TSAN_RC)!" >&2
        echo "$LAST_TSAN_LOG" >&2
        exit 1
    fi
    echo "[PASS] $ex_rel (4-thread spin-barrier rt_bench_run_contended_lanes, 1000 epochs): 0 TSan races."
done

echo "=== All Task 9.3.3 ThreadSanitizer Concurrency & Self-Tests Passed! ==="
