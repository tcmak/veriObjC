#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <CppUTest/TestHarness.h>

#include "host/bench_harness.h"
#include "host/latency_gate.h"
#include "vstd/vector.h"

VVector_decl(int32_t, 4);

TEST_GROUP(BenchHarnessGroup) {};

TEST(BenchHarnessGroup, CycleCounterAndPercentileStatsOnVVectorContainer) {
    uint64_t c0 = rt_bench_read_cycles();
    VVector(int32_t, 4) vec;
    vvector_init(&vec);
    vvector_push(&vec, 10);
    vvector_push(&vec, 20);
    uint64_t c1 = rt_bench_read_cycles();
    CHECK(c0 > 0u);
    CHECK(c1 >= c0);

    uint64_t samples[10] = {40, 10, 30, 20, 50, 90, 80, 70, 60, 100};
    struct rt_bench_stats st;
    LONGS_EQUAL(1, rt_bench_compute_stats(samples, 10, 12, &st));
    LONGS_EQUAL(10u, st.min_cycles);
    LONGS_EQUAL(50u, st.p50_cycles);
    LONGS_EQUAL(100u, st.p99_cycles);
    LONGS_EQUAL(100u, st.p999_cycles);
    LONGS_EQUAL(100u, st.max_cycles);
    LONGS_EQUAL(12u, st.teardown_cycles);

    // Defensive null / empty checks
    LONGS_EQUAL(0, rt_bench_compute_stats(nullptr, 10, 0, &st));
    LONGS_EQUAL(0, rt_bench_compute_stats(samples, 0, 0, &st));
    LONGS_EQUAL(0, rt_bench_compute_stats(samples, 10, 0, nullptr));
}

TEST(BenchHarnessGroup, Amendment4KitM6MethodologyValidationAndFormatting) {
    struct rt_bench_m6_record rec;
    std::memset(&rec, 0, sizeof(rec));
    rec.bench_id = "vstd.vvector_i32x4.push_and_dot";
    rec.shape_m = 2;
    rec.shape_n = 1;
    rec.shape_k = 4;
    rec.cited_baseline = "clang23-scalar-ref";
    rec.dollar_norm_cents = 4900u;
    rec.kernel_tier = RT_BENCH_TIER_CORE;
    rec.dsp_mode = RT_BENCH_DSP_ZERO;
    rec.stats.min_cycles = 10;
    rec.stats.p50_cycles = 14;
    rec.stats.p99_cycles = 18;
    rec.stats.p999_cycles = 20;
    rec.stats.max_cycles = 20;
    rec.stats.teardown_cycles = 4;

    LONGS_EQUAL(1, rt_bench_validate_m6_record(&rec));

    char line[256];
    LONGS_EQUAL(1, rt_bench_format_m6_line(&rec, line, sizeof(line)));
    std::string s(line);
    CHECK(s.find("bench_id=vstd.vvector_i32x4.push_and_dot") != std::string::npos);
    CHECK(s.find("shape=2x1x4") != std::string::npos);
    CHECK(s.find("baseline=clang23-scalar-ref") != std::string::npos);
    CHECK(s.find("dollar_cents=4900") != std::string::npos);
    CHECK(s.find("kernel_tier=core") != std::string::npos);
    CHECK(s.find("dsp_mode=zero-dsp") != std::string::npos);
    CHECK(s.find("p50=14") != std::string::npos);
    CHECK(s.find("p99=18") != std::string::npos);
    CHECK(s.find("teardown=4") != std::string::npos);

    // Grouped and Extended tier + DSP enabled formatting branches
    struct rt_bench_m6_record grp_rec = rec;
    grp_rec.kernel_tier = RT_BENCH_TIER_GROUPED;
    LONGS_EQUAL(1, rt_bench_format_m6_line(&grp_rec, line, sizeof(line)));
    CHECK(std::string(line).find("kernel_tier=grouped") != std::string::npos);

    struct rt_bench_m6_record ext_rec = rec;
    ext_rec.kernel_tier = RT_BENCH_TIER_EXTENDED;
    ext_rec.dsp_mode = RT_BENCH_DSP_ENABLED;
    LONGS_EQUAL(1, rt_bench_format_m6_line(&ext_rec, line, sizeof(line)));
    std::string s_ext(line);
    CHECK(s_ext.find("kernel_tier=extended") != std::string::npos);
    CHECK(s_ext.find("dsp_mode=dsp-enabled") != std::string::npos);

    // Rejection of incomplete M6 records (missing baseline, shape, $-norm, tier, dsp_mode)
    LONGS_EQUAL(0, rt_bench_validate_m6_record(nullptr));
    struct rt_bench_m6_record bad = rec;
    bad.bench_id = nullptr;
    LONGS_EQUAL(0, rt_bench_validate_m6_record(&bad));
    bad = rec;
    bad.bench_id = "";
    LONGS_EQUAL(0, rt_bench_validate_m6_record(&bad));
    bad = rec;
    bad.shape_m = 0;
    LONGS_EQUAL(0, rt_bench_validate_m6_record(&bad));
    bad = rec;
    bad.shape_n = 0;
    LONGS_EQUAL(0, rt_bench_validate_m6_record(&bad));
    bad = rec;
    bad.shape_k = 0;
    LONGS_EQUAL(0, rt_bench_validate_m6_record(&bad));
    bad = rec;
    bad.cited_baseline = nullptr;
    LONGS_EQUAL(0, rt_bench_validate_m6_record(&bad));
    bad = rec;
    bad.cited_baseline = "";
    LONGS_EQUAL(0, rt_bench_validate_m6_record(&bad));
    bad = rec;
    bad.dollar_norm_cents = 0;
    LONGS_EQUAL(0, rt_bench_validate_m6_record(&bad));
    bad = rec;
    bad.kernel_tier = static_cast<enum rt_bench_kernel_tier>(99);
    LONGS_EQUAL(0, rt_bench_validate_m6_record(&bad));
    bad = rec;
    bad.dsp_mode = static_cast<enum rt_bench_dsp_mode>(99);
    LONGS_EQUAL(0, rt_bench_validate_m6_record(&bad));
    bad = rec;
    bad.stats.p50_cycles = 0;
    LONGS_EQUAL(0, rt_bench_validate_m6_record(&bad));
    bad = rec;
    bad.stats.p99_cycles = 10; // < p50_cycles (14)
    LONGS_EQUAL(0, rt_bench_validate_m6_record(&bad));

    LONGS_EQUAL(0, rt_bench_format_m6_line(&bad, line, sizeof(line)));
    LONGS_EQUAL(0, rt_bench_format_m6_line(&rec, nullptr, sizeof(line)));
    LONGS_EQUAL(0, rt_bench_format_m6_line(&rec, line, 10)); // buffer too small
}

TEST(BenchHarnessGroup, Task7f7SampleCountThresholdsRejectUndersampledP99AndP999) {
    static uint64_t samples[RT_BENCH_MIN_SAMPLES_P999];
    for (size_t i = 0; i < RT_BENCH_MIN_SAMPLES_P999; ++i) {
        // Deterministic unsorted pattern to exercise O(N log N) heapsort
        samples[i] = static_cast<uint64_t>(((i * 7919u) % 10000u) + 100u);
    }

    struct rt_bench_stats st;
    // < 1,000 samples must fail closed even when p99.9 is not requested
    LONGS_EQUAL(0, rt_bench_compute_cpu_stats(samples, 16u, 2ULL, false, &st));
    LONGS_EQUAL(0, rt_bench_compute_cpu_stats(samples, RT_BENCH_MIN_SAMPLES_P99 - 1u, 2ULL, false, &st));
    LONGS_EQUAL(0, rt_bench_compute_cpu_stats(nullptr, RT_BENCH_MIN_SAMPLES_P99, 2ULL, false, &st));
    LONGS_EQUAL(0, rt_bench_compute_cpu_stats(samples, RT_BENCH_MIN_SAMPLES_P99, 2ULL, false, nullptr));

    // >= 1,000 samples succeeds when p99.9 is omitted, but fails closed if p99.9 is requested
    LONGS_EQUAL(1, rt_bench_compute_cpu_stats(samples, RT_BENCH_MIN_SAMPLES_P99, 2ULL, false, &st));
    UNSIGNED_LONGS_EQUAL(0ULL, st.p999_cycles);
    CHECK(st.p99_cycles >= st.p50_cycles);
    LONGS_EQUAL(0, rt_bench_compute_cpu_stats(samples, RT_BENCH_MIN_SAMPLES_P99, 2ULL, true, &st));
    LONGS_EQUAL(0, rt_bench_compute_cpu_stats(samples, RT_BENCH_MIN_SAMPLES_P999 - 1u, 2ULL, true, &st));

    // >= 10,000 samples computes distinct p99 and p99.9 percentiles cleanly
    for (size_t i = 0; i < RT_BENCH_MIN_SAMPLES_P999; ++i) {
        samples[i] = static_cast<uint64_t>(((i * 7919u) % 10000u) + 100u);
    }
    LONGS_EQUAL(1, rt_bench_compute_cpu_stats(samples, RT_BENCH_MIN_SAMPLES_P999, 3ULL, true, &st));
    UNSIGNED_LONGS_EQUAL(100ULL, st.min_cycles);
    UNSIGNED_LONGS_EQUAL(10099ULL, st.max_cycles);
    CHECK(st.p999_cycles > st.p99_cycles);
    UNSIGNED_LONGS_EQUAL(3ULL, st.teardown_cycles);
}

TEST(BenchHarnessGroup, Task7f7CpuProvenanceAndRecordDropDspFillerAndRejectIncompleteMetadata) {
    struct rt_bench_cpu_provenance prov = {
        .cpu_model      = "AMD_EPYC_7B13",
        .environment    = "vm-container",
        .core_isolation = "none",
        .compiler       = "clang-23_-std=gnu23_-O2",
        .recorded_date  = "2026-12-13",
        .sample_count   = RT_BENCH_MIN_SAMPLES_P999
    };
    LONGS_EQUAL(1, rt_bench_validate_cpu_provenance(&prov, true));

    char prov_buf[384];
    LONGS_EQUAL(1, rt_bench_format_cpu_provenance(&prov, prov_buf, sizeof(prov_buf)));
    std::string ps(prov_buf);
    CHECK(ps.find("cpu_model=AMD_EPYC_7B13") != std::string::npos);
    CHECK(ps.find("environment=vm-container") != std::string::npos);
    CHECK(ps.find("core_isolation=none") != std::string::npos);
    CHECK(ps.find("samples=10000") != std::string::npos);
    CHECK(ps.find("date=2026-12-13") != std::string::npos);
    CHECK(ps.find("dsp_mode") == std::string::npos);

    // Negative provenance self-tests
    LONGS_EQUAL(0, rt_bench_validate_cpu_provenance(nullptr, false));
    struct rt_bench_cpu_provenance bad_p = prov;
    bad_p.cpu_model = "";
    LONGS_EQUAL(0, rt_bench_validate_cpu_provenance(&bad_p, false));
    bad_p = prov;
    bad_p.environment = "unknown-cloud";
    LONGS_EQUAL(0, rt_bench_validate_cpu_provenance(&bad_p, false));
    bad_p = prov;
    bad_p.core_isolation = nullptr;
    LONGS_EQUAL(0, rt_bench_validate_cpu_provenance(&bad_p, false));
    bad_p = prov;
    bad_p.compiler = "";
    LONGS_EQUAL(0, rt_bench_validate_cpu_provenance(&bad_p, false));
    bad_p = prov;
    bad_p.recorded_date = "12/13/2026";
    LONGS_EQUAL(0, rt_bench_validate_cpu_provenance(&bad_p, false));
    bad_p = prov;
    bad_p.sample_count = 500u;
    LONGS_EQUAL(0, rt_bench_validate_cpu_provenance(&bad_p, false));
    bad_p = prov;
    bad_p.sample_count = 1000u;
    LONGS_EQUAL(0, rt_bench_validate_cpu_provenance(&bad_p, true));
    LONGS_EQUAL(1, rt_bench_validate_cpu_provenance(&bad_p, false));
    LONGS_EQUAL(0, rt_bench_format_cpu_provenance(&prov, nullptr, sizeof(prov_buf)));
    LONGS_EQUAL(0, rt_bench_format_cpu_provenance(&prov, prov_buf, 16u));

    struct rt_bench_cpu_record crec = {
        .bench_id       = "lowlatency_7b_hft_pipeline_8step_v1",
        .lane_count     = 1u,
        .work_units     = 8u,
        .cited_baseline = "v1_oo_multi_tu_baseline",
        .sample_count   = RT_BENCH_MIN_SAMPLES_P999,
        .has_p999       = true,
        .stats          = {
            .min_cycles      = 2800ULL,
            .p50_cycles      = 3200ULL,
            .p99_cycles      = 4500ULL,
            .p999_cycles     = 5900ULL,
            .max_cycles      = 7100ULL,
            .teardown_cycles = 18ULL
        }
    };
    LONGS_EQUAL(1, rt_bench_validate_cpu_record(&crec));
    char line_buf[384];
    LONGS_EQUAL(1, rt_bench_format_cpu_line(&crec, line_buf, sizeof(line_buf)));
    std::string ls(line_buf);
    CHECK(ls.find("bench_id=lowlatency_7b_hft_pipeline_8step_v1") != std::string::npos);
    CHECK(ls.find("samples=10000") != std::string::npos);
    CHECK(ls.find("p99=4500") != std::string::npos);
    CHECK(ls.find("p999=5900") != std::string::npos);
    CHECK(ls.find("cycle_claim=recorded-only") != std::string::npos);
    CHECK(ls.find("dsp_mode") == std::string::npos);
    CHECK(ls.find("dollar_cents") == std::string::npos);

    // Without p99.9 (1,000 samples): omits p999= column rather than printing fake p99 == p999
    struct rt_bench_cpu_record p99_only = crec;
    p99_only.sample_count = RT_BENCH_MIN_SAMPLES_P99;
    p99_only.has_p999 = false;
    p99_only.stats.p999_cycles = 0ULL;
    LONGS_EQUAL(1, rt_bench_validate_cpu_record(&p99_only));
    LONGS_EQUAL(1, rt_bench_format_cpu_line(&p99_only, line_buf, sizeof(line_buf)));
    CHECK(std::string(line_buf).find("p999=") == std::string::npos);

    // Negative CPU record self-tests
    struct rt_bench_cpu_record bad_c = crec;
    bad_c.sample_count = 16u;
    LONGS_EQUAL(0, rt_bench_validate_cpu_record(&bad_c));
    bad_c = crec;
    bad_c.sample_count = 1000u; // has_p999 == true requires >= 10,000!
    LONGS_EQUAL(0, rt_bench_validate_cpu_record(&bad_c));
    bad_c = crec;
    bad_c.stats.p999_cycles = 4000ULL; // < p99_cycles
    LONGS_EQUAL(0, rt_bench_validate_cpu_record(&bad_c));
}

namespace {
veriObjC(nolatency)
void contended_unit_lane_worker(uint32_t lane_id, uint32_t iters, void *shared_table) {
    uint64_t *lanes = static_cast<uint64_t *>(shared_table);
    uint64_t cur = __atomic_load_n(&lanes[lane_id], __ATOMIC_RELAXED);
    for (uint32_t i = 0u; i < iters; ++i) {
        cur += static_cast<uint64_t>(lane_id + 1u);
        __atomic_store_n(&lanes[lane_id], cur, __ATOMIC_RELAXED);
    }
}
} // namespace

TEST(BenchHarnessGroup, Task7f7ContendedParallelLanesRunConcurrentlyAcrossBarrierEpochs) {
    alignas(64) uint64_t lanes[4] = {0ULL, 0ULL, 0ULL, 0ULL};
    uint64_t cycles[8] = {};

    LONGS_EQUAL(0, rt_bench_run_contended_lanes(1u, 64u, 8u, contended_unit_lane_worker, lanes, cycles));
    LONGS_EQUAL(0, rt_bench_run_contended_lanes(20u, 64u, 8u, contended_unit_lane_worker, lanes, cycles));
    LONGS_EQUAL(0, rt_bench_run_contended_lanes(4u, 0u, 8u, contended_unit_lane_worker, lanes, cycles));
    LONGS_EQUAL(0, rt_bench_run_contended_lanes(4u, 64u, 0u, contended_unit_lane_worker, lanes, cycles));
    LONGS_EQUAL(0, rt_bench_run_contended_lanes(4u, 64u, 8u, nullptr, lanes, cycles));
    LONGS_EQUAL(0, rt_bench_run_contended_lanes(4u, 64u, 8u, contended_unit_lane_worker, lanes, nullptr));

    LONGS_EQUAL(1, rt_bench_run_contended_lanes(4u, 64u, 8u, contended_unit_lane_worker, lanes, cycles));
    for (uint32_t w = 0u; w < 4u; ++w) {
        UNSIGNED_LONGS_EQUAL(static_cast<uint64_t>(w + 1u) * 64ULL * 8ULL, lanes[w]);
    }
    for (uint32_t t = 0u; t < 8u; ++t) {
        CHECK(cycles[t] > 0ULL);
    }
}

namespace {
std::string extract_kv_val(const std::string &line, const char *key, bool *out_found = nullptr) {
    const std::string needle = std::string(key) + "=";
    size_t pos = 0u;
    while (pos < line.size()) {
        while (pos < line.size() && line[pos] == ' ') ++pos;
        size_t end = line.find(' ', pos);
        if (end == std::string::npos) end = line.size();
        std::string tok = line.substr(pos, end - pos);
        if (tok.rfind(needle, 0u) == 0u) {
            if (out_found) *out_found = true;
            return tok.substr(needle.size());
        }
        pos = end + 1u;
    }
    if (out_found) *out_found = false;
    return "";
}
} // namespace

TEST(BenchHarnessGroup, Task7f9CommittedVmProvisionalBaselineSatisfiesAll7f7ProvenanceAndSampleGates) {
    const std::string path =
        std::string(VERIOBJC_SOURCE_DIR) + "/fixtures/bench_7b3_lowlatency_v1_vm_provisional.txt";
    std::ifstream ifs(path);
    CHECK_TRUE(ifs.is_open());

    bool saw_prov   = false;
    bool saw_pipe   = false;
    bool saw_fs_unp = false;
    bool saw_fs_pad = false;
    bool saw_ppd    = false;
    uint32_t rec_cnt = 0u;

    std::string line;
    while (std::getline(ifs, line)) {
        if (line.empty() || line[0] == '#') {
            continue;
        }
        CHECK(line.find("dsp_mode") == std::string::npos);
        CHECK(line.find("dollar_cents") == std::string::npos);

        if (line.rfind("provenance: ", 0u) == 0u) {
            std::string body  = line.substr(12u);
            std::string cpu   = extract_kv_val(body, "cpu_model");
            std::string env   = extract_kv_val(body, "environment");
            std::string iso   = extract_kv_val(body, "core_isolation");
            std::string comp  = extract_kv_val(body, "compiler");
            std::string dt    = extract_kv_val(body, "date");
            std::string smps  = extract_kv_val(body, "samples");
            struct rt_bench_cpu_provenance prov = {
                .cpu_model      = cpu.c_str(),
                .environment    = env.c_str(),
                .core_isolation = iso.c_str(),
                .compiler       = comp.c_str(),
                .recorded_date  = dt.c_str(),
                .sample_count   = static_cast<uint32_t>(std::strtoull(smps.c_str(), nullptr, 10))
            };
            LONGS_EQUAL(1, rt_bench_validate_cpu_provenance(&prov, true));
            STRCMP_EQUAL("vm-container", prov.environment);
            STRCMP_EQUAL("none", prov.core_isolation);
            UNSIGNED_LONGS_EQUAL(RT_BENCH_MIN_SAMPLES_P999, prov.sample_count);
            saw_prov = true;
        } else if (line.rfind("bench_id=", 0u) == 0u) {
            std::string claim = extract_kv_val(line, "cycle_claim");
            STRCMP_EQUAL("recorded-only", claim.c_str());
            std::string bid   = extract_kv_val(line, "bench_id");
            std::string base  = extract_kv_val(line, "baseline");
            bool has_p999     = false;
            std::string p999s = extract_kv_val(line, "p999", &has_p999);

            struct rt_bench_cpu_record rec = {
                .bench_id       = bid.c_str(),
                .lane_count     = static_cast<uint32_t>(std::strtoull(extract_kv_val(line, "lanes").c_str(), nullptr, 10)),
                .work_units     = static_cast<uint32_t>(std::strtoull(extract_kv_val(line, "work_units").c_str(), nullptr, 10)),
                .cited_baseline = base.c_str(),
                .sample_count   = static_cast<uint32_t>(std::strtoull(extract_kv_val(line, "samples").c_str(), nullptr, 10)),
                .has_p999       = has_p999,
                .stats          = {
                    .min_cycles      = std::strtoull(extract_kv_val(line, "min").c_str(), nullptr, 10),
                    .p50_cycles      = std::strtoull(extract_kv_val(line, "p50").c_str(), nullptr, 10),
                    .p99_cycles      = std::strtoull(extract_kv_val(line, "p99").c_str(), nullptr, 10),
                    .p999_cycles     = std::strtoull(p999s.c_str(), nullptr, 10),
                    .max_cycles      = std::strtoull(extract_kv_val(line, "max").c_str(), nullptr, 10),
                    .teardown_cycles = std::strtoull(extract_kv_val(line, "teardown").c_str(), nullptr, 10)
                }
            };
            CHECK_TRUE(rec.has_p999);
            UNSIGNED_LONGS_EQUAL(RT_BENCH_MIN_SAMPLES_P999, rec.sample_count);
            LONGS_EQUAL(1, rt_bench_validate_cpu_record(&rec));

            struct rt_latency_cpu_budget budget;
            LONGS_EQUAL(1, rt_latency_derive_cpu_budget(&rec, 25u, 64ULL, &budget));
            struct rt_latency_gate_report grep;
            LONGS_EQUAL(RT_LATENCY_GATE_OK,
                        rt_latency_gate_check_cpu(&budget, &rec, "7f.9-v1-provisional", &grep));

            struct rt_bench_cpu_record reg = rec;
            reg.stats.p50_cycles = budget.max_p50_cycles + 1ULL;
            if (reg.stats.p99_cycles < reg.stats.p50_cycles) reg.stats.p99_cycles = reg.stats.p50_cycles;
            if (reg.stats.p999_cycles < reg.stats.p99_cycles) reg.stats.p999_cycles = reg.stats.p99_cycles;
            if (reg.stats.max_cycles < reg.stats.p999_cycles) reg.stats.max_cycles = reg.stats.p999_cycles;
            LONGS_EQUAL(RT_LATENCY_GATE_P50_EXCEEDED,
                        rt_latency_gate_check_cpu(&budget, &reg, "7f.9-injected", &grep));

            rec_cnt++;
            if (bid == "lowlatency_7b_hft_pipeline_8step_v1") saw_pipe = true;
            if (bid == "lowlatency_7b_false_sharing_unpadded_v1") saw_fs_unp = true;
            if (bid == "lowlatency_7b_false_sharing_padded_64b_v1") saw_fs_pad = true;
            if (bid == "lowlatency_7b_partitioned_4lane_512p_v1") saw_ppd = true;
        }
    }

    CHECK_TRUE(saw_prov);
    UNSIGNED_LONGS_EQUAL(4u, rec_cnt);
    CHECK_TRUE(saw_pipe);
    CHECK_TRUE(saw_fs_unp);
    CHECK_TRUE(saw_fs_pad);
    CHECK_TRUE(saw_ppd);
}
