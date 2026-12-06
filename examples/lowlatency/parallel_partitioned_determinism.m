// parallel_partitioned_determinism.m — Block 7b Measured Example #6 (exercises Task 7e.5)
// Provenance: Savine, *Modern Computational Finance* (Wiley 2019) Ch. 7 skip-ahead
//   partitioned simulation & disjoint per-worker arenas (100% VeriObjC-native; zero external code).

#include "veriobjc_runtime.h"
#include <sys0/mem.h>
#include <vstd/partition.h>
#include <host/bench_harness.h>
#include <host/latency_gate.h>

#define PPD_WORKERS   4u
#define PPD_PATHS     512u
#define PPD_TRIALS    16u
#define PPD_VOBJ_TAG  0x5044u

struct __attribute__((annotate("objc_flat"))) ppd_lane_result {
    uint64_t payoff_sum;
    uint64_t digest_xor;
    uint32_t paths_done;
    uint32_t peak_arena_bytes;
};

_Static_assert(sizeof(struct ppd_lane_result) == 24u,
               "ppd_lane_result must have zero implicit padding");

vpartition_table_def(PpdPartitionTable4, struct ppd_lane_result, PPD_WORKERS);

veriobjc_nolatency
static void execute_partitioned_worker_lane(
    uint64_t seed,
    uint32_t total_paths,
    uint32_t worker_id,
    uint8_t *disjoint_arena_mem,
    size_t arena_bytes,
    PpdPartitionTable4 *out_table
) {
    struct veriobjc_stack arena;
    veriobjc_stack_init(&arena, disjoint_arena_mem, arena_bytes);

    struct vpartition_slice sl;
    if (vpartition_compute_slice(total_paths, PPD_WORKERS, worker_id, &sl) != VPARTITION_OK) {
        return;
    }

    uint64_t sum = 0ULL;
    uint64_t xdig = 0ULL;
    uint32_t peak = 0u;

    for (uint32_t i = 0u; i < sl.item_count; ++i) {
        VERIOBJC_SCOPED_STACK(&arena);
        uint64_t *scratch = (uint64_t *)veriobjc_stack_alloc(&arena, 2u * sizeof(uint64_t));
        if (scratch) {
            uint64_t g = (uint64_t)(sl.start_index + i);
            scratch[0] = vdet_rng_at(seed, g * 2ULL);
            scratch[1] = vdet_rng_at(seed, g * 2ULL + 1ULL);
            uint64_t payoff = (scratch[0] & 0x3FFFULL) + (scratch[1] & 0x3FFFULL);
            sum += payoff;
            xdig ^= (payoff << (g & 15ULL)) ^ g;
            uint32_t used = (uint32_t)veriobjc_stack_used(&arena);
            if (used > peak) {
                peak = used;
            }
        }
    }

    uint32_t w = worker_id & 3u;
    out_table->lanes[w].value.payoff_sum       = sum;
    out_table->lanes[w].value.digest_xor       = xdig;
    out_table->lanes[w].value.paths_done       = sl.item_count;
    out_table->lanes[w].value.peak_arena_bytes = peak;
}

// Pure serial reference over `[0, total_paths)` on a single arena (zero partitioning)
veriobjc_nolatency
static uint64_t execute_unpartitioned_serial_sum(uint64_t seed, uint32_t total_paths) {
    uint64_t sum = 0ULL;
    for (uint32_t g = 0u; g < total_paths; ++g) {
        uint64_t r0 = vdet_rng_at(seed, (uint64_t)g * 2ULL);
        uint64_t r1 = vdet_rng_at(seed, (uint64_t)g * 2ULL + 1ULL);
        sum += (r0 & 0x3FFFULL) + (r1 & 0x3FFFULL);
    }
    return sum;
}

veriobjc_cold veriobjc_effect_io
int run_parallel_partitioned_determinism_gate(char *out_m6_line, size_t line_cap) {
    static uint8_t worker_arenas[PPD_WORKERS][256] __attribute__((aligned(64)));
    static PpdPartitionTable4 tbl_forward valign_cacheline;
    static PpdPartitionTable4 tbl_permuted valign_cacheline;

    const uint64_t seed = 0x517CC1B727220A95ULL;
    const uint32_t perm[4] = { 2u, 0u, 3u, 1u };

    uint64_t samples[PPD_TRIALS];
    for (uint32_t t = 0u; t < PPD_TRIALS; ++t) {
        __builtin_memset(&tbl_forward, 0, sizeof(tbl_forward));
        uint64_t c0 = rt_bench_read_cycles();
        for (uint32_t w = 0u; w < PPD_WORKERS; ++w) {
            execute_partitioned_worker_lane(
                seed, PPD_PATHS, w, worker_arenas[w], sizeof(worker_arenas[w]), &tbl_forward);
        }
        uint64_t c1 = rt_bench_read_cycles();
        samples[t] = (c1 > c0) ? (c1 - c0) : 1ULL;
    }

    // Execute lanes in scrambled scheduling order (2, 0, 3, 1) -> VOBJ v1 bytes MUST be identical
    __builtin_memset(&tbl_permuted, 0, sizeof(tbl_permuted));
    for (uint32_t k = 0u; k < PPD_WORKERS; ++k) {
        uint32_t w = perm[k];
        execute_partitioned_worker_lane(
            seed, PPD_PATHS, w, worker_arenas[w], sizeof(worker_arenas[w]), &tbl_permuted);
    }

    struct ppd_lane_result packed_fwd[PPD_WORKERS];
    struct ppd_lane_result packed_perm[PPD_WORKERS];
    uint8_t vobj_fwd[256] __attribute__((aligned(8)));
    uint8_t vobj_perm[256] __attribute__((aligned(8)));
    size_t len_fwd = 0u;
    size_t len_perm = 0u;

    if (vpartition_serialize_vobj(&tbl_forward, packed_fwd, PPD_VOBJ_TAG, vobj_fwd, sizeof(vobj_fwd), &len_fwd) != VPARTITION_OK ||
        vpartition_serialize_vobj(&tbl_permuted, packed_perm, PPD_VOBJ_TAG, vobj_perm, sizeof(vobj_perm), &len_perm) != VPARTITION_OK) {
        return 1;
    }
    if (len_fwd != len_perm || sys0_memcmp(vobj_fwd, vobj_perm, len_fwd) != 0) {
        return 2;
    }

    // Partitioned sum across the 4 workers must equal the single-stream serial sum
    uint64_t part_sum = packed_fwd[0].payoff_sum + packed_fwd[1].payoff_sum +
                        packed_fwd[2].payoff_sum + packed_fwd[3].payoff_sum;
    uint64_t serial_sum = execute_unpartitioned_serial_sum(seed, PPD_PATHS);
    if (part_sum != serial_sum) {
        return 3;
    }

    struct rt_bench_stats st;
    if (!rt_bench_compute_stats(samples, PPD_TRIALS, 1ULL, &st)) {
        return 4;
    }
    struct rt_bench_m6_record rec = {
        .bench_id          = "lowlatency_7b_partitioned_4lane_512p_v1",
        .shape_m           = PPD_WORKERS,
        .shape_n           = 1u,
        .shape_k           = PPD_PATHS,
        .cited_baseline    = "serial_splitmix64_512p",
        .dollar_norm_cents = 100u,
        .kernel_tier       = RT_BENCH_TIER_CORE,
        .dsp_mode          = RT_BENCH_DSP_ZERO,
        .stats             = st
    };
    if (!rt_bench_format_m6_line(&rec, out_m6_line, line_cap)) {
        return 5;
    }

    struct rt_latency_budget budget = {
        .bench_id            = "lowlatency_7b_partitioned_4lane_512p_v1",
        .max_p50_cycles      = 25000000ULL,
        .max_p99_cycles      = 50000000ULL,
        .max_p999_cycles     = 80000000ULL,
        .max_teardown_cycles = 10000ULL,
        .noise_band_cycles   = 50000ULL
    };
    struct rt_latency_gate_report gate_rep;
    if (rt_latency_gate_check(&budget, &rec, "7b.3-v1", &gate_rep) != RT_LATENCY_GATE_OK) {
        return 6;
    }
    return 0;
}

#ifdef VERIOBJC_EXAMPLE_MAIN
veriobjc_cold veriobjc_effect_io
int main(void) {
    char m6_line[256];
    return run_parallel_partitioned_determinism_gate(m6_line, sizeof(m6_line));
}
#endif
