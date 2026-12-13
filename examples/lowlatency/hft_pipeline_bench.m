// hft_pipeline_bench.m — Task 7f.7 Committed Benchmark Reproducer for `lowlatency_7b_hft_pipeline_8step_v1`
//
// Build & Run (10,000-sample p99 + p99.9 recorded-only cycle artifact):
//   clang-23 -std=gnu23 -O2 -Werror -Wno-objc-root-class -fblocks \
//            -DVERIOBJC_EXAMPLE_MAIN=1 \
//            -Xclang -load -Xclang build/libVeriObjCPlugin.so \
//            -Xclang -add-plugin -Xclang veriobjc-check \
//            -fpass-plugin=build/libVeriObjCPlugin.so \
//            -I./examples/lowlatency -I./rt/include -I./vstd/include \
//            -I./sys0/include -I./hw/include -I./host/include \
//            examples/lowlatency/hft_pipeline_bench.m \
//            examples/lowlatency/classes/Hft*.m \
//            build/libveriobjc_rt.a -lpthread \
//            -o build/hft_pipeline_bench
//   ./build/hft_pipeline_bench --samples-10k --print-record

#include "feed_book_pipeline_oo.h"
#include "pipeline_platform_shims.h"
#include <stdio.h>
#include <string.h>
#include <host/bench_harness.h>
#include <host/latency_gate.h>

#define HFT_BENCH_STEPS_PER_TRIAL  8u
#define HFT_BENCH_DEFAULT_SAMPLES  RT_BENCH_MIN_SAMPLES_P99
#define HFT_BENCH_FULL_SAMPLES     RT_BENCH_MIN_SAMPLES_P999

veriObjC(steady_begin);

veriObjC(nolatency)
static bool execute_eight_steady_steps_(
    HftFeedPipeline *pipeline,
    const struct hft_wire_packet pkts[HFT_BENCH_STEPS_PER_TRIAL]
) {
    for (uint32_t s = 0u; s < HFT_BENCH_STEPS_PER_TRIAL; ++s) {
        if (!hft_step_ok([pipeline hotStepBytes:pkts[s].bytes len:pkts[s].byte_len])) {
            return false;
        }
    }
    return true;
}

veriObjC(steady_end);

veriObjC(cold, effect_io, effect_blocking)
int run_hft_pipeline_bench_samples(
    uint32_t sample_count,
    bool require_p999,
    char *out_cpu_line,
    size_t line_cap,
    char *out_gate_diag,
    size_t diag_cap
) {
    if (sample_count < RT_BENCH_MIN_SAMPLES_P99 || sample_count > HFT_BENCH_FULL_SAMPLES) {
        return 1;
    }

    static uint8_t arena_mem[HFT_OO_BOOT_ARENA_BYTES] veriObjC(aligned(64));
    static uint64_t samples[HFT_BENCH_FULL_SAMPLES];
    static uint64_t teardowns[HFT_BENCH_FULL_SAMPLES];

    const struct hft_wire_frame frames[HFT_BENCH_STEPS_PER_TRIAL] = {
        hft_frame_bid(101ULL, 10000u, 50u, 0ULL, 1u),
        hft_frame_ask(201ULL, 10010u, 40u, 0ULL, 2u),
        hft_frame_bid(102ULL,  9995u, 60u, 0ULL, 3u),
        hft_frame_modify(101ULL, 10002u, 55u, 4u),
        hft_frame_trade(102ULL, 9995u, 20u, 5u),
        hft_frame_ask(202ULL, 10015u, 30u, 0ULL, 6u),
        hft_frame_cancel(201ULL, 7u),
        hft_frame_modify(202ULL, 10012u, 25u, 8u)
    };
    struct hft_wire_packet pkts[HFT_BENCH_STEPS_PER_TRIAL];
    for (uint32_t s = 0u; s < HFT_BENCH_STEPS_PER_TRIAL; ++s) {
        if (!hft_oo_encode_wire_frame(&frames[s], &pkts[s])) {
            return 2;
        }
    }

    varena_cap boot_cap;
    struct veriobjc_stack boot_arena;
    if (!hft_oo_bind_pinned_arena(arena_mem, sizeof(arena_mem), &boot_cap, &boot_arena)) {
        return 2;
    }
    uint8_t *boot_mark = boot_arena.top;

    for (uint32_t t = 0u; t < sample_count; ++t) {
        veriobjc_stack_reset(&boot_arena, boot_mark);
        VVirtualClock *vclk = veriobjc_alloc_sealed(VVirtualClock, &boot_arena);
        if (!vclk) {
            return 3;
        }
        [vclk initAtTicks:1000ULL];

        HftFeedPipeline *pipeline =
            hft_oo_create_pipeline(&boot_arena, boot_cap, vclk, 1000ULL);
        if (!pipeline) {
            return 4;
        }

        uint64_t c0 = rt_bench_read_cycles();
        bool ok = execute_eight_steady_steps_(pipeline, pkts);
        uint64_t c1 = rt_bench_read_cycles();
        if (!ok) {
            return 5;
        }
        samples[t] = (c1 > c0) ? (c1 - c0) : 1ULL;

        uint64_t td0 = rt_bench_read_cycles();
        veriobjc_stack_reset(&boot_arena, boot_mark);
        uint64_t td1 = rt_bench_read_cycles();
        teardowns[t] = (td1 > td0) ? (td1 - td0) : 1ULL;
    }

    struct rt_bench_stats td_stats;
    if (!rt_bench_compute_cpu_stats(teardowns, sample_count, 0ULL, require_p999, &td_stats)) {
        return 6;
    }
    struct rt_bench_stats st;
    if (!rt_bench_compute_cpu_stats(samples, sample_count, td_stats.p50_cycles, require_p999, &st)) {
        return 7;
    }

    struct rt_bench_cpu_record rec = {
        .bench_id       = "lowlatency_7b_hft_pipeline_8step_v1",
        .lane_count     = 1u,
        .work_units     = HFT_BENCH_STEPS_PER_TRIAL,
        .cited_baseline = "v1_oo_multi_tu_baseline",
        .sample_count   = sample_count,
        .has_p999       = require_p999,
        .stats          = st
    };
    if (!rt_bench_format_cpu_line(&rec, out_cpu_line, line_cap)) {
        return 8;
    }

    struct rt_latency_cpu_budget budget;
    if (!rt_latency_derive_cpu_budget(&rec, 25u, 64ULL, &budget)) {
        return 9;
    }
    struct rt_latency_gate_report gate_rep;
    if (rt_latency_gate_check_cpu(&budget, &rec, "7f.7-v1", &gate_rep) != RT_LATENCY_GATE_OK) {
        return 10;
    }
    if (out_gate_diag && diag_cap >= 128u) {
        size_t n = rt_bench_str_len_(gate_rep.diagnostic);
        if (n + 1u > diag_cap) {
            return 11;
        }
        __builtin_memcpy(out_gate_diag, gate_rep.diagnostic, n + 1u);
    }

    // Injected-regression self-check: +1 cycle beyond derived ceiling MUST fail closed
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
    struct rt_latency_gate_report bad_rep;
    if (rt_latency_gate_check_cpu(&budget, &injected_reg, "7f.7-injected", &bad_rep) !=
        RT_LATENCY_GATE_P50_EXCEEDED) {
        return 12;
    }
    return 0;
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
    static char gate_diag[256];
    uint32_t samples = full_10k ? HFT_BENCH_FULL_SAMPLES : HFT_BENCH_DEFAULT_SAMPLES;
    int rc = run_hft_pipeline_bench_samples(
        samples, full_10k, cpu_line, sizeof(cpu_line), gate_diag, sizeof(gate_diag)
    );
    if (rc == 0 && print_rec) {
        printf("%s\ngate_report: %s\n", cpu_line, gate_diag);
    }
    return rc;
}
#endif
