#include "CppUTest/TestHarness.h"
#include <pthread.h>
#include <string.h>

extern "C" {
#include "veriobjc_runtime.h"
#include <vstd/partition.h>
}

struct __attribute__((annotate("objc_flat"))) worker_sim_summary {
    uint64_t payoff_accum;
    uint64_t hash_accum;
    uint32_t paths_evaluated;
    uint32_t max_Arena_used;
};

vpartition_table_def(SimPartitionTable4, struct worker_sim_summary, 4);

namespace {

static constexpr uint64_t kSeed = 0xC0FFEE123456789BULL;
static constexpr uint32_t kTotalPaths = 256u;
static constexpr uint32_t kNumWorkers = 4u;
static constexpr uint16_t kTagSimSummary = 0x534Du;

void evaluate_worker_slice(
    uint64_t seed,
    uint32_t total_paths,
    uint32_t num_workers,
    uint32_t worker_id,
    uint8_t *disjoint_arena_buf,
    size_t arena_cap,
    struct worker_sim_summary *out_slot
) {
    struct veriobjc_stack arena;
    veriobjc_stack_init(&arena, disjoint_arena_buf, arena_cap);

    struct vpartition_slice slice = {};
    (void)vpartition_compute_slice(total_paths, num_workers, worker_id, &slice);

    uint64_t payoff_sum = 0ULL;
    uint64_t digest = 0x811c9dc5ULL;
    size_t peak_used = 0u;

    for (uint32_t i = 0u; i < slice.item_count; ++i) {
        VERIOBJC_SCOPED_STACK(&arena);
        uint64_t *scratch = static_cast<uint64_t *>(veriobjc_stack_alloc(&arena, 4u * sizeof(uint64_t)));
        uint64_t global_idx = (uint64_t)(slice.start_index + i);
        scratch[0] = vdet_rng_at(seed, global_idx * 2ULL + 0ULL);
        scratch[1] = vdet_rng_at(seed, global_idx * 2ULL + 1ULL);
        scratch[2] = (scratch[0] & 0xFFFFULL) + (scratch[1] & 0xFFFFULL);
        scratch[3] = scratch[2] ^ (global_idx * 131ULL);

        size_t cur_used = veriobjc_stack_used(&arena);
        if (cur_used > peak_used) {
            peak_used = cur_used;
        }
        payoff_sum += scratch[2];
        digest = (digest ^ scratch[3]) * 1099511628211ULL;
    }

    out_slot->payoff_accum = payoff_sum;
    out_slot->hash_accum = digest;
    out_slot->paths_evaluated = slice.item_count;
    out_slot->max_Arena_used = (uint32_t)peak_used;
}

struct parallel_worker_arg {
    uint32_t worker_id;
    uint8_t *arena_buf;
    size_t   arena_cap;
    SimPartitionTable4 *table;
};

void *parallel_worker_entry(void *raw) {
    auto *arg = static_cast<parallel_worker_arg *>(raw);
    evaluate_worker_slice(
        kSeed, kTotalPaths, kNumWorkers, arg->worker_id,
        arg->arena_buf, arg->arena_cap,
        &arg->table->lanes[arg->worker_id].value);
    return nullptr;
}

} // namespace

TEST_GROUP(VstdPartitionTests) {};

TEST(VstdPartitionTests, FourWorkerParallelRunsMatchSerialVobjBytesAcross100Iterations) {
    // 1. Compute 1-thread serial reference over the same 4 partition slices
    alignas(64) uint8_t serial_arena_buf[256];
    SimPartitionTable4 serial_tbl = {};
    for (uint32_t w = 0u; w < kNumWorkers; ++w) {
        evaluate_worker_slice(
            kSeed, kTotalPaths, kNumWorkers, w,
            serial_arena_buf, sizeof(serial_arena_buf),
            &serial_tbl.lanes[w].value);
    }

    struct worker_sim_summary serial_packed[kNumWorkers];
    alignas(8) uint8_t serial_vobj[256];
    size_t serial_vobj_len = 0u;
    CHECK_EQUAL(VPARTITION_OK,
                vpartition_serialize_vobj(
                    &serial_tbl, serial_packed, kTagSimSummary,
                    serial_vobj, sizeof(serial_vobj), &serial_vobj_len));
    CHECK_TRUE(serial_vobj_len > sizeof(struct veriobjc_tape_header));

    // 2. Execute 100 4-pthread parallel runs with disjoint arenas & 64B-padded slots
    alignas(64) uint8_t worker_arenas[kNumWorkers][256];
    for (uint32_t run = 0u; run < 100u; ++run) {
        SimPartitionTable4 par_tbl = {};
        pthread_t tids[kNumWorkers];
        parallel_worker_arg args[kNumWorkers];

        for (uint32_t w = 0u; w < kNumWorkers; ++w) {
            args[w] = {
                .worker_id = w,
                .arena_buf = worker_arenas[w],
                .arena_cap = sizeof(worker_arenas[w]),
                .table     = &par_tbl
            };
            CHECK_EQUAL(0, pthread_create(&tids[w], nullptr, parallel_worker_entry, &args[w]));
        }
        for (uint32_t w = 0u; w < kNumWorkers; ++w) {
            CHECK_EQUAL(0, pthread_join(tids[w], nullptr));
        }

        struct worker_sim_summary par_packed[kNumWorkers];
        alignas(8) uint8_t par_vobj[256];
        size_t par_vobj_len = 0u;
        CHECK_EQUAL(VPARTITION_OK,
                    vpartition_serialize_vobj(
                        &par_tbl, par_packed, kTagSimSummary,
                        par_vobj, sizeof(par_vobj), &par_vobj_len));
        CHECK_EQUAL(serial_vobj_len, par_vobj_len);
        CHECK_EQUAL(0, memcmp(serial_vobj, par_vobj, serial_vobj_len));
    }
}

TEST(VstdPartitionTests, SkipAheadRngUnevenSlicesAndGuardBranchesFailClosed) {
    // Skip-ahead helper matches global index formula identically
    CHECK_EQUAL(vdet_rng_at(42ULL, 19ULL), vdet_rng_worker_item(42ULL, 2u, 8u, 3u));
    CHECK_TRUE(vdet_rng_at(42ULL, 0ULL) != vdet_rng_at(42ULL, 1ULL));

    // Uneven total_items = 10 across 4 workers -> [0..3) (3), [3..6) (3), [6..8) (2), [8..10) (2)
    struct vpartition_slice s = {};
    uint32_t covered = 0u;
    for (uint32_t w = 0u; w < 4u; ++w) {
        CHECK_EQUAL(VPARTITION_OK, vpartition_compute_slice(10u, 4u, w, &s));
        CHECK_EQUAL(covered, s.start_index);
        covered += s.item_count;
    }
    CHECK_EQUAL(10u, covered);

    // Invalid slice arguments fail closed
    CHECK_EQUAL(VPARTITION_ERR_INVALID_ARG, vpartition_compute_slice(10u, 0u, 0u, &s));
    CHECK_EQUAL(VPARTITION_ERR_INVALID_ARG, vpartition_compute_slice(10u, 4u, 4u, &s));
    CHECK_EQUAL(VPARTITION_ERR_INVALID_ARG, vpartition_compute_slice(10u, 4u, 0u, nullptr));

    // Serialization guard branches
    SimPartitionTable4 tbl = {};
    SimPartitionTable4 *null_tbl = nullptr;
    struct worker_sim_summary packed[4];
    uint8_t out_buf[256];
    uint8_t tiny_buf[8];
    CHECK_EQUAL(VPARTITION_ERR_INVALID_ARG,
                vpartition_serialize_vobj(null_tbl, packed, kTagSimSummary, out_buf, sizeof(out_buf), nullptr));
    CHECK_EQUAL(VPARTITION_ERR_INVALID_ARG,
                vpartition_serialize_vobj(&tbl, nullptr, kTagSimSummary, out_buf, sizeof(out_buf), nullptr));
    CHECK_EQUAL(VPARTITION_ERR_INVALID_ARG,
                vpartition_serialize_vobj(&tbl, packed, kTagSimSummary, nullptr, sizeof(out_buf), nullptr));
    CHECK_EQUAL(VPARTITION_ERR_BUFFER_TOO_SMALL,
                vpartition_serialize_vobj(&tbl, packed, kTagSimSummary, tiny_buf, sizeof(tiny_buf), nullptr));
    CHECK_EQUAL(VPARTITION_OK,
                vpartition_serialize_vobj(&tbl, packed, kTagSimSummary, out_buf, sizeof(out_buf), nullptr));
}
