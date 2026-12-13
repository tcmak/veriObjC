// Task 9.3.3 (brought forward in Task 7f.9) — Multi-Threaded Concurrency TSan Harness
// Exercises the exact multi-threaded pthread workloads for:
//   1. <vstd/batch.h> + <host/batch_worker.h> (2-thread steady producer <-> cold consumer
//      over lock-free 4-slot SPSC exchange with bidirectional backpressure & OS yield/sleep)
//   2. <vstd/partition.h> + <vstd/pad.h> (4-thread parallel determinism over disjoint
//      VERIOBJC_SCOPED_STACK arenas + 64B-padded vpartition_table_def slots, verifying
//      bit-exact VOBJ v1 serialization against 1-thread serial execution across 100 runs)
// Compiled and executed under `clang-23 -fsanitize=thread -O1 -g -Werror`.

#include <pthread.h>
#include <sched.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <veriobjc_runtime.h>
#include <vstd/batch.h>
#include <vstd/pad.h>
#include <vstd/partition.h>
#include <host/batch_worker.h>

// --- Part 1: <vstd/batch.h> 2-Thread Steady <-> Cold SPSC Roundtrip ---------

struct tsan_persist_req {
    uint64_t seq;
    uint32_t amount;
    uint32_t flags;
};

struct tsan_persist_resp {
    uint64_t seq;
    uint32_t status_code;
    uint32_t checksum;
};

vbatch_exchange_def(TsanPersistExchange4, struct tsan_persist_req, struct tsan_persist_resp, 4);

struct tsan_worker_ctx {
    TsanPersistExchange4         *ex;
    struct rt_batch_os_wait_config wait_cfg;
    uint64_t                      total_amount;
    uint32_t                      target_items;
    uint32_t                      fatal_rc;
};

veriObjC(cold, effect_io, effect_blocking)
static bool tsan_persist_handler(
    const void *req_ptr,
    void *out_resp_ptr,
    void *user_ctx
) {
    const struct tsan_persist_req *req = (const struct tsan_persist_req *)req_ptr;
    struct tsan_persist_resp *resp     = (struct tsan_persist_resp *)out_resp_ptr;
    struct tsan_worker_ctx *wctx       = (struct tsan_worker_ctx *)user_ctx;
    wctx->total_amount += (uint64_t)req->amount;
    resp->seq         = req->seq;
    resp->status_code = 200u;
    resp->checksum    = req->amount ^ 0x5A5Au;
    return true;
}

static void *tsan_cold_worker_main(void *arg) {
    struct tsan_worker_ctx *wctx = (struct tsan_worker_ctx *)arg;
    uint32_t processed = 0u;
    while (processed < wctx->target_items) {
        uint32_t batch_n = 0u;
        vbatch_status_t st = vbatch_cold_drain_batch(
            wctx->ex,
            4u,
            tsan_persist_handler,
            wctx,
            rt_batch_os_yield_or_sleep_cold,
            &wctx->wait_cfg,
            &batch_n);
        processed += batch_n;
        if (st == VBATCH_OK) {
            continue;
        } else if (st == VBATCH_ERR_QUEUE_FULL) {
            rt_batch_os_yield_or_sleep_cold(&wctx->wait_cfg);
        } else {
            __atomic_store_n(&wctx->fatal_rc, (uint32_t)st, __ATOMIC_RELEASE);
            return NULL;
        }
    }
    return NULL;
}

static int run_tsan_batch_spsc_stress(void) {
    enum { kTrials = 40, kItemsPerTrial = 32 };
    const uint64_t expected_sum =
        (uint64_t)kItemsPerTrial * (uint64_t)(kItemsPerTrial + 1) / 2ULL * 10ULL;

    for (uint32_t trial = 0u; trial < (uint32_t)kTrials; ++trial) {
        TsanPersistExchange4 ex;
        if (vbatch_exchange_init(&ex) != VBATCH_OK) {
            return 10;
        }
        struct tsan_worker_ctx wctx = {
            .ex           = &ex,
            .wait_cfg     = { .sleep_ns = 1000u, .reserved_pad = 0u, .wait_calls = 0ULL },
            .total_amount = 0ULL,
            .target_items = (uint32_t)kItemsPerTrial,
            .fatal_rc     = 0u
        };

        pthread_t worker_tid;
        if (pthread_create(&worker_tid, NULL, tsan_cold_worker_main, &wctx) != 0) {
            return 11;
        }

        struct tsan_persist_resp completed[kItemsPerTrial];
        memset(completed, 0, sizeof(completed));
        uint32_t total_completed = 0u;
        uint32_t submitted       = 0u;

        while (submitted < (uint32_t)kItemsPerTrial ||
               total_completed < (uint32_t)kItemsPerTrial) {
            if (__atomic_load_n(&wctx.fatal_rc, __ATOMIC_ACQUIRE) != 0u) {
                pthread_join(worker_tid, NULL);
                return 12;
            }
            bool progressed = false;
            if (submitted < (uint32_t)kItemsPerTrial) {
                struct tsan_persist_req r = {
                    .seq    = (uint64_t)submitted + 1ULL,
                    .amount = (submitted + 1u) * 10u,
                    .flags  = 0u
                };
                if (vbatch_submit_steady(&ex, r) == VBATCH_OK) {
                    submitted++;
                    progressed = true;
                }
            }
            struct tsan_persist_resp tmp[4];
            uint32_t drained = 0u;
            if (vbatch_poll_completions_steady(&ex, tmp, 4u, &drained) != VBATCH_OK) {
                pthread_join(worker_tid, NULL);
                return 13;
            }
            for (uint32_t i = 0u; i < drained; ++i) {
                completed[total_completed++] = tmp[i];
                progressed = true;
            }
            if (!progressed) {
                sched_yield();
            }
        }

        if (pthread_join(worker_tid, NULL) != 0) {
            return 14;
        }
        if (wctx.fatal_rc != 0u || wctx.total_amount != expected_sum ||
            total_completed != (uint32_t)kItemsPerTrial) {
            return 15;
        }
        for (uint32_t i = 0u; i < (uint32_t)kItemsPerTrial; ++i) {
            if (completed[i].seq != (uint64_t)i + 1ULL ||
                completed[i].status_code != 200u ||
                completed[i].checksum != (((i + 1u) * 10u) ^ 0x5A5Au)) {
                return 16;
            }
        }
    }
    return 0;
}

// --- Part 2: <vstd/partition.h> 4-Thread Disjoint Arena & Padded Slot Stress -

enum {
    kPartWorkers   = 4,
    kPartPaths     = 256,
    kPartRuns      = 100,
    kTagPartResult = 0x5054
};
static const uint64_t kPartSeed = 0x9E3779B97F4A7C15ULL;

struct veriObjC(flat) tsan_worker_summary {
    uint64_t payoff_sum;
    uint32_t item_count;
    uint32_t worker_id;
};

vpartition_table_def(TsanPartitionTable4, struct tsan_worker_summary, kPartWorkers);

struct tsan_part_arg {
    uint32_t             worker_id;
    uint8_t             *arena_buf;
    size_t               arena_cap;
    TsanPartitionTable4 *table;
};

static void evaluate_partition_slice(
    uint32_t worker_id,
    uint8_t *arena_buf,
    size_t arena_cap,
    struct tsan_worker_summary *out_slot
) {
    struct vpartition_slice slice = { 0u, 0u };
    if (vpartition_compute_slice(
            (uint32_t)kPartPaths, (uint32_t)kPartWorkers, worker_id, &slice) != VPARTITION_OK) {
        return;
    }
    struct veriobjc_stack arena;
    veriobjc_stack_init(&arena, arena_buf, arena_cap);
    uint64_t acc = 0ULL;
    for (uint32_t i = 0u; i < slice.item_count; ++i) {
        VERIOBJC_SCOPED_STACK(&arena);
        uint64_t *scratch = (uint64_t *)veriobjc_stack_alloc(&arena, sizeof(uint64_t) * 2u);
        if (!scratch) {
            return;
        }
        uint64_t r = vdet_rng_at(kPartSeed, (uint64_t)(slice.start_index + i));
        scratch[0] = (r & 0xFFFFULL) + 100ULL;
        scratch[1] = ((r >> 16u) & 0x7FFFULL);
        acc += (scratch[0] * 3ULL + scratch[1]);
    }
    out_slot->payoff_sum = acc;
    out_slot->item_count = slice.item_count;
    out_slot->worker_id  = worker_id;
}

static void *tsan_partition_worker_main(void *raw) {
    struct tsan_part_arg *arg = (struct tsan_part_arg *)raw;
    evaluate_partition_slice(
        arg->worker_id,
        arg->arena_buf,
        arg->arena_cap,
        &arg->table->lanes[arg->worker_id].value);
    return NULL;
}

static int run_tsan_partition_parallel_stress(void) {
    _Alignas(64) uint8_t serial_arena[256];
    TsanPartitionTable4 serial_tbl;
    memset(&serial_tbl, 0, sizeof(serial_tbl));
    for (uint32_t w = 0u; w < (uint32_t)kPartWorkers; ++w) {
        evaluate_partition_slice(
            w, serial_arena, sizeof(serial_arena), &serial_tbl.lanes[w].value);
    }

    struct tsan_worker_summary serial_packed[kPartWorkers];
    _Alignas(8) uint8_t serial_vobj[256];
    size_t serial_len = 0u;
    if (vpartition_serialize_vobj(
            &serial_tbl, serial_packed, (uint16_t)kTagPartResult,
            serial_vobj, sizeof(serial_vobj), &serial_len) != VPARTITION_OK) {
        return 20;
    }

    _Alignas(64) uint8_t worker_arenas[kPartWorkers][256];
    for (uint32_t run = 0u; run < (uint32_t)kPartRuns; ++run) {
        TsanPartitionTable4 par_tbl;
        memset(&par_tbl, 0, sizeof(par_tbl));
        pthread_t tids[kPartWorkers];
        struct tsan_part_arg args[kPartWorkers];

        for (uint32_t w = 0u; w < (uint32_t)kPartWorkers; ++w) {
            args[w] = (struct tsan_part_arg){
                .worker_id = w,
                .arena_buf = worker_arenas[w],
                .arena_cap = sizeof(worker_arenas[w]),
                .table     = &par_tbl
            };
            if (pthread_create(&tids[w], NULL, tsan_partition_worker_main, &args[w]) != 0) {
                return 21;
            }
        }
        for (uint32_t w = 0u; w < (uint32_t)kPartWorkers; ++w) {
            if (pthread_join(tids[w], NULL) != 0) {
                return 22;
            }
        }

        struct tsan_worker_summary par_packed[kPartWorkers];
        _Alignas(8) uint8_t par_vobj[256];
        size_t par_len = 0u;
        if (vpartition_serialize_vobj(
                &par_tbl, par_packed, (uint16_t)kTagPartResult,
                par_vobj, sizeof(par_vobj), &par_len) != VPARTITION_OK) {
            return 23;
        }
        if (par_len != serial_len || memcmp(par_vobj, serial_vobj, serial_len) != 0) {
            return 24;
        }
    }
    return 0;
}

int main(void) {
    int rc = run_tsan_batch_spsc_stress();
    if (rc != 0) {
        fprintf(stderr, "[FAIL] run_tsan_batch_spsc_stress failed with rc=%d\n", rc);
        return rc;
    }
    rc = run_tsan_partition_parallel_stress();
    if (rc != 0) {
        fprintf(stderr, "[FAIL] run_tsan_partition_parallel_stress failed with rc=%d\n", rc);
        return rc;
    }
    return 0;
}
