// false_sharing_bench.m — Block 7b Measured Example #3 (exercises Task 7e.2 + Tasks 4.1/4.3)
// Provenance: Savine, *Modern Computational Finance* (Wiley 2019) Ch. 3.5 parallel
//   partitioned-counter false-sharing postmortem (100% VeriObjC-native; zero external code).

#include "veriobjc_runtime.h"
#include <vstd/pad.h>
#include <host/bench_harness.h>
#include <host/latency_gate.h>

#define FS_WORKERS     4u
#define FS_ITERS       8192u
#define FS_BENCH_TRIALS 16u

// Unpadded baseline (deliberately NOT marked `veriobjc_partitioned`, since the plugin
// rejects unpadded `@partitioned` structs at compile time per VOBJC-MEM-030)
struct unpadded_counter_lanes {
    volatile uint64_t counts[FS_WORKERS];
};

// Statically verified 64B cache-line-isolated partitioned table (`VOBJC-MEM-030`)
vcacheline_slot_def(PaddedCounterSlot, volatile uint64_t);
typedef struct veriobjc_partitioned PaddedCounterTable {
    PaddedCounterSlot lanes[FS_WORKERS];
} PaddedCounterTable;

veriobjc_nolatency
static uint64_t step_unpadded_lanes(struct unpadded_counter_lanes *tbl, uint32_t iters) {
    for (uint32_t i = 0u; i < iters; ++i) {
        for (uint32_t w = 0u; w < FS_WORKERS; ++w) {
            tbl->counts[w] = tbl->counts[w] + (uint64_t)(i + w + 1u);
        }
    }
    return tbl->counts[0] + tbl->counts[1] + tbl->counts[2] + tbl->counts[3];
}

veriobjc_nolatency
static uint64_t step_padded_lanes(PaddedCounterTable *tbl, uint32_t iters) {
    for (uint32_t i = 0u; i < iters; ++i) {
        for (uint32_t w = 0u; w < FS_WORKERS; ++w) {
            tbl->lanes[w].value = tbl->lanes[w].value + (uint64_t)(i + w + 1u);
        }
    }
    return tbl->lanes[0].value + tbl->lanes[1].value + tbl->lanes[2].value + tbl->lanes[3].value;
}

veriobjc_cold veriobjc_effect_io
int run_false_sharing_bench_gate(char *out_unpadded_line, size_t unpadded_cap,
                                 char *out_padded_line, size_t padded_cap) {
    static PaddedCounterTable padded_tbl valign_cacheline;
    static struct unpadded_counter_lanes unpadded_tbl __attribute__((aligned(64)));

    if (!vpad_is_cacheline_aligned(&padded_tbl.lanes[0]) ||
        !vpad_is_cacheline_aligned(&padded_tbl.lanes[1])) {
        return 1;
    }

    uint64_t unpadded_samples[FS_BENCH_TRIALS];
    uint64_t padded_samples[FS_BENCH_TRIALS];
    uint64_t sum_u = 0ULL;
    uint64_t sum_p = 0ULL;

    for (uint32_t t = 0u; t < FS_BENCH_TRIALS; ++t) {
        __builtin_memset(&unpadded_tbl, 0, sizeof(unpadded_tbl));
        uint64_t c0 = rt_bench_read_cycles();
        sum_u = step_unpadded_lanes(&unpadded_tbl, FS_ITERS);
        uint64_t c1 = rt_bench_read_cycles();
        unpadded_samples[t] = (c1 > c0) ? (c1 - c0) : 1ULL;

        __builtin_memset(&padded_tbl, 0, sizeof(padded_tbl));
        uint64_t p0 = rt_bench_read_cycles();
        sum_p = step_padded_lanes(&padded_tbl, FS_ITERS);
        uint64_t p1 = rt_bench_read_cycles();
        padded_samples[t] = (p1 > p0) ? (p1 - p0) : 1ULL;
    }

    if (sum_u != sum_p || sum_p == 0ULL) {
        return 2;
    }

    struct rt_bench_stats st_u;
    struct rt_bench_stats st_p;
    if (!rt_bench_compute_stats(unpadded_samples, FS_BENCH_TRIALS, 1ULL, &st_u) ||
        !rt_bench_compute_stats(padded_samples, FS_BENCH_TRIALS, 1ULL, &st_p)) {
        return 3;
    }

    struct rt_bench_m6_record rec_u = {
        .bench_id          = "lowlatency_7b_false_sharing_unpadded_v1",
        .shape_m           = FS_WORKERS,
        .shape_n           = 1u,
        .shape_k           = FS_ITERS,
        .cited_baseline    = "unpadded_4lane_u64",
        .dollar_norm_cents = 100u,
        .kernel_tier       = RT_BENCH_TIER_CORE,
        .dsp_mode          = RT_BENCH_DSP_ZERO,
        .stats             = st_u
    };
    struct rt_bench_m6_record rec_p = {
        .bench_id          = "lowlatency_7b_false_sharing_padded_64b_v1",
        .shape_m           = FS_WORKERS,
        .shape_n           = 1u,
        .shape_k           = FS_ITERS,
        .cited_baseline    = "unpadded_4lane_u64",
        .dollar_norm_cents = 100u,
        .kernel_tier       = RT_BENCH_TIER_CORE,
        .dsp_mode          = RT_BENCH_DSP_ZERO,
        .stats             = st_p
    };

    if (!rt_bench_format_m6_line(&rec_u, out_unpadded_line, unpadded_cap) ||
        !rt_bench_format_m6_line(&rec_p, out_padded_line, padded_cap)) {
        return 4;
    }

    struct rt_latency_budget budget_p = {
        .bench_id            = "lowlatency_7b_false_sharing_padded_64b_v1",
        .max_p50_cycles      = 50000000ULL,
        .max_p99_cycles      = 100000000ULL,
        .max_p999_cycles     = 150000000ULL,
        .max_teardown_cycles = 10000ULL,
        .noise_band_cycles   = 50000ULL
    };
    struct rt_latency_gate_report gate_rep;
    if (rt_latency_gate_check(&budget_p, &rec_p, "7b.3-v1", &gate_rep) != RT_LATENCY_GATE_OK) {
        return 5;
    }
    return 0;
}

#ifdef VERIOBJC_EXAMPLE_MAIN
veriobjc_cold veriobjc_effect_io
int main(void) {
    char line_u[256];
    char line_p[256];
    return run_false_sharing_bench_gate(line_u, sizeof(line_u), line_p, sizeof(line_p));
}
#endif
