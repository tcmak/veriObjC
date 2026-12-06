#include "CppUTest/TestHarness.h"
#include <pthread.h>

extern "C" {
#include "veriobjc_runtime.h"
#include <vstd/batch.h>
#include <host/batch_worker.h>
}

struct __attribute__((annotate("objc_flat"))) persist_req {
    uint64_t seq;
    uint32_t amount;
    uint32_t flags;
};

struct __attribute__((annotate("objc_flat"))) persist_resp {
    uint64_t seq;
    uint32_t status_code;
    uint32_t checksum;
};

vbatch_exchange_def(PersistExchange4, struct persist_req, struct persist_resp, 4);

namespace {

bool persist_handler_ok(const void *req_raw, void *resp_raw, void *ctx) {
    auto *req = static_cast<const persist_req *>(req_raw);
    auto *resp = static_cast<persist_resp *>(resp_raw);
    auto *acc = static_cast<uint64_t *>(ctx);
    if (acc) {
        *acc += req->amount;
    }
    resp->seq = req->seq;
    resp->status_code = 200u;
    resp->checksum = req->amount ^ 0x5A5Au;
    return true;
}

bool persist_handler_fail(const void *req_raw, void *resp_raw, void *ctx) {
    (void)req_raw;
    (void)resp_raw;
    (void)ctx;
    return false;
}

struct worker_thread_ctx {
    PersistExchange4 *ex;
    rt_batch_os_wait_config wait_cfg;
    uint64_t total_amount;
    uint32_t target_items;
    uint32_t fatal_rc;
};

void *cold_worker_thread_main(void *raw) {
    auto *w = static_cast<worker_thread_ctx *>(raw);
    uint32_t done = 0u;
    while (done < w->target_items) {
        uint32_t batch_done = 0u;
        vbatch_status_t rc = vbatch_cold_drain_batch(
            w->ex, 4u, persist_handler_ok, &w->total_amount,
            rt_batch_os_yield_or_sleep_cold, &w->wait_cfg, &batch_done);
        done += batch_done;
        if (rc == VBATCH_ERR_QUEUE_FULL) {
            // Completion ring momentarily full; yield/sleep on cold side until steady polls
            rt_batch_os_yield_or_sleep_cold(&w->wait_cfg);
            continue;
        }
        if (rc != VBATCH_OK) {
            __atomic_store_n(&w->fatal_rc, static_cast<uint32_t>(rc), __ATOMIC_RELEASE);
            break;
        }
    }
    return nullptr;
}

} // namespace

TEST_GROUP(VstdBatchTests) {};

TEST(VstdBatchTests, TwoThreadSteadyToColdBatchRoundtripCompletesDeterministically) {
    static constexpr uint32_t kTotalItems = 16u; // 4x ring capacity -> exercises bidirectional backpressure
    for (uint32_t trial = 0u; trial < 20u; ++trial) {
        PersistExchange4 ex;
        CHECK_EQUAL(VBATCH_OK, vbatch_exchange_init(&ex));

        worker_thread_ctx wctx = {
            .ex = &ex,
            .wait_cfg = { .sleep_ns = 1000u, .reserved_pad = 0u, .wait_calls = 0ULL },
            .total_amount = 0ULL,
            .target_items = kTotalItems,
            .fatal_rc = 0u
        };

        pthread_t worker_tid;
        CHECK_EQUAL(0, pthread_create(&worker_tid, nullptr, cold_worker_thread_main, &wctx));

        persist_resp completed[kTotalItems] = {};
        uint32_t total_completed = 0u;
        uint32_t submitted = 0u;

        while (submitted < kTotalItems || total_completed < kTotalItems) {
            CHECK_EQUAL(0u, __atomic_load_n(&wctx.fatal_rc, __ATOMIC_ACQUIRE));
            if (submitted < kTotalItems) {
                persist_req r = {
                    .seq = submitted + 1ULL,
                    .amount = (submitted + 1u) * 10u,
                    .flags = 0u
                };
                if (vbatch_submit_steady(&ex, r) == VBATCH_OK) {
                    submitted++;
                }
            }
            persist_resp tmp[4];
            uint32_t drained = 0u;
            CHECK_EQUAL(VBATCH_OK, vbatch_poll_completions_steady(&ex, tmp, 4u, &drained));
            for (uint32_t i = 0u; i < drained; ++i) {
                completed[total_completed++] = tmp[i];
            }
        }

        CHECK_EQUAL(0, pthread_join(worker_tid, nullptr));
        CHECK_EQUAL(0u, wctx.fatal_rc);
        CHECK_EQUAL(1360ULL, wctx.total_amount); // sum_{k=1..16} 10*k = 10 * 136 = 1360
        CHECK_EQUAL(kTotalItems, total_completed);
        for (uint32_t i = 0u; i < kTotalItems; ++i) {
            CHECK_EQUAL(i + 1ULL, completed[i].seq);
            CHECK_EQUAL(200u, completed[i].status_code);
            CHECK_EQUAL(((i + 1u) * 10u) ^ 0x5A5Au, completed[i].checksum);
        }
    }
}

TEST(VstdBatchTests, GuardBranchesQueueFullHandlerFailureAndWaitModes) {
    PersistExchange4 ex;
    PersistExchange4 *null_ex = nullptr;

    CHECK_EQUAL(VBATCH_ERR_INVALID_ARG, vbatch_exchange_init(null_ex));
    CHECK_EQUAL(VBATCH_OK, vbatch_exchange_init(&ex));

    persist_req req = { 1ULL, 50u, 0u };
    CHECK_EQUAL(VBATCH_ERR_INVALID_ARG, vbatch_submit_steady(null_ex, req));

    // Fill all 4 outbound request slots -> 5th returns VBATCH_ERR_QUEUE_FULL
    for (uint32_t i = 0u; i < 4u; ++i) {
        req.seq = i + 1ULL;
        CHECK_EQUAL(VBATCH_OK, vbatch_submit_steady(&ex, req));
    }
    CHECK_EQUAL(VBATCH_ERR_QUEUE_FULL, vbatch_submit_steady(&ex, req));

    // Poll completions invalid args
    persist_resp resps[4];
    uint32_t drained = 99u;
    CHECK_EQUAL(VBATCH_ERR_INVALID_ARG, vbatch_poll_completions_steady(null_ex, resps, 4u, &drained));
    CHECK_EQUAL(VBATCH_ERR_INVALID_ARG, vbatch_poll_completions_steady(&ex, nullptr, 4u, &drained));
    CHECK_EQUAL(VBATCH_ERR_INVALID_ARG, vbatch_poll_completions_steady(&ex, resps, 0u, &drained));
    CHECK_EQUAL(VBATCH_OK, vbatch_poll_completions_steady(&ex, resps, 4u, nullptr));

    // Cold drain invalid args
    CHECK_EQUAL(VBATCH_ERR_INVALID_ARG,
                vbatch_cold_drain_batch(null_ex, 4u, persist_handler_ok, nullptr, nullptr, nullptr, nullptr));
    CHECK_EQUAL(VBATCH_ERR_INVALID_ARG,
                vbatch_cold_drain_batch(&ex, 0u, persist_handler_ok, nullptr, nullptr, nullptr, nullptr));
    CHECK_EQUAL(VBATCH_ERR_INVALID_ARG,
                vbatch_cold_drain_batch(&ex, 4u, nullptr, nullptr, nullptr, nullptr, nullptr));

    // Handler failure returns VBATCH_ERR_HANDLER_FAILED
    CHECK_EQUAL(VBATCH_ERR_HANDLER_FAILED,
                vbatch_cold_drain_batch(&ex, 1u, persist_handler_fail, nullptr, nullptr, nullptr, &drained));
    CHECK_EQUAL(0u, drained);

    // Drain remaining 3 requests successfully; then try draining 1 more when resp_chan is full
    CHECK_EQUAL(VBATCH_OK,
                vbatch_cold_drain_batch(&ex, 3u, persist_handler_ok, nullptr, nullptr, nullptr, &drained));
    CHECK_EQUAL(3u, drained);

    // Submit 2 more requests, drain 1 (resp_chan now has 4 items = full!), next drain hits QUEUE_FULL on resp_chan
    CHECK_EQUAL(VBATCH_OK, vbatch_submit_steady(&ex, req));
    CHECK_EQUAL(VBATCH_OK, vbatch_submit_steady(&ex, req));
    CHECK_EQUAL(VBATCH_OK,
                vbatch_cold_drain_batch(&ex, 1u, persist_handler_ok, nullptr, nullptr, nullptr, nullptr));
    CHECK_EQUAL(VBATCH_ERR_QUEUE_FULL,
                vbatch_cold_drain_batch(&ex, 1u, persist_handler_ok, nullptr, nullptr, nullptr, &drained));

    // Drain completions, drain last request, then test empty-queue wait_fn (both NULL and yield/sleep)
    CHECK_EQUAL(VBATCH_OK, vbatch_poll_completions_steady(&ex, resps, 4u, &drained));
    CHECK_EQUAL(4u, drained);
    CHECK_EQUAL(VBATCH_OK,
                vbatch_cold_drain_batch(&ex, 4u, persist_handler_ok, nullptr, nullptr, nullptr, &drained));
    CHECK_EQUAL(1u, drained);
    CHECK_EQUAL(VBATCH_OK, vbatch_poll_completions_steady(&ex, resps, 4u, &drained));
    CHECK_EQUAL(1u, drained);

    // Empty queue with NULL wait_fn
    CHECK_EQUAL(VBATCH_OK,
                vbatch_cold_drain_batch(&ex, 4u, persist_handler_ok, nullptr, nullptr, nullptr, &drained));
    CHECK_EQUAL(0u, drained);

    // Empty queue with hosted yield (sleep_ns == 0) and nanosleep (sleep_ns > 0) + NULL wait_ctx
    rt_batch_os_wait_config yield_cfg = { .sleep_ns = 0u, .reserved_pad = 0u, .wait_calls = 0ULL };
    CHECK_EQUAL(VBATCH_OK,
                vbatch_cold_drain_batch(&ex, 4u, persist_handler_ok, nullptr,
                                        rt_batch_os_yield_or_sleep_cold, &yield_cfg, &drained));
    CHECK_EQUAL(1ULL, yield_cfg.wait_calls);

    rt_batch_os_wait_config sleep_cfg = { .sleep_ns = 1000u, .reserved_pad = 0u, .wait_calls = 0ULL };
    CHECK_EQUAL(VBATCH_OK,
                vbatch_cold_drain_batch(&ex, 4u, persist_handler_ok, nullptr,
                                        rt_batch_os_yield_or_sleep_cold, &sleep_cfg, &drained));
    CHECK_EQUAL(1ULL, sleep_cfg.wait_calls);

    rt_batch_os_yield_or_sleep_cold(nullptr);
}
