// parallel_partitioned_determinism.m — Block 7b Measured Example #6 (Task 7e.5 + Task 7f.7 Hardened)
// Provenance: Savine, *Modern Computational Finance* (Wiley 2019) Ch. 7 skip-ahead
//   partitioned simulation & disjoint per-worker arenas (100% VeriObjC-native; zero external code).

#include "veriobjc_runtime.h"
#include <stdio.h>
#include <string.h>
#include <sys0/mem.h>
#include <vstd/partition.h>
#include <host/bench_harness.h>
#include <host/latency_gate.h>

#define PPD_WORKERS          4u
#define PPD_PATHS            512u
#define PPD_DEFAULT_SAMPLES  RT_BENCH_MIN_SAMPLES_P99
#define PPD_FULL_SAMPLES     RT_BENCH_MIN_SAMPLES_P999
#define PPD_VOBJ_TAG         0x5044u

struct veriObjC(flat) ppd_lane_result {
    uint64_t payoff_sum;
    uint64_t digest_xor;
    uint32_t paths_done;
    uint32_t peak_arena_bytes;
};

_Static_assert(sizeof(struct ppd_lane_result) == 24u,
               "ppd_lane_result must have zero implicit padding");

vpartition_table_def(PpdPartitionTable4, struct ppd_lane_result, PPD_WORKERS);

veriObjC(steady_begin);

veriObjC(nolatency)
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
veriObjC(nolatency)
static uint64_t execute_unpartitioned_serial_sum(uint64_t seed, uint32_t total_paths) {
    uint64_t sum = 0ULL;
    for (uint32_t g = 0u; g < total_paths; ++g) {
        uint64_t r0 = vdet_rng_at(seed, (uint64_t)g * 2ULL);
        uint64_t r1 = vdet_rng_at(seed, (uint64_t)g * 2ULL + 1ULL);
        sum += (r0 & 0x3FFFULL) + (r1 & 0x3FFFULL);
    }
    return sum;
}

veriObjC(steady_end);

struct ppd_contended_ctx {
    uint64_t            seed;
    uint32_t            total_paths;
    uint8_t           (*arenas)[256];
    PpdPartitionTable4 *table;
};

veriObjC(nolatency)
static void ppd_contended_worker_entry(uint32_t lane_id, uint32_t iters, void *shared_ctx) {
    (void)iters;
    struct ppd_contended_ctx *ctx = (struct ppd_contended_ctx *)shared_ctx;
    uint32_t w = lane_id & 3u;
    execute_partitioned_worker_lane(
        ctx->seed, ctx->total_paths, w, ctx->arenas[w], 256u, ctx->table
    );
}

veriObjC(cold, effect_io, effect_blocking)
int run_parallel_partitioned_determinism_samples(
    uint32_t sample_count,
    bool require_p999,
    char *out_cpu_line,
    size_t line_cap
) {
    if (sample_count < RT_BENCH_MIN_SAMPLES_P99 || sample_count > PPD_FULL_SAMPLES) {
        return 1;
    }
    static uint8_t worker_arenas[PPD_WORKERS][256] veriObjC(aligned(64));
    static PpdPartitionTable4 tbl_forward valign_cacheline;
    static PpdPartitionTable4 tbl_permuted valign_cacheline;
    static uint64_t samples[PPD_FULL_SAMPLES];

    const uint64_t seed = 0x517CC1B727220A95ULL;
    const uint32_t perm[4] = { 2u, 0u, 3u, 1u };

    __builtin_memset(&tbl_forward, 0, sizeof(tbl_forward));
    struct ppd_contended_ctx cctx = {
        .seed        = seed,
        .total_paths = PPD_PATHS,
        .arenas      = worker_arenas,
        .table       = &tbl_forward
    };
    if (!rt_bench_run_contended_lanes(
            PPD_WORKERS, 1u, sample_count, ppd_contended_worker_entry, &cctx, samples)) {
        return 1;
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
    uint8_t vobj_fwd[256] veriObjC(aligned(8));
    uint8_t vobj_perm[256] veriObjC(aligned(8));
    size_t len_fwd = 0u;
    size_t len_perm = 0u;

    if (vpartition_serialize_vobj(&tbl_forward, packed_fwd, PPD_VOBJ_TAG, vobj_fwd, sizeof(vobj_fwd), &len_fwd) != VPARTITION_OK ||
        vpartition_serialize_vobj(&tbl_permuted, packed_perm, PPD_VOBJ_TAG, vobj_perm, sizeof(vobj_perm), &len_perm) != VPARTITION_OK) {
        return 2;
    }
    if (len_fwd != len_perm || sys0_memcmp(vobj_fwd, vobj_perm, len_fwd) != 0) {
        return 3;
    }

    // Partitioned sum across the 4 workers must equal the single-stream serial sum
    uint64_t part_sum = packed_fwd[0].payoff_sum + packed_fwd[1].payoff_sum +
                        packed_fwd[2].payoff_sum + packed_fwd[3].payoff_sum;
    uint64_t serial_sum = execute_unpartitioned_serial_sum(seed, PPD_PATHS);
    if (part_sum != serial_sum) {
        return 4;
    }

    struct rt_bench_stats st;
    if (!rt_bench_compute_cpu_stats(samples, sample_count, 1ULL, require_p999, &st)) {
        return 5;
    }
    struct rt_bench_cpu_record rec = {
        .bench_id       = "lowlatency_7b_partitioned_4lane_512p_v1",
        .lane_count     = PPD_WORKERS,
        .work_units     = PPD_PATHS,
        .cited_baseline = "serial_splitmix64_512p",
        .sample_count   = sample_count,
        .has_p999       = require_p999,
        .stats          = st
    };
    if (!rt_bench_format_cpu_line(&rec, out_cpu_line, line_cap)) {
        return 6;
    }

    struct rt_latency_cpu_budget budget;
    if (!rt_latency_derive_cpu_budget(&rec, 25u, 32ULL, &budget)) {
        return 7;
    }
    struct rt_latency_gate_report gate_rep;
    if (rt_latency_gate_check_cpu(&budget, &rec, "7f.7-v1", &gate_rep) != RT_LATENCY_GATE_OK) {
        return 8;
    }
    struct rt_bench_cpu_record injected_reg = rec;
    injected_reg.stats.p50_cycles = budget.max_p50_cycles + 1ULL;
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
    if (rt_latency_gate_check_cpu(&budget, &injected_reg, "7f.7-injected", &gate_rep) !=
        RT_LATENCY_GATE_P50_EXCEEDED) {
        return 9;
    }
    return 0;
}

veriObjC(cold, effect_io, effect_blocking)
int run_parallel_partitioned_determinism_gate(char *out_cpu_line, size_t line_cap) {
    return run_parallel_partitioned_determinism_samples(
        PPD_DEFAULT_SAMPLES, false, out_cpu_line, line_cap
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
    static char cpu_line[384];
    uint32_t samples = full_10k ? PPD_FULL_SAMPLES : PPD_DEFAULT_SAMPLES;
    int rc = run_parallel_partitioned_determinism_samples(
        samples, full_10k, cpu_line, sizeof(cpu_line)
    );
    if (rc == 0 && print_rec) {
        printf("%s\n", cpu_line);
    }
    return rc;
}
#endif
