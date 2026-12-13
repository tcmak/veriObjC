// false_sharing_bench.m — Block 7b Measured Example #3 (Task 7e.2 + Task 7f.7 Hardened)
// Provenance: Savine, *Modern Computational Finance* (Wiley 2019) Ch. 3.5 parallel
//   partitioned-counter false-sharing postmortem (100% VeriObjC-native; zero external code).
//
// Task 7f.7 Hardening:
//   - Runs all 4 lanes CONCURRENTLY on 4 separate POSIX threads released together per trial
//     via `rt_bench_run_contended_lanes` spin-barrier epochs (genuinely overlapping MESI
//     cache-line invalidations on unpadded 32B `counts[4]` vs isolated 64B `PaddedCounterSlot`).
//   - Enforces >= 1,000 samples for p99 (`--samples-10k` collects 10,000 samples for p99 + p99.9).
//   - Derives grounded budgets from measured baseline + stated noise band (`rt_latency_derive_cpu_budget`)
//     and self-checks that an injected regression fails closed (`RT_LATENCY_GATE_P50_EXCEEDED`).

#include "veriobjc_runtime.h"
#include <stdio.h>
#include <string.h>
#include <vstd/pad.h>
#include <host/bench_harness.h>
#include <host/latency_gate.h>

#define FS_WORKERS          4u
#define FS_ITERS            1024u
#define FS_DEFAULT_SAMPLES  RT_BENCH_MIN_SAMPLES_P99
#define FS_FULL_SAMPLES     RT_BENCH_MIN_SAMPLES_P999

// Unpadded baseline (deliberately NOT marked `veriobjc_partitioned`, since the plugin
// rejects unpadded `@partitioned` structs at compile time per VOBJC-MEM-030)
struct unpadded_counter_lanes {
    uint64_t counts[FS_WORKERS];
};

// Statically verified 64B cache-line-isolated partitioned table (`VOBJC-MEM-030`)
vcacheline_slot_def(PaddedCounterSlot, uint64_t);
typedef struct veriobjc_partitioned PaddedCounterTable {
    PaddedCounterSlot lanes[FS_WORKERS];
} PaddedCounterTable;

veriObjC(steady_begin);

veriObjC(nolatency)
static void worker_step_unpadded_lane(uint32_t lane_id, uint32_t iters, void *shared_table) {
    struct unpadded_counter_lanes *tbl = (struct unpadded_counter_lanes *)shared_table;
    uint32_t w = lane_id & 3u;
    uint64_t cur = __atomic_load_n(&tbl->counts[w], __ATOMIC_RELAXED);
    for (uint32_t i = 0u; i < iters; ++i) {
        cur += (uint64_t)(i + w + 1u);
        __atomic_store_n(&tbl->counts[w], cur, __ATOMIC_RELAXED);
    }
}

veriObjC(nolatency)
static void worker_step_padded_lane(uint32_t lane_id, uint32_t iters, void *shared_table) {
    PaddedCounterTable *tbl = (PaddedCounterTable *)shared_table;
    uint32_t w = lane_id & 3u;
    uint64_t cur = __atomic_load_n(&tbl->lanes[w].value, __ATOMIC_RELAXED);
    for (uint32_t i = 0u; i < iters; ++i) {
        cur += (uint64_t)(i + w + 1u);
        __atomic_store_n(&tbl->lanes[w].value, cur, __ATOMIC_RELAXED);
    }
}

veriObjC(steady_end);

veriObjC(cold, effect_io, effect_blocking)
int run_false_sharing_bench_samples(
    uint32_t sample_count,
    bool require_p999,
    char *out_unpadded_line,
    size_t unpadded_cap,
    char *out_padded_line,
    size_t padded_cap
) {
    if (sample_count < RT_BENCH_MIN_SAMPLES_P99 || sample_count > FS_FULL_SAMPLES) {
        return 1;
    }
    static PaddedCounterTable padded_tbl valign_cacheline;
    static struct unpadded_counter_lanes unpadded_tbl veriObjC(aligned(64));
    static uint64_t unpadded_samples[FS_FULL_SAMPLES];
    static uint64_t padded_samples[FS_FULL_SAMPLES];

    if (!vpad_is_cacheline_aligned(&padded_tbl.lanes[0]) ||
        !vpad_is_cacheline_aligned(&padded_tbl.lanes[1])) {
        return 1;
    }

    __builtin_memset(&unpadded_tbl, 0, sizeof(unpadded_tbl));
    __builtin_memset(&padded_tbl, 0, sizeof(padded_tbl));

    if (!rt_bench_run_contended_lanes(
            FS_WORKERS, FS_ITERS, sample_count,
            worker_step_unpadded_lane, &unpadded_tbl, unpadded_samples)) {
        return 2;
    }
    if (!rt_bench_run_contended_lanes(
            FS_WORKERS, FS_ITERS, sample_count,
            worker_step_padded_lane, &padded_tbl, padded_samples)) {
        return 2;
    }

    uint64_t sum_u = unpadded_tbl.counts[0] + unpadded_tbl.counts[1] +
                     unpadded_tbl.counts[2] + unpadded_tbl.counts[3];
    uint64_t sum_p = padded_tbl.lanes[0].value + padded_tbl.lanes[1].value +
                     padded_tbl.lanes[2].value + padded_tbl.lanes[3].value;
    if (sum_u != sum_p || sum_p == 0ULL) {
        return 3;
    }

    struct rt_bench_stats st_u;
    struct rt_bench_stats st_p;
    if (!rt_bench_compute_cpu_stats(unpadded_samples, sample_count, 1ULL, require_p999, &st_u) ||
        !rt_bench_compute_cpu_stats(padded_samples, sample_count, 1ULL, require_p999, &st_p)) {
        return 4;
    }

    struct rt_bench_cpu_record rec_u = {
        .bench_id       = "lowlatency_7b_false_sharing_unpadded_v1",
        .lane_count     = FS_WORKERS,
        .work_units     = FS_ITERS,
        .cited_baseline = "unpadded_4thread_shared_64b",
        .sample_count   = sample_count,
        .has_p999       = require_p999,
        .stats          = st_u
    };
    struct rt_bench_cpu_record rec_p = {
        .bench_id       = "lowlatency_7b_false_sharing_padded_64b_v1",
        .lane_count     = FS_WORKERS,
        .work_units     = FS_ITERS,
        .cited_baseline = "unpadded_4thread_shared_64b",
        .sample_count   = sample_count,
        .has_p999       = require_p999,
        .stats          = st_p
    };

    if (!rt_bench_format_cpu_line(&rec_u, out_unpadded_line, unpadded_cap) ||
        !rt_bench_format_cpu_line(&rec_p, out_padded_line, padded_cap)) {
        return 5;
    }

    // Measurement-derived budget (+25% stated noise band) + injected-regression self-check
    struct rt_latency_cpu_budget budget_p;
    if (!rt_latency_derive_cpu_budget(&rec_p, 25u, 32ULL, &budget_p)) {
        return 6;
    }
    struct rt_latency_gate_report gate_rep;
    if (rt_latency_gate_check_cpu(&budget_p, &rec_p, "7f.7-v1", &gate_rep) != RT_LATENCY_GATE_OK) {
        return 7;
    }
    struct rt_bench_cpu_record injected_reg = rec_p;
    injected_reg.stats.p50_cycles = budget_p.max_p50_cycles + 1ULL;
    if (injected_reg.stats.p99_cycles < injected_reg.stats.p50_cycles) {
        injected_reg.stats.p99_cycles = injected_reg.stats.p50_cycles;
    }
    if (require_p999 && injected_reg.stats.p999_cycles < injected_reg.stats.p99_cycles) {
        injected_reg.stats.p999_cycles = injected_reg.stats.p99_cycles;
    }
    if (injected_reg.stats.max_cycles < injected_reg.stats.p99_cycles ||
        (require_p999 && injected_reg.stats.max_cycles < injected_reg.stats.p999_cycles)) {
        injected_reg.stats.max_cycles = require_p999
            ? injected_reg.stats.p999_cycles
            : injected_reg.stats.p99_cycles;
    }
    if (rt_latency_gate_check_cpu(&budget_p, &injected_reg, "7f.7-injected", &gate_rep) !=
        RT_LATENCY_GATE_P50_EXCEEDED) {
        return 8;
    }
    return 0;
}

veriObjC(cold, effect_io, effect_blocking)
int run_false_sharing_bench_gate(
    char *out_unpadded_line,
    size_t unpadded_cap,
    char *out_padded_line,
    size_t padded_cap
) {
    return run_false_sharing_bench_samples(
        FS_DEFAULT_SAMPLES, false, out_unpadded_line, unpadded_cap, out_padded_line, padded_cap
    );
}

#ifdef VERIOBJC_EXAMPLE_MAIN
veriObjC(cold, effect_io, effect_blocking)
int main(int argc, char **argv) {
    bool full_10k = false;
    bool print_rec = false;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--samples-10k") == 0) {
            full_10k = true;
        } else if (strcmp(argv[i], "--print-record") == 0) {
            print_rec = true;
        }
    }
    static char line_u[384];
    static char line_p[384];
    uint32_t samples = full_10k ? FS_FULL_SAMPLES : FS_DEFAULT_SAMPLES;
    int rc = run_false_sharing_bench_samples(
        samples, full_10k, line_u, sizeof(line_u), line_p, sizeof(line_p)
    );
    if (rc == 0 && print_rec) {
        printf("%s\n%s\n", line_u, line_p);
    }
    return rc;
}
#endif
