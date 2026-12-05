#include "CppUTest/TestHarness.h"
#include <pthread.h>

extern "C" {
#include "veriobjc_runtime.h"
#include <vstd/pad.h>
#include <host/bench_harness.h>
}

struct wide_payload_80 {
    uint8_t bytes[80];
};

vcacheline_slot_def(WorkerCounterSlot64, uint64_t);
vcacheline_slot_def(WorkerWideSlot128, struct wide_payload_80);

struct unpadded_counter_table {
    volatile uint64_t counters[4];
};

struct veriobjc_partitioned padded_counter_table {
    WorkerCounterSlot64 slots[4];
};

namespace {

struct counter_worker_arg {
    volatile uint64_t *target;
    uint32_t iters;
};

void *increment_worker_entry(void *raw) {
    auto *arg = static_cast<counter_worker_arg *>(raw);
    volatile uint64_t *slot = arg->target;
    for (uint32_t i = 0u; i < arg->iters; ++i) {
        *slot = *slot + 1ULL;
    }
    return nullptr;
}

} // namespace

TEST_GROUP(VstdPadTests) {};

TEST(VstdPadTests, CachelineAlignmentAndStrideHelpersVerifyLayout) {
    CHECK_EQUAL(64u, VERIOBJC_CACHELINE_BYTES);
    CHECK_EQUAL(64u, sizeof(WorkerCounterSlot64));
    CHECK_EQUAL(64u, alignof(WorkerCounterSlot64));
    CHECK_EQUAL(128u, sizeof(WorkerWideSlot128));
    CHECK_EQUAL(64u, alignof(WorkerWideSlot128));

    struct padded_counter_table tbl = {};
    CHECK_TRUE(vpad_is_cacheline_aligned(&tbl.slots[0]));
    CHECK_TRUE(vpad_is_cacheline_aligned(&tbl.slots[1]));
    CHECK_TRUE(vpad_is_cacheline_aligned(&tbl.slots[2]));
    CHECK_TRUE(vpad_is_cacheline_aligned(&tbl.slots[3]));

    const uint8_t *base = reinterpret_cast<const uint8_t *>(&tbl.slots[0]);
    CHECK_FALSE(vpad_is_cacheline_aligned(base + 8u));
    CHECK_FALSE(vpad_is_cacheline_aligned(nullptr));

    CHECK_TRUE(vpad_cacheline_stride_ok(sizeof(WorkerCounterSlot64), alignof(WorkerCounterSlot64)));
    CHECK_TRUE(vpad_cacheline_stride_ok(sizeof(WorkerWideSlot128), alignof(WorkerWideSlot128)));
    CHECK_FALSE(vpad_cacheline_stride_ok(0u, 64u));
    CHECK_FALSE(vpad_cacheline_stride_ok(8u, 64u));
    CHECK_FALSE(vpad_cacheline_stride_ok(64u, 8u));
}

TEST(VstdPadTests, UnpaddedVsPaddedPartitionedCountersProduceValidBenchRecords) {
    // Host-side benchmark experiment (Savine Ch. 3.5 false-sharing postmortem;
    // Rule 6: collect raw p50/p99/p99.9 cycle records via <host/bench_harness.h>,
    // claim no relative speedup ratio in unit assertions so virtualized CI never flakes).
    static constexpr size_t kRuns = 8u;
    static constexpr uint32_t kIters = 4096u;
    uint64_t unpadded_samples[kRuns];
    uint64_t padded_samples[kRuns];

    valign_cacheline struct unpadded_counter_table unpadded = {};
    struct padded_counter_table padded = {};

    for (size_t r = 0u; r < kRuns; ++r) {
        pthread_t th[2];
        counter_worker_arg args[2] = {
            { &unpadded.counters[0], kIters },
            { &unpadded.counters[1], kIters }
        };
        uint64_t t0 = rt_bench_read_cycles();
        CHECK_EQUAL(0, pthread_create(&th[0], nullptr, increment_worker_entry, &args[0]));
        CHECK_EQUAL(0, pthread_create(&th[1], nullptr, increment_worker_entry, &args[1]));
        CHECK_EQUAL(0, pthread_join(th[0], nullptr));
        CHECK_EQUAL(0, pthread_join(th[1], nullptr));
        uint64_t t1 = rt_bench_read_cycles();
        uint64_t delta = (t1 > t0) ? (t1 - t0) : 1ULL;
        unpadded_samples[r] = delta;
    }

    for (size_t r = 0u; r < kRuns; ++r) {
        pthread_t th[2];
        volatile uint64_t *s0 = &padded.slots[0].value;
        volatile uint64_t *s1 = &padded.slots[1].value;
        counter_worker_arg args[2] = {
            { s0, kIters },
            { s1, kIters }
        };
        uint64_t t0 = rt_bench_read_cycles();
        CHECK_EQUAL(0, pthread_create(&th[0], nullptr, increment_worker_entry, &args[0]));
        CHECK_EQUAL(0, pthread_create(&th[1], nullptr, increment_worker_entry, &args[1]));
        CHECK_EQUAL(0, pthread_join(th[0], nullptr));
        CHECK_EQUAL(0, pthread_join(th[1], nullptr));
        uint64_t t1 = rt_bench_read_cycles();
        uint64_t delta = (t1 > t0) ? (t1 - t0) : 1ULL;
        padded_samples[r] = delta;
    }

    CHECK_EQUAL((uint64_t)kRuns * kIters, unpadded.counters[0]);
    CHECK_EQUAL((uint64_t)kRuns * kIters, unpadded.counters[1]);
    CHECK_EQUAL((uint64_t)kRuns * kIters, padded.slots[0].value);
    CHECK_EQUAL((uint64_t)kRuns * kIters, padded.slots[1].value);

    struct rt_bench_stats unpadded_stats = {};
    struct rt_bench_stats padded_stats = {};
    CHECK_EQUAL(1, rt_bench_compute_stats(unpadded_samples, kRuns, 0ULL, &unpadded_stats));
    CHECK_EQUAL(1, rt_bench_compute_stats(padded_samples, kRuns, 0ULL, &padded_stats));

    struct rt_bench_m6_record rec_unpadded = {
        .bench_id = "7e2_partitioned_counter_unpadded",
        .shape_m = 2u,
        .shape_n = 1u,
        .shape_k = (uint16_t)kIters,
        .cited_baseline = "adjacent_u64_shared_cacheline",
        .dollar_norm_cents = 100u,
        .kernel_tier = RT_BENCH_TIER_CORE,
        .dsp_mode = RT_BENCH_DSP_ZERO,
        .stats = unpadded_stats
    };
    struct rt_bench_m6_record rec_padded = {
        .bench_id = "7e2_partitioned_counter_padded64",
        .shape_m = 2u,
        .shape_n = 1u,
        .shape_k = (uint16_t)kIters,
        .cited_baseline = "vcacheline_slot_def_64B",
        .dollar_norm_cents = 100u,
        .kernel_tier = RT_BENCH_TIER_CORE,
        .dsp_mode = RT_BENCH_DSP_ZERO,
        .stats = padded_stats
    };

    char line_unpadded[256];
    char line_padded[256];
    CHECK_EQUAL(1, rt_bench_format_m6_line(&rec_unpadded, line_unpadded, sizeof(line_unpadded)));
    CHECK_EQUAL(1, rt_bench_format_m6_line(&rec_padded, line_padded, sizeof(line_padded)));
}
