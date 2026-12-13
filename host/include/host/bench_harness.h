#ifndef VERIOBJC_HOST_BENCH_HARNESS_H
#define VERIOBJC_HOST_BENCH_HARNESS_H

#include "veriobjc_runtime.h"

#if defined(__STDC_HOSTED__) && (__STDC_HOSTED__ == 1)
#include <pthread.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define RT_BENCH_MIN_SAMPLES_P99     1000u
#define RT_BENCH_MIN_SAMPLES_P999    10000u
#define RT_BENCH_MAX_CONTENDED_LANES 16u

enum rt_bench_kernel_tier {
    RT_BENCH_TIER_CORE = 0,
    RT_BENCH_TIER_GROUPED = 1,
    RT_BENCH_TIER_EXTENDED = 2
};

enum rt_bench_dsp_mode {
    RT_BENCH_DSP_ZERO = 0,
    RT_BENCH_DSP_ENABLED = 1
};

struct rt_bench_stats {
    uint64_t min_cycles;
    uint64_t p50_cycles;
    uint64_t p99_cycles;
    uint64_t p999_cycles;
    uint64_t max_cycles;
    uint64_t teardown_cycles;
};

struct rt_bench_m6_record {
    const char *bench_id;
    uint16_t shape_m;
    uint16_t shape_n;
    uint16_t shape_k;
    const char *cited_baseline;
    uint32_t dollar_norm_cents;
    enum rt_bench_kernel_tier kernel_tier;
    enum rt_bench_dsp_mode dsp_mode;
    struct rt_bench_stats stats;
};

// Task 7f.7 CPU Benchmark Provenance & Record (zero dsp_mode / dollar_cents filler)
struct rt_bench_cpu_provenance {
    const char *cpu_model;
    const char *environment;     // "bare-metal" or "vm-container"
    const char *core_isolation;  // e.g. "none" or "isolcpus=2-5"
    const char *compiler;        // e.g. "clang-23_-std=gnu23_-O2"
    const char *recorded_date;   // ISO "YYYY-MM-DD"
    uint32_t    sample_count;
};

struct rt_bench_cpu_record {
    const char           *bench_id;
    uint32_t              lane_count;
    uint32_t              work_units;
    const char           *cited_baseline;
    uint32_t              sample_count;
    bool                  has_p999;
    struct rt_bench_stats stats;
};

static inline uint64_t rt_bench_read_cycles(void) {
#if defined(__x86_64__) || defined(__i386__)
    uint32_t lo = 0u;
    uint32_t hi = 0u;
    __asm__ __volatile__("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t)hi << 32u) | (uint64_t)lo;
#else
    return __builtin_readcyclecounter();
#endif
}

static inline void rt_bench_sift_down_(uint64_t *arr, size_t start, size_t end) {
    size_t root = start;
    while (root * 2u + 1u <= end) {
        size_t child = root * 2u + 1u;
        size_t swap_idx = root;
        if (arr[swap_idx] < arr[child]) {
            swap_idx = child;
        }
        if (child + 1u <= end && arr[swap_idx] < arr[child + 1u]) {
            swap_idx = child + 1u;
        }
        if (swap_idx == root) {
            return;
        }
        uint64_t tmp = arr[root];
        arr[root] = arr[swap_idx];
        arr[swap_idx] = tmp;
        root = swap_idx;
    }
}

static inline void rt_bench_heapsort_u64_(uint64_t *samples, size_t count) {
    if (count < 2u) {
        return;
    }
    size_t start = (count - 2u) / 2u;
    for (;;) {
        rt_bench_sift_down_(samples, start, count - 1u);
        if (start == 0u) {
            break;
        }
        --start;
    }
    size_t end = count - 1u;
    while (end > 0u) {
        uint64_t tmp = samples[end];
        samples[end] = samples[0];
        samples[0] = tmp;
        --end;
        rt_bench_sift_down_(samples, 0u, end);
    }
}

static inline int rt_bench_compute_stats(
    uint64_t *samples,
    size_t count,
    uint64_t teardown_cycles,
    struct rt_bench_stats *out_stats) {
    if (!samples || count == 0u || !out_stats) {
        return 0;
    }

    rt_bench_heapsort_u64_(samples, count);

    size_t idx50 = ((count - 1u) * 50u) / 100u;
    size_t idx99 = ((count - 1u) * 99u + 99u) / 100u;
    size_t idx999 = ((count - 1u) * 999u + 999u) / 1000u;

    out_stats->min_cycles = samples[0];
    out_stats->p50_cycles = samples[idx50];
    out_stats->p99_cycles = samples[idx99];
    out_stats->p999_cycles = samples[idx999];
    out_stats->max_cycles = samples[count - 1u];
    out_stats->teardown_cycles = teardown_cycles;
    return 1;
}

// Task 7f.7 sample-count-enforced CPU percentile estimator:
//   - Requires >= 1,000 samples for p99 (`RT_BENCH_MIN_SAMPLES_P99`)
//   - Requires >= 10,000 samples for p99.9 (`RT_BENCH_MIN_SAMPLES_P999`) when `require_p999` is true;
//     sets `p999_cycles = 0` when `require_p999` is false so undersampled runs never emit fake p99 == p999.
static inline int rt_bench_compute_cpu_stats(
    uint64_t *samples,
    size_t count,
    uint64_t teardown_cycles,
    bool require_p999,
    struct rt_bench_stats *out_stats) {
    if (!samples || !out_stats || count < (size_t)RT_BENCH_MIN_SAMPLES_P99) {
        return 0;
    }
    if (require_p999 && count < (size_t)RT_BENCH_MIN_SAMPLES_P999) {
        return 0;
    }
    rt_bench_heapsort_u64_(samples, count);
    size_t idx50 = ((count - 1u) * 50u) / 100u;
    size_t idx99 = ((count - 1u) * 99u + 99u) / 100u;
    size_t idx999 = ((count - 1u) * 999u + 999u) / 1000u;

    out_stats->min_cycles = samples[0];
    out_stats->p50_cycles = samples[idx50];
    out_stats->p99_cycles = samples[idx99];
    out_stats->p999_cycles = require_p999 ? samples[idx999] : 0ULL;
    out_stats->max_cycles = samples[count - 1u];
    out_stats->teardown_cycles = teardown_cycles;
    return 1;
}

static inline int rt_bench_str_eq_(const char *a, const char *b) {
    size_t i = 0u;
    while (a[i] != '\0' && a[i] == b[i]) {
        ++i;
    }
    return a[i] == b[i];
}

static inline size_t rt_bench_str_len_(const char *s) {
    size_t n = 0u;
    while (s[n] != '\0') {
        ++n;
    }
    return n;
}

static inline int rt_bench_is_iso_date_(const char *d) {
    if (rt_bench_str_len_(d) != 10u) {
        return 0;
    }
    for (size_t i = 0u; i < 10u; ++i) {
        if (i == 4u || i == 7u) {
            if (d[i] != '-') {
                return 0;
            }
        } else if (d[i] < '0' || d[i] > '9') {
            return 0;
        }
    }
    return 1;
}

static inline int rt_bench_validate_cpu_provenance(
    const struct rt_bench_cpu_provenance *prov,
    bool require_p999) {
    if (!prov || !prov->cpu_model || prov->cpu_model[0] == '\0' ||
        !prov->environment || !prov->core_isolation || prov->core_isolation[0] == '\0' ||
        !prov->compiler || prov->compiler[0] == '\0' || !prov->recorded_date) {
        return 0;
    }
    if (!rt_bench_str_eq_(prov->environment, "bare-metal") &&
        !rt_bench_str_eq_(prov->environment, "vm-container")) {
        return 0;
    }
    if (!rt_bench_is_iso_date_(prov->recorded_date)) {
        return 0;
    }
    if (prov->sample_count < RT_BENCH_MIN_SAMPLES_P99) {
        return 0;
    }
    if (require_p999 && prov->sample_count < RT_BENCH_MIN_SAMPLES_P999) {
        return 0;
    }
    return 1;
}

static inline int rt_bench_validate_cpu_record(const struct rt_bench_cpu_record *rec) {
    if (!rec || !rec->bench_id || rec->bench_id[0] == '\0' ||
        rec->lane_count == 0u || rec->work_units == 0u ||
        !rec->cited_baseline || rec->cited_baseline[0] == '\0') {
        return 0;
    }
    if (rec->sample_count < RT_BENCH_MIN_SAMPLES_P99) {
        return 0;
    }
    if (rec->has_p999 && rec->sample_count < RT_BENCH_MIN_SAMPLES_P999) {
        return 0;
    }
    if (rec->stats.p50_cycles == 0ULL ||
        rec->stats.p50_cycles < rec->stats.min_cycles ||
        rec->stats.p99_cycles < rec->stats.p50_cycles) {
        return 0;
    }
    if (rec->has_p999) {
        if (rec->stats.p999_cycles < rec->stats.p99_cycles ||
            rec->stats.max_cycles < rec->stats.p999_cycles) {
            return 0;
        }
    } else if (rec->stats.max_cycles < rec->stats.p99_cycles) {
        return 0;
    }
    return 1;
}

static inline int rt_bench_validate_m6_record(const struct rt_bench_m6_record *rec) {
    if (!rec || !rec->bench_id || rec->bench_id[0] == '\0') {
        return 0;
    }
    if (rec->shape_m == 0u || rec->shape_n == 0u || rec->shape_k == 0u) {
        return 0;
    }
    if (!rec->cited_baseline || rec->cited_baseline[0] == '\0') {
        return 0;
    }
    if (rec->dollar_norm_cents == 0u) {
        return 0;
    }
    if (rec->kernel_tier != RT_BENCH_TIER_CORE &&
        rec->kernel_tier != RT_BENCH_TIER_GROUPED &&
        rec->kernel_tier != RT_BENCH_TIER_EXTENDED) {
        return 0;
    }
    if (rec->dsp_mode != RT_BENCH_DSP_ZERO && rec->dsp_mode != RT_BENCH_DSP_ENABLED) {
        return 0;
    }
    if (rec->stats.p50_cycles == 0u || rec->stats.p99_cycles < rec->stats.p50_cycles) {
        return 0;
    }
    return 1;
}

static inline size_t rt_bench_append_str(char *dst, size_t pos, const char *s) {
    while (*s != '\0') {
        dst[pos++] = *s++;
    }
    return pos;
}

static inline size_t rt_bench_append_u64(char *dst, size_t pos, uint64_t val) {
    char rev[24];
    size_t n = 0u;
    uint64_t v = val;
    do {
        rev[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v > 0u);
    while (n > 0u) {
        dst[pos++] = rev[--n];
    }
    return pos;
}

static inline int rt_bench_format_cpu_provenance(
    const struct rt_bench_cpu_provenance *prov,
    char *out_buf,
    size_t out_cap) {
    if (!out_buf || out_cap < 192u || !rt_bench_validate_cpu_provenance(prov, false)) {
        return 0;
    }
    size_t needed = rt_bench_str_len_(prov->cpu_model) +
                    rt_bench_str_len_(prov->environment) +
                    rt_bench_str_len_(prov->core_isolation) +
                    rt_bench_str_len_(prov->compiler) +
                    rt_bench_str_len_(prov->recorded_date) + 96u;
    if (needed >= out_cap) {
        return 0;
    }
    size_t p = 0u;
    p = rt_bench_append_str(out_buf, p, "provenance: cpu_model=");
    p = rt_bench_append_str(out_buf, p, prov->cpu_model);
    p = rt_bench_append_str(out_buf, p, " environment=");
    p = rt_bench_append_str(out_buf, p, prov->environment);
    p = rt_bench_append_str(out_buf, p, " core_isolation=");
    p = rt_bench_append_str(out_buf, p, prov->core_isolation);
    p = rt_bench_append_str(out_buf, p, " samples=");
    p = rt_bench_append_u64(out_buf, p, prov->sample_count);
    p = rt_bench_append_str(out_buf, p, " compiler=");
    p = rt_bench_append_str(out_buf, p, prov->compiler);
    p = rt_bench_append_str(out_buf, p, " date=");
    p = rt_bench_append_str(out_buf, p, prov->recorded_date);
    out_buf[p] = '\0';
    return 1;
}

static inline int rt_bench_format_cpu_line(
    const struct rt_bench_cpu_record *rec,
    char *out_buf,
    size_t out_cap) {
    if (!out_buf || out_cap < 192u || !rt_bench_validate_cpu_record(rec)) {
        return 0;
    }
    size_t needed = rt_bench_str_len_(rec->bench_id) +
                    rt_bench_str_len_(rec->cited_baseline) + 176u;
    if (needed >= out_cap) {
        return 0;
    }
    size_t p = 0u;
    p = rt_bench_append_str(out_buf, p, "bench_id=");
    p = rt_bench_append_str(out_buf, p, rec->bench_id);
    p = rt_bench_append_str(out_buf, p, " lanes=");
    p = rt_bench_append_u64(out_buf, p, rec->lane_count);
    p = rt_bench_append_str(out_buf, p, " work_units=");
    p = rt_bench_append_u64(out_buf, p, rec->work_units);
    p = rt_bench_append_str(out_buf, p, " baseline=");
    p = rt_bench_append_str(out_buf, p, rec->cited_baseline);
    p = rt_bench_append_str(out_buf, p, " samples=");
    p = rt_bench_append_u64(out_buf, p, rec->sample_count);
    p = rt_bench_append_str(out_buf, p, " min=");
    p = rt_bench_append_u64(out_buf, p, rec->stats.min_cycles);
    p = rt_bench_append_str(out_buf, p, " p50=");
    p = rt_bench_append_u64(out_buf, p, rec->stats.p50_cycles);
    p = rt_bench_append_str(out_buf, p, " p99=");
    p = rt_bench_append_u64(out_buf, p, rec->stats.p99_cycles);
    if (rec->has_p999) {
        p = rt_bench_append_str(out_buf, p, " p999=");
        p = rt_bench_append_u64(out_buf, p, rec->stats.p999_cycles);
    }
    p = rt_bench_append_str(out_buf, p, " max=");
    p = rt_bench_append_u64(out_buf, p, rec->stats.max_cycles);
    p = rt_bench_append_str(out_buf, p, " teardown=");
    p = rt_bench_append_u64(out_buf, p, rec->stats.teardown_cycles);
    p = rt_bench_append_str(out_buf, p, " cycle_claim=recorded-only");
    out_buf[p] = '\0';
    return 1;
}

static inline int rt_bench_format_m6_line(
    const struct rt_bench_m6_record *rec,
    char *out_buf,
    size_t out_cap) {
    if (!out_buf || out_cap < 160u || !rt_bench_validate_m6_record(rec)) {
        return 0;
    }
    const char *tier_str =
        (rec->kernel_tier == RT_BENCH_TIER_EXTENDED)
            ? "extended"
            : ((rec->kernel_tier == RT_BENCH_TIER_GROUPED) ? "grouped" : "core");
    const char *dsp_str =
        (rec->dsp_mode == RT_BENCH_DSP_ENABLED) ? "dsp-enabled" : "zero-dsp";

    size_t p = 0u;
    p = rt_bench_append_str(out_buf, p, "bench_id=");
    p = rt_bench_append_str(out_buf, p, rec->bench_id);
    p = rt_bench_append_str(out_buf, p, " shape=");
    p = rt_bench_append_u64(out_buf, p, rec->shape_m);
    p = rt_bench_append_str(out_buf, p, "x");
    p = rt_bench_append_u64(out_buf, p, rec->shape_n);
    p = rt_bench_append_str(out_buf, p, "x");
    p = rt_bench_append_u64(out_buf, p, rec->shape_k);
    p = rt_bench_append_str(out_buf, p, " baseline=");
    p = rt_bench_append_str(out_buf, p, rec->cited_baseline);
    p = rt_bench_append_str(out_buf, p, " dollar_cents=");
    p = rt_bench_append_u64(out_buf, p, rec->dollar_norm_cents);
    p = rt_bench_append_str(out_buf, p, " kernel_tier=");
    p = rt_bench_append_str(out_buf, p, tier_str);
    p = rt_bench_append_str(out_buf, p, " dsp_mode=");
    p = rt_bench_append_str(out_buf, p, dsp_str);
    p = rt_bench_append_str(out_buf, p, " p50=");
    p = rt_bench_append_u64(out_buf, p, rec->stats.p50_cycles);
    p = rt_bench_append_str(out_buf, p, " p99=");
    p = rt_bench_append_u64(out_buf, p, rec->stats.p99_cycles);
    p = rt_bench_append_str(out_buf, p, " p999=");
    p = rt_bench_append_u64(out_buf, p, rec->stats.p999_cycles);
    p = rt_bench_append_str(out_buf, p, " teardown=");
    p = rt_bench_append_u64(out_buf, p, rec->stats.teardown_cycles);
    out_buf[p] = '\0';
    return 1;
}

#if defined(__STDC_HOSTED__) && (__STDC_HOSTED__ == 1)

typedef void (*rt_bench_lane_worker_fn)(
    uint32_t lane_id,
    uint32_t iters,
    void *shared_table
) veriObjC(fn_effect(nolatency));

struct rt_bench_contended_group_ {
    rt_bench_lane_worker_fn worker_fn;
    void                   *shared_table;
    uint32_t                lane_count;
    uint32_t                iters;
    uint32_t                ready_workers;
    uint32_t                epoch;
    uint32_t                done_workers;
    uint32_t                stop_flag;
};

struct rt_bench_contended_slot_ {
    struct rt_bench_contended_group_ *group;
    uint32_t                          lane_id;
};

static inline void rt_bench_cpu_relax_(void) {
#if defined(__x86_64__) || defined(__i386__)
    __builtin_ia32_pause();
#elif defined(__aarch64__)
    __asm__ __volatile__("yield" ::: "memory");
#else
    __sync_synchronize();
#endif
}

static inline void *rt_bench_contended_thread_main_(void *raw_arg) {
    struct rt_bench_contended_slot_ *slot = (struct rt_bench_contended_slot_ *)raw_arg;
    struct rt_bench_contended_group_ *grp = slot->group;
    uint32_t local_epoch = 0u;
    __atomic_fetch_add(&grp->ready_workers, 1u, __ATOMIC_ACQ_REL);

    for (;;) {
        uint32_t cur_epoch = __atomic_load_n(&grp->epoch, __ATOMIC_ACQUIRE);
        while (cur_epoch == local_epoch) {
            if (__atomic_load_n(&grp->stop_flag, __ATOMIC_ACQUIRE) != 0u) {
                return NULL;
            }
            rt_bench_cpu_relax_();
            cur_epoch = __atomic_load_n(&grp->epoch, __ATOMIC_ACQUIRE);
        }
        if (__atomic_load_n(&grp->stop_flag, __ATOMIC_ACQUIRE) != 0u) {
            return NULL;
        }
        local_epoch = cur_epoch;
        grp->worker_fn(slot->lane_id, grp->iters, grp->shared_table);
        __atomic_fetch_add(&grp->done_workers, 1u, __ATOMIC_ACQ_REL);
    }
}

// Task 7f.7 @cold @io @blocking multi-threaded contended benchmark runner:
// Spawns `lane_count - 1` persistent POSIX worker threads once and releases all
// `lane_count` lanes together on an atomic spin-barrier per trial so cache-line
// sharing genuinely overlaps across concurrent threads without per-trial spawn noise.
veriObjC(cold, effect_io, effect_blocking)
static inline int rt_bench_run_contended_lanes(
    uint32_t lane_count,
    uint32_t iters_per_trial,
    uint32_t trial_count,
    rt_bench_lane_worker_fn worker_fn,
    void *shared_table,
    uint64_t *out_trial_cycles) {
    if (lane_count < 2u || lane_count > RT_BENCH_MAX_CONTENDED_LANES ||
        iters_per_trial == 0u || trial_count == 0u || !worker_fn || !out_trial_cycles) {
        return 0;
    }

    struct rt_bench_contended_group_ grp = {
        .worker_fn     = worker_fn,
        .shared_table  = shared_table,
        .lane_count    = lane_count,
        .iters         = iters_per_trial,
        .ready_workers = 0u,
        .epoch         = 0u,
        .done_workers  = 0u,
        .stop_flag     = 0u
    };
    pthread_t tids[RT_BENCH_MAX_CONTENDED_LANES];
    struct rt_bench_contended_slot_ slots[RT_BENCH_MAX_CONTENDED_LANES];
    uint32_t spawned = 0u;

    for (uint32_t w = 1u; w < lane_count; ++w) {
        slots[w].group = &grp;
        slots[w].lane_id = w;
        if (pthread_create(&tids[w], NULL, rt_bench_contended_thread_main_, &slots[w]) != 0) {
            __atomic_store_n(&grp.stop_flag, 1u, __ATOMIC_RELEASE);
            for (uint32_t j = 1u; j <= spawned; ++j) {
                (void)pthread_join(tids[j], NULL);
            }
            return 0;
        }
        ++spawned;
    }

    while (__atomic_load_n(&grp.ready_workers, __ATOMIC_ACQUIRE) < spawned) {
        rt_bench_cpu_relax_();
    }

    for (uint32_t t = 0u; t < trial_count; ++t) {
        __atomic_store_n(&grp.done_workers, 0u, __ATOMIC_RELEASE);
        uint64_t c0 = rt_bench_read_cycles();
        __atomic_store_n(&grp.epoch, t + 1u, __ATOMIC_RELEASE);
        worker_fn(0u, iters_per_trial, shared_table);
        while (__atomic_load_n(&grp.done_workers, __ATOMIC_ACQUIRE) < spawned) {
            rt_bench_cpu_relax_();
        }
        uint64_t c1 = rt_bench_read_cycles();
        out_trial_cycles[t] = (c1 > c0) ? (c1 - c0) : 1ULL;
    }

    __atomic_store_n(&grp.stop_flag, 1u, __ATOMIC_RELEASE);
    __atomic_store_n(&grp.epoch, trial_count + 1u, __ATOMIC_RELEASE);
    for (uint32_t w = 1u; w < lane_count; ++w) {
        (void)pthread_join(tids[w], NULL);
    }
    return 1;
}

#endif /* __STDC_HOSTED__ */

#ifdef __cplusplus
}
#endif

#endif /* VERIOBJC_HOST_BENCH_HARNESS_H */
