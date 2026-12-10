#include "CppUTest/TestHarness.h"
#include <string.h>

extern "C" {
#include "veriobjc_runtime.h"
}

// Hosted vs. bare-metal shim journal-equivalence probes (Task 7f.2 & Step 8 OO Migration)
struct hft_batch_drain_metrics {
    uint32_t first_drained;
    uint32_t second_drained;
    uint64_t wait_calls;
    uint64_t persisted_lots;
    uint16_t acked_batches;
    uint16_t _pad;
    uint32_t best_bid_lots;
};
extern "C" int hft_probe_batch_drain_hosted_metrics(
    uint8_t *out_buf, size_t cap, size_t *out_len, struct hft_batch_drain_metrics *out_metrics);
extern "C" int hft_probe_batch_drain_baremetal_metrics(
    uint8_t *out_buf, size_t cap, size_t *out_len, struct hft_batch_drain_metrics *out_metrics);
extern "C" int hft_probe_batch_drain_hosted_journal(uint8_t *out_buf, size_t cap, size_t *out_len);
extern "C" int hft_probe_batch_drain_baremetal_journal(uint8_t *out_buf, size_t cap, size_t *out_len);
extern "C" int hft_probe_ckpt_replay_hosted_journal(uint8_t *out_buf, size_t cap, size_t *out_len);
extern "C" int hft_probe_ckpt_replay_baremetal_journal(uint8_t *out_buf, size_t cap, size_t *out_len);
extern "C" void hft_probe_hosted_full_replay_summary_on_dirty_out(
    const uint8_t *jnl_buf, size_t jnl_len,
    uint32_t *out_status, uint32_t *out_records_replayed, uint32_t *out_final_hash);
extern "C" void hft_probe_baremetal_full_replay_summary_on_dirty_out(
    const uint8_t *jnl_buf, size_t jnl_len,
    uint32_t *out_status, uint32_t *out_records_replayed, uint32_t *out_final_hash);
extern "C" void hft_probe_hosted_ckpt_replay_summary_on_dirty_out(
    uint32_t *out_status, uint32_t *out_records_replayed, uint32_t *out_final_hash);
extern "C" void hft_probe_baremetal_ckpt_replay_summary_on_dirty_out(
    uint32_t *out_status, uint32_t *out_records_replayed, uint32_t *out_final_hash);

// Direct entrypoints to rt/src/veriobjc_mem.c via standard C symbols linked from libveriobjc_rt.a
extern "C" void *memcpy(void *dst, const void *src, size_t n);
extern "C" void *memset(void *dst, int c, size_t n);
extern "C" void *memmove(void *dst, const void *src, size_t n);
extern "C" int memcmp(const void *s1, const void *s2, size_t n);

TEST_GROUP(RtFreestandingMemTests) {};

TEST(RtFreestandingMemTests, AbiVersionBumpedTo2AndFreestandingMemPrimitivesCoverAllPaths) {
    CHECK_EQUAL(2u, veriobjc_rt_abi_version);

    void *(*volatile fn_memcpy)(void *, const void *, size_t) = &memcpy;
    void *(*volatile fn_memset)(void *, int, size_t) = &memset;
    void *(*volatile fn_memmove)(void *, const void *, size_t) = &memmove;
    int (*volatile fn_memcmp)(const void *, const void *, size_t) = &memcmp;

    uint8_t buf[32];
    void *mset_ret = fn_memset(buf, 0xA5, sizeof(buf));
    POINTERS_EQUAL(buf, mset_ret);
    for (size_t i = 0u; i < sizeof(buf); ++i) {
        CHECK_EQUAL(0xA5u, buf[i]);
    }
    // Zero-length memset
    POINTERS_EQUAL(buf, fn_memset(buf, 0x00, 0u));
    CHECK_EQUAL(0xA5u, buf[0]);

    // Non-overlapping memcpy + zero-length memcpy
    const uint8_t src[8] = { 10u, 20u, 30u, 40u, 50u, 60u, 70u, 80u };
    uint8_t dst[8] = {};
    void *mcpy_ret = fn_memcpy(dst, src, sizeof(src));
    POINTERS_EQUAL(dst, mcpy_ret);
    CHECK_EQUAL(0, fn_memcmp(dst, src, sizeof(src)));
    POINTERS_EQUAL(dst, fn_memcpy(dst, src, 0u));

    // memmove: forward copy (dst < src, overlapping), backward copy (dst > src, overlapping),
    //          identical pointer (dst == src), and zero-length (n == 0)
    uint8_t ov1[12] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 };
    POINTERS_EQUAL(ov1, fn_memmove(ov1, ov1 + 2, 8u));
    const uint8_t exp_fwd[8] = { 3, 4, 5, 6, 7, 8, 9, 10 };
    CHECK_EQUAL(0, fn_memcmp(ov1, exp_fwd, 8u));

    uint8_t ov2[12] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 };
    POINTERS_EQUAL(ov2 + 2, fn_memmove(ov2 + 2, ov2, 8u));
    const uint8_t exp_bwd[10] = { 1, 2, 1, 2, 3, 4, 5, 6, 7, 8 };
    CHECK_EQUAL(0, fn_memcmp(ov2, exp_bwd, 10u));

    POINTERS_EQUAL(ov2, fn_memmove(ov2, ov2, 8u));
    POINTERS_EQUAL(ov2, fn_memmove(ov2, ov2 + 1, 0u));

    // memcmp: equal, < 0, > 0, unsigned char semantics (0x80 > 0x7F), and n == 0
    const uint8_t hi_byte[2] = { 0x42u, 0x80u };
    const uint8_t lo_byte[2] = { 0x42u, 0x7Fu };
    CHECK_EQUAL(0, fn_memcmp(hi_byte, lo_byte, 0u));
    CHECK_EQUAL(0, fn_memcmp(hi_byte, hi_byte, 2u));
    CHECK_TRUE(fn_memcmp(lo_byte, hi_byte, 2u) < 0);
    CHECK_TRUE(fn_memcmp(hi_byte, lo_byte, 2u) > 0);
}

TEST(RtFreestandingMemTests, HostedAndBareMetalShimsEmitIdenticalJournalBytes) {
    alignas(8) uint8_t jnl_hosted_batch[8192];
    alignas(8) uint8_t jnl_bm_batch[8192];
    size_t len_hosted_batch = 0u;
    size_t len_bm_batch = 0u;
    struct hft_batch_drain_metrics m_hosted = {};
    struct hft_batch_drain_metrics m_bm     = {};

    CHECK_EQUAL(0, hft_probe_batch_drain_hosted_metrics(
                       jnl_hosted_batch, sizeof(jnl_hosted_batch), &len_hosted_batch, &m_hosted));
    CHECK_EQUAL(0, hft_probe_batch_drain_baremetal_metrics(
                       jnl_bm_batch, sizeof(jnl_bm_batch), &len_bm_batch, &m_bm));
    CHECK_EQUAL(2u, m_hosted.first_drained);
    CHECK_EQUAL(0u, m_hosted.second_drained);
    CHECK_EQUAL(1ULL, m_hosted.wait_calls);
    CHECK_EQUAL(75ULL, m_hosted.persisted_lots);
    CHECK_EQUAL(2u, m_hosted.acked_batches);
    CHECK_EQUAL(25u, m_hosted.best_bid_lots);
    CHECK_EQUAL(m_hosted.first_drained, m_bm.first_drained);
    CHECK_EQUAL(m_hosted.second_drained, m_bm.second_drained);
    CHECK_EQUAL(m_hosted.wait_calls, m_bm.wait_calls);
    CHECK_EQUAL(m_hosted.persisted_lots, m_bm.persisted_lots);
    CHECK_EQUAL(m_hosted.acked_batches, m_bm.acked_batches);
    CHECK_EQUAL(m_hosted.best_bid_lots, m_bm.best_bid_lots);
    CHECK_TRUE(len_hosted_batch > sizeof(struct veriobjc_tape_header));
    CHECK_EQUAL(len_hosted_batch, len_bm_batch);
    CHECK_EQUAL(0, memcmp(jnl_hosted_batch, jnl_bm_batch, len_hosted_batch));

    alignas(8) uint8_t jnl_hosted_ckpt[8192];
    alignas(8) uint8_t jnl_bm_ckpt[8192];
    size_t len_hosted_ckpt = 0u;
    size_t len_bm_ckpt = 0u;

    // Spray descending non-zero stack residue across the callee frame region so any
    // uninitialized local `hft_shim_replay_summary` (`rep_c2` at lower %rsp, `rep_c1` and
    // `rep_full` at higher %rsp) deterministically catches uninitialized `out_sum` bugs.
    auto spray_descending_stack_residue = []() __attribute__((noinline)) {
        volatile uint32_t dirty_frame[192];
        for (uint32_t i = 0u; i < 192u; ++i) {
            dirty_frame[i] = (200u - i) * 1024u;
        }
    };

    spray_descending_stack_residue();
    CHECK_EQUAL(0, hft_probe_ckpt_replay_hosted_journal(
                       jnl_hosted_ckpt, sizeof(jnl_hosted_ckpt), &len_hosted_ckpt));
    spray_descending_stack_residue();
    CHECK_EQUAL(0, hft_probe_ckpt_replay_baremetal_journal(
                       jnl_bm_ckpt, sizeof(jnl_bm_ckpt), &len_bm_ckpt));
    CHECK_TRUE(len_hosted_ckpt > sizeof(struct veriobjc_tape_header));
    CHECK_EQUAL(len_hosted_ckpt, len_bm_ckpt);
    CHECK_EQUAL(0, memcmp(jnl_hosted_ckpt, jnl_bm_ckpt, len_hosted_ckpt));

    uint32_t hosted_st = 99u, hosted_recs = 0u, hosted_hash = 0u;
    uint32_t bm_st     = 99u, bm_recs     = 0u, bm_hash     = 0u;
    hft_probe_hosted_full_replay_summary_on_dirty_out(
        jnl_hosted_ckpt, len_hosted_ckpt, &hosted_st, &hosted_recs, &hosted_hash);
    hft_probe_baremetal_full_replay_summary_on_dirty_out(
        jnl_bm_ckpt, len_bm_ckpt, &bm_st, &bm_recs, &bm_hash);
    CHECK_EQUAL(0u, hosted_st);
    CHECK_EQUAL(hosted_st, bm_st);
    CHECK_EQUAL(hosted_recs, bm_recs);
    CHECK_EQUAL(hosted_hash, bm_hash);

    uint32_t hosted_ck_st = 99u, hosted_ck_recs = 0u, hosted_ck_hash = 0u;
    uint32_t bm_ck_st     = 99u, bm_ck_recs     = 0u, bm_ck_hash     = 0u;
    hft_probe_hosted_ckpt_replay_summary_on_dirty_out(
        &hosted_ck_st, &hosted_ck_recs, &hosted_ck_hash);
    hft_probe_baremetal_ckpt_replay_summary_on_dirty_out(
        &bm_ck_st, &bm_ck_recs, &bm_ck_hash);
    CHECK_EQUAL(0u, hosted_ck_st);
    CHECK_EQUAL(1u, hosted_ck_recs);
    CHECK_EQUAL(hosted_ck_st, bm_ck_st);
    CHECK_EQUAL(hosted_ck_recs, bm_ck_recs);
    CHECK_EQUAL(hosted_ck_hash, bm_ck_hash);
}
