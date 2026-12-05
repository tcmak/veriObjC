#include "CppUTest/TestHarness.h"
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>

extern "C" {
#include "veriobjc_runtime.h"
#include <vstd/channel.h>
#include <vstd/io.h>
#include <vstd/journal.h>
#include <host/bench_harness.h>
#include <host/journal_replay.h>
}

namespace {

std::vector<uint8_t> load_journal_fixture(const char *rel_path) {
    std::string full = std::string(VERIOBJC_SOURCE_DIR) + "/" + rel_path;
    FILE *fp = fopen(full.c_str(), "rb");
    CHECK_TEXT(fp != nullptr, full.c_str());
    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    std::vector<uint8_t> out(static_cast<size_t>(sz));
    if (sz > 0) {
        size_t n = fread(out.data(), 1, static_cast<size_t>(sz), fp);
        LONGS_EQUAL(static_cast<size_t>(sz), n);
    }
    fclose(fp);
    return out;
}

} // namespace

// Deterministic state machine for Run -> Journal -> Replay bit-exact verification
struct __attribute__((annotate("objc_flat"))) jnl_order_cmd {
    uint32_t acct_id;
    int32_t  delta_qty;
};

struct __attribute__((annotate("objc_flat"))) jnl_book_state {
    uint64_t last_tick;
    int64_t  net_position;
    uint32_t spsc_events;
    uint32_t dma_bytes_checksum;
};

static constexpr uint16_t TAG_BOOK_STATE = 0x7A50u;

vspsc_channel_def(JnlCmdChan, struct jnl_order_cmd, 8);
vdma_ring_def(JnlDmaRing, 16, 8);
vjournal_def(TestJournal8, 8);

static void apply_book_event(struct jnl_book_state *st,
                             uint64_t tick_raw,
                             uint16_t source_kind,
                             const uint8_t *payload,
                             uint32_t payload_len) {
    st->last_tick = tick_raw;
    if (source_kind == VJOURNAL_SRC_SPSC && payload_len == sizeof(struct jnl_order_cmd)) {
        struct jnl_order_cmd cmd;
        memcpy(&cmd, payload, sizeof(cmd));
        st->net_position += (int64_t)cmd.delta_qty + (int64_t)cmd.acct_id;
        st->spsc_events++;
    } else if (source_kind == VJOURNAL_SRC_DMA_RING) {
        for (uint32_t i = 0u; i < payload_len; ++i) {
            st->dma_bytes_checksum = (st->dma_bytes_checksum * 33u) ^ (uint32_t)payload[i];
        }
    }
}

static bool replay_book_callback(const struct veriobjc_journal_record_v1 *rec, void *ctx) {
    struct jnl_book_state *st = (struct jnl_book_state *)ctx;
    apply_book_event(st, rec->tick_raw, rec->source_kind, rec->payload, rec->payload_len);
    return true;
}

static bool failing_user_callback(const struct veriobjc_journal_record_v1 *rec, void *ctx) {
    (void)rec;
    (void)ctx;
    return false;
}

TEST_GROUP(VstdJournalGroup) {};

TEST(VstdJournalGroup, OverheadContractAndBenchArtifactCollection) {
    UNSIGNED_LONGS_EQUAL(64u, sizeof(struct veriobjc_journal_record_v1));
    UNSIGNED_LONGS_EQUAL(64u, VJOURNAL_RECORD_BYTES);
    UNSIGNED_LONGS_EQUAL(32u, VJOURNAL_RECORD_META_BYTES);
    UNSIGNED_LONGS_EQUAL(32u, VJOURNAL_RECORD_PAYLOAD_CAP);
    UNSIGNED_LONGS_EQUAL(sizeof(struct veriobjc_tape_header), VJOURNAL_TAPE_HEADER_BYTES);

    // Collect raw cycle artifact for 16 journal appends via host bench_harness (claim nothing)
    TestJournal8 jnl;
    uint64_t samples[16];
    uint8_t msg[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    for (uint32_t s = 0u; s < 16u; ++s) {
        vjournal_init(&jnl, (vticks){ .raw = 0ULL });
        uint64_t c0 = rt_bench_read_cycles();
        (void)vjournal_append_raw(&jnl, (vticks){ .raw = (uint64_t)(s + 1u) },
                                  VJOURNAL_SRC_SPSC, 1u, msg, 8u);
        uint64_t c1 = rt_bench_read_cycles();
        samples[s] = (c1 >= c0) ? (c1 - c0) : 0ULL;
    }
    struct rt_bench_stats stats;
    CHECK_TRUE(rt_bench_compute_stats(samples, 16u, 0ULL, &stats));
    CHECK_TRUE(stats.max_cycles >= stats.min_cycles);
}

TEST(VstdJournalGroup, AppendGuardsCapacityAndClockRegression) {
    TestJournal8 jnl;
    vjournal_init(&jnl, (vticks){ .raw = 10ULL });
    UNSIGNED_LONGS_EQUAL(0u, jnl.core.count);
    UNSIGNED_LONGS_EQUAL(8u, jnl.core.capacity);
    UNSIGNED_LONGS_EQUAL(VERIOBJC_JOURNAL_GENESIS_HASH, jnl.core.head_hash);

    // Null & invalid argument guards
    vjournal_init((TestJournal8 *)NULL, (vticks){ .raw = 0ULL });
    uint8_t data4[4] = { 0x10u, 0x20u, 0x30u, 0x40u };
    CHECK_EQUAL(VJOURNAL_ERR_INVALID_ARG,
                vjournal_append_raw((TestJournal8 *)NULL, (vticks){ .raw = 10ULL },
                                    VJOURNAL_SRC_SPSC, 0u, data4, 4u));
    CHECK_EQUAL(VJOURNAL_ERR_INVALID_ARG,
                vjournal_append_raw(&jnl, (vticks){ .raw = 10ULL },
                                    0u, 0u, data4, 4u));
    CHECK_EQUAL(VJOURNAL_ERR_INVALID_ARG,
                vjournal_append_raw(&jnl, (vticks){ .raw = 10ULL },
                                    99u, 0u, data4, 4u));
    CHECK_EQUAL(VJOURNAL_ERR_INVALID_ARG,
                vjournal_append_raw(&jnl, (vticks){ .raw = 10ULL },
                                    VJOURNAL_SRC_SPSC, 0u, NULL, 4u));
    // Zero-length payload with NULL pointer is valid
    CHECK_EQUAL(VJOURNAL_OK,
                vjournal_append_raw(&jnl, (vticks){ .raw = 10ULL },
                                    VJOURNAL_SRC_DMA_RING, 2u, NULL, 0u));

    // Payload exceeding 32B inline cap fails closed
    uint8_t big[33] = { 0 };
    CHECK_EQUAL(VJOURNAL_ERR_PAYLOAD_TOO_LARGE,
                vjournal_append_raw(&jnl, (vticks){ .raw = 11ULL },
                                    VJOURNAL_SRC_DMA_RING, 2u, big, 33u));

    // Clock regression fails closed
    CHECK_EQUAL(VJOURNAL_ERR_CLOCK_REGRESSION,
                vjournal_append_raw(&jnl, (vticks){ .raw = 9ULL },
                                    VJOURNAL_SRC_SPSC, 0u, data4, 4u));

    // Fill remaining 7 slots up to capacity 8
    for (uint32_t i = 1u; i < 8u; ++i) {
        CHECK_EQUAL(VJOURNAL_OK,
                    vjournal_append_raw(&jnl, (vticks){ .raw = 10ULL + i },
                                        VJOURNAL_SRC_SPSC, 0u, data4, 4u));
    }
    // 9th append fails closed with VJOURNAL_ERR_CAPACITY_FULL
    CHECK_EQUAL(VJOURNAL_ERR_CAPACITY_FULL,
                vjournal_append_raw(&jnl, (vticks){ .raw = 30ULL },
                                    VJOURNAL_SRC_SPSC, 0u, data4, 4u));
}

TEST(VstdJournalGroup, RunJournalReplayBitExactAndDivergenceDiagnostic) {
    JnlCmdChan chan;
    JnlDmaRing ring;
    TestJournal8 jnl;
    vspsc_channel_init(&chan);
    vdma_ring_init(&ring);
    vjournal_init(&jnl, (vticks){ .raw = 0ULL });

    // Live run: record SPSC sends & DMA submits into journal and apply to live state
    struct jnl_order_cmd c1 = { .acct_id = 7u, .delta_qty = 100 };
    struct jnl_order_cmd c2 = { .acct_id = 7u, .delta_qty = -25 };
    const uint8_t frame6[6] = { 0xDEu, 0xADu, 0xBEu, 0xEFu, 0x01u, 0x02u };

    CHECK_EQUAL(VJOURNAL_OK, vjournal_send_spsc(&jnl, (vticks){ .raw = 10ULL }, 1u, &chan, c1));
    CHECK_EQUAL(VJOURNAL_OK, vjournal_submit_dma(&jnl, (vticks){ .raw = 20ULL }, 2u, &ring, frame6, 6u));
    CHECK_EQUAL(VJOURNAL_OK, vjournal_send_spsc(&jnl, (vticks){ .raw = 30ULL }, 1u, &chan, c2));

    // Drain live SPSC + DMA ring into live_state
    struct jnl_book_state live_state;
    memset(&live_state, 0, sizeof(live_state));
    struct jnl_order_cmd popped;
    uint8_t rx_buf[16];
    uint32_t rx_len = 0u;

    CHECK_TRUE(vspsc_channel_recv(&chan, &popped));
    apply_book_event(&live_state, 10ULL, VJOURNAL_SRC_SPSC, (const uint8_t *)&popped, sizeof(popped));
    CHECK_TRUE(vdma_ring_poll(&ring, rx_buf, sizeof(rx_buf), &rx_len));
    apply_book_event(&live_state, 20ULL, VJOURNAL_SRC_DMA_RING, rx_buf, rx_len);
    CHECK_TRUE(vspsc_channel_recv(&chan, &popped));
    apply_book_event(&live_state, 30ULL, VJOURNAL_SRC_SPSC, (const uint8_t *)&popped, sizeof(popped));

    // Serialize live final state and journal to VOBJ v1 wire buffers
    alignas(8) uint8_t live_state_vobj[128];
    size_t state_bytes = veriobjc_to_bytes(&live_state, sizeof(live_state), 1u,
                                           TAG_BOOK_STATE, live_state_vobj, sizeof(live_state_vobj));
    CHECK(state_bytes > sizeof(struct veriobjc_tape_header));

    alignas(8) uint8_t jnl_wire[1024];
    size_t jnl_bytes = 0u;
    CHECK_EQUAL(VJOURNAL_OK, vjournal_to_bytes(&jnl, jnl_wire, sizeof(jnl_wire), &jnl_bytes));
    UNSIGNED_LONGS_EQUAL(sizeof(struct veriobjc_tape_header) + 3u * 64u, jnl_bytes);

    // Validate wire journal via vstd helper
    uint32_t validated_cnt = 0u;
    uint32_t final_hash = 0u;
    CHECK_EQUAL(VJOURNAL_OK,
                vjournal_validate_bytes(jnl_wire, jnl_bytes, &validated_cnt, &final_hash));
    UNSIGNED_LONGS_EQUAL(3u, validated_cnt);
    UNSIGNED_LONGS_EQUAL(jnl.core.head_hash, final_hash);

    // Host Replay Harness: replay from journal wire image into fresh state & bit-compare VOBJ v1!
    struct jnl_book_state replayed_state;
    memset(&replayed_state, 0, sizeof(replayed_state));
    struct rt_journal_replay_report rep;

    enum rt_journal_replay_status rrc = rt_journal_replay_and_verify_vobj(
        jnl_wire, jnl_bytes,
        replay_book_callback, &replayed_state,
        &replayed_state, sizeof(replayed_state), 1u, TAG_BOOK_STATE,
        live_state_vobj, state_bytes,
        &rep);
    CHECK_EQUAL(RT_JOURNAL_REPLAY_OK, rrc);
    UNSIGNED_LONGS_EQUAL(3u, rep.records_replayed);
    UNSIGNED_LONGS_EQUAL(jnl.core.head_hash, rep.final_chain_hash);
    LONGS_EQUAL(0, memcmp(&live_state, &replayed_state, sizeof(live_state)));

    // Inject 1-bit state divergence into expected VOBJ state -> must fail closed with named diagnostic!
    uint8_t divergent_state_vobj[128];
    memcpy(divergent_state_vobj, live_state_vobj, state_bytes);
    struct jnl_book_state altered = live_state;
    altered.net_position += 1;
    size_t alt_bytes = veriobjc_to_bytes(&altered, sizeof(altered), 1u,
                                         TAG_BOOK_STATE, divergent_state_vobj, sizeof(divergent_state_vobj));
    UNSIGNED_LONGS_EQUAL(state_bytes, alt_bytes);

    memset(&replayed_state, 0, sizeof(replayed_state));
    rrc = rt_journal_replay_and_verify_vobj(
        jnl_wire, jnl_bytes,
        replay_book_callback, &replayed_state,
        &replayed_state, sizeof(replayed_state), 1u, TAG_BOOK_STATE,
        divergent_state_vobj, alt_bytes,
        &rep);
    CHECK_EQUAL(RT_JOURNAL_REPLAY_ERR_STATE_DIVERGENCE, rrc);
    STRCMP_CONTAINS("VeriObjC Journal Replay Divergence", rep.diagnostic);
    STRCMP_CONTAINS("records=3", rep.diagnostic);

    // Exhaustive single-byte mutation fuzz across every byte of jnl_wire
    for (size_t i = 0u; i < jnl_bytes; ++i) {
        uint8_t mut[1024];
        memcpy(mut, jnl_wire, jnl_bytes);
        mut[i] ^= 0x01u;
        CHECK(vjournal_validate_bytes(mut, jnl_bytes, NULL, NULL) != VJOURNAL_OK);
        memset(&replayed_state, 0, sizeof(replayed_state));
        CHECK(rt_journal_replay_and_verify_vobj(
                  mut, jnl_bytes,
                  replay_book_callback, &replayed_state,
                  &replayed_state, sizeof(replayed_state), 1u, TAG_BOOK_STATE,
                  live_state_vobj, state_bytes,
                  &rep) != RT_JOURNAL_REPLAY_OK);
    }
}

TEST(VstdJournalGroup, GoldenCorpusAcceptRejectAndEdgeCoverage) {
    // 1. Accept corpus: spsc_dma_3event.bin + spsc_dma_3event_state.bin & empty_0event.bin
    std::vector<uint8_t> jnl3 = load_journal_fixture("fixtures/journal_v1/accept/spsc_dma_3event.bin");
    std::vector<uint8_t> st3 = load_journal_fixture("fixtures/journal_v1/accept/spsc_dma_3event_state.bin");

    struct jnl_book_state replayed;
    memset(&replayed, 0, sizeof(replayed));
    struct rt_journal_replay_report rep;
    CHECK_EQUAL(RT_JOURNAL_REPLAY_OK,
                rt_journal_replay_and_verify_vobj(
                    jnl3.data(), jnl3.size(),
                    replay_book_callback, &replayed,
                    &replayed, sizeof(replayed), 1u, TAG_BOOK_STATE,
                    st3.data(), st3.size(),
                    &rep));
    UNSIGNED_LONGS_EQUAL(3u, rep.records_replayed);

    std::vector<uint8_t> jnl0 = load_journal_fixture("fixtures/journal_v1/accept/empty_0event.bin");
    uint32_t cnt0 = 99u;
    CHECK_EQUAL(VJOURNAL_OK, vjournal_validate_bytes(jnl0.data(), jnl0.size(), &cnt0, NULL));
    CHECK_EQUAL(VJOURNAL_OK, vjournal_validate_bytes(jnl0.data(), jnl0.size(), NULL, NULL));
    UNSIGNED_LONGS_EQUAL(0u, cnt0);

    // 2. Reject corpus: every malformed / tampered fixture produces its exact fail-closed code
    struct RejectCase {
        const char *path;
        enum rt_journal_replay_status expected_replay_err;
        vjournal_status_t expected_vstd_err;
    };
    const RejectCase rejects[6] = {
        { "fixtures/journal_v1/reject/bad_tape_magic.bin",
          RT_JOURNAL_REPLAY_ERR_TAPE_FRAME, VJOURNAL_ERR_TAPE_FRAME },
        { "fixtures/journal_v1/reject/bad_tape_checksum.bin",
          RT_JOURNAL_REPLAY_ERR_TAPE_FRAME, VJOURNAL_ERR_TAPE_FRAME },
        { "fixtures/journal_v1/reject/broken_chain_hash.bin",
          RT_JOURNAL_REPLAY_ERR_CHAIN_HASH, VJOURNAL_ERR_CHAIN_HASH },
        { "fixtures/journal_v1/reject/seq_gap_tampered.bin",
          RT_JOURNAL_REPLAY_ERR_SEQ_GAP, VJOURNAL_ERR_SEQ_GAP },
        { "fixtures/journal_v1/reject/clock_regression.bin",
          RT_JOURNAL_REPLAY_ERR_CLOCK_REGRESSION, VJOURNAL_ERR_CLOCK_REGRESSION },
        { "fixtures/journal_v1/reject/bad_payload_len.bin",
          RT_JOURNAL_REPLAY_ERR_PAYLOAD_LEN, VJOURNAL_ERR_PAYLOAD_TOO_LARGE },
    };

    for (size_t i = 0u; i < 6u; ++i) {
        std::vector<uint8_t> bad = load_journal_fixture(rejects[i].path);
        CHECK_EQUAL(rejects[i].expected_vstd_err,
                    vjournal_validate_bytes(bad.data(), bad.size(), NULL, NULL));
        memset(&replayed, 0, sizeof(replayed));
        CHECK_EQUAL(rejects[i].expected_replay_err,
                    rt_journal_replay_and_verify_vobj(
                        bad.data(), bad.size(),
                        replay_book_callback, &replayed,
                        &replayed, sizeof(replayed), 1u, TAG_BOOK_STATE,
                        st3.data(), st3.size(),
                        &rep));
    }

    // Divergent state golden reject fixture
    std::vector<uint8_t> bad_st = load_journal_fixture("fixtures/journal_v1/reject/divergent_expected_state.bin");
    memset(&replayed, 0, sizeof(replayed));
    CHECK_EQUAL(RT_JOURNAL_REPLAY_ERR_STATE_DIVERGENCE,
                rt_journal_replay_and_verify_vobj(
                    jnl3.data(), jnl3.size(),
                    replay_book_callback, &replayed,
                    &replayed, sizeof(replayed), 1u, TAG_BOOK_STATE,
                    bad_st.data(), bad_st.size(),
                    &rep));

    // Additional edge coverage on wrappers, full channels/rings, and serialization buffers
    JnlCmdChan full_chan;
    vspsc_channel_init(&full_chan);
    JnlDmaRing full_ring;
    vdma_ring_init(&full_ring);
    TestJournal8 ej;
    vjournal_init(&ej, (vticks){ .raw = 0ULL });

    struct jnl_order_cmd dummy_cmd = { .acct_id = 1u, .delta_qty = 1 };
    CHECK_EQUAL(VJOURNAL_ERR_INVALID_ARG,
                vjournal_send_spsc((TestJournal8 *)NULL, (vticks){ .raw = 1ULL }, 1u, &full_chan, dummy_cmd));
    CHECK_EQUAL(VJOURNAL_ERR_INVALID_ARG,
                vjournal_send_spsc(&ej, (vticks){ .raw = 1ULL }, 1u, (JnlCmdChan *)NULL, dummy_cmd));
    for (uint32_t i = 0u; i < 8u; ++i) {
        CHECK_TRUE(vspsc_channel_send(&full_chan, dummy_cmd));
    }
    CHECK_EQUAL(VJOURNAL_ERR_SINK_FULL,
                vjournal_send_spsc(&ej, (vticks){ .raw = 1ULL }, 1u, &full_chan, dummy_cmd));

    const uint8_t f4[4] = { 1u, 2u, 3u, 4u };
    CHECK_EQUAL(VJOURNAL_ERR_INVALID_ARG,
                vjournal_submit_dma((TestJournal8 *)NULL, (vticks){ .raw = 1ULL }, 2u, &full_ring, f4, 4u));
    CHECK_EQUAL(VJOURNAL_ERR_INVALID_ARG,
                vjournal_submit_dma(&ej, (vticks){ .raw = 1ULL }, 2u, (JnlDmaRing *)NULL, f4, 4u));
    CHECK_EQUAL(VJOURNAL_ERR_PAYLOAD_TOO_LARGE,
                vjournal_submit_dma(&ej, (vticks){ .raw = 1ULL }, 2u, &full_ring, f4, 33u));
    for (uint32_t i = 0u; i < 8u; ++i) {
        CHECK_TRUE(vdma_ring_submit(&full_ring, f4, 4u));
    }
    CHECK_EQUAL(VJOURNAL_ERR_SINK_FULL,
                vjournal_submit_dma(&ej, (vticks){ .raw = 1ULL }, 2u, &full_ring, f4, 4u));

    // Journal full before channel send -> must fail closed BEFORE mutating channel!
    JnlCmdChan clean_chan;
    vspsc_channel_init(&clean_chan);
    JnlDmaRing clean_ring;
    vdma_ring_init(&clean_ring);
    for (uint32_t i = 0u; i < 8u; ++i) {
        CHECK_EQUAL(VJOURNAL_OK,
                    vjournal_append_raw(&ej, (vticks){ .raw = (uint64_t)i },
                                        VJOURNAL_SRC_SPSC, 1u, f4, 4u));
    }
    CHECK_EQUAL(VJOURNAL_ERR_CAPACITY_FULL,
                vjournal_send_spsc(&ej, (vticks){ .raw = 10ULL }, 1u, &clean_chan, dummy_cmd));
    CHECK_EQUAL(VJOURNAL_ERR_CAPACITY_FULL,
                vjournal_submit_dma(&ej, (vticks){ .raw = 10ULL }, 2u, &clean_ring, f4, 4u));

    // Serialization buffer too small & null guards
    uint8_t tiny[8];
    CHECK_EQUAL(VJOURNAL_ERR_INVALID_ARG, vjournal_to_bytes((TestJournal8 *)NULL, tiny, 8u, NULL));
    CHECK_EQUAL(VJOURNAL_ERR_INVALID_ARG, vjournal_to_bytes(&ej, NULL, 8u, NULL));
    CHECK_EQUAL(VJOURNAL_ERR_BUFFER_TOO_SMALL, vjournal_to_bytes(&ej, tiny, 8u, NULL));

    // Empty journal serialization round-trip with NULL out_written
    TestJournal8 empty_j;
    vjournal_init(&empty_j, (vticks){ .raw = 0ULL });
    alignas(8) uint8_t empty_buf[64];
    CHECK_EQUAL(VJOURNAL_OK, vjournal_to_bytes(&empty_j, empty_buf, sizeof(empty_buf), NULL));

    // Host replay callback failure & invalid args
    CHECK_EQUAL(RT_JOURNAL_REPLAY_ERR_INVALID_ARG,
                rt_journal_replay_and_verify_vobj(
                    NULL, 0u, replay_book_callback, &replayed,
                    &replayed, sizeof(replayed), 1u, TAG_BOOK_STATE,
                    st3.data(), st3.size(), NULL));
    CHECK_EQUAL(RT_JOURNAL_REPLAY_ERR_INVALID_ARG,
                rt_journal_replay_and_verify_vobj(
                    jnl3.data(), jnl3.size(), NULL, &replayed,
                    &replayed, sizeof(replayed), 1u, TAG_BOOK_STATE,
                    st3.data(), st3.size(), NULL));
    CHECK_EQUAL(RT_JOURNAL_REPLAY_ERR_INVALID_ARG,
                rt_journal_replay_and_verify_vobj(
                    jnl3.data(), jnl3.size(), replay_book_callback, &replayed,
                    NULL, sizeof(replayed), 1u, TAG_BOOK_STATE,
                    st3.data(), st3.size(), NULL));
    CHECK_EQUAL(RT_JOURNAL_REPLAY_ERR_INVALID_ARG,
                rt_journal_replay_and_verify_vobj(
                    jnl3.data(), jnl3.size(), replay_book_callback, &replayed,
                    &replayed, 0u, 1u, TAG_BOOK_STATE,
                    st3.data(), st3.size(), NULL));
    CHECK_EQUAL(RT_JOURNAL_REPLAY_ERR_INVALID_ARG,
                rt_journal_replay_and_verify_vobj(
                    jnl3.data(), jnl3.size(), replay_book_callback, &replayed,
                    &replayed, sizeof(replayed), 1u, TAG_BOOK_STATE,
                    NULL, st3.size(), NULL));
    CHECK_EQUAL(RT_JOURNAL_REPLAY_ERR_CALLBACK_ABORT,
                rt_journal_replay_and_verify_vobj(
                    jnl3.data(), jnl3.size(),
                    failing_user_callback, &replayed,
                    &replayed, sizeof(replayed), 1u, TAG_BOOK_STATE,
                    st3.data(), st3.size(), &rep));
    CHECK_EQUAL(RT_JOURNAL_REPLAY_ERR_STATE_DIVERGENCE,
                rt_journal_replay_and_verify_vobj(
                    jnl3.data(), jnl3.size(),
                    replay_book_callback, &replayed,
                    &replayed, sizeof(replayed), 1u, TAG_BOOK_STATE,
                    st3.data(), st3.size() - 1u, NULL));
    uint8_t padded_st[128] = { 0 };
    memcpy(padded_st, st3.data(), st3.size());
    CHECK_EQUAL(RT_JOURNAL_REPLAY_ERR_STATE_DIVERGENCE,
                rt_journal_replay_and_verify_vobj(
                    jnl3.data(), jnl3.size(),
                    replay_book_callback, &replayed,
                    &replayed, sizeof(replayed), 1u, TAG_BOOK_STATE,
                    padded_st, st3.size() + 1u, NULL));

    // Invalid source_kind inside a wire journal with recomputed chain & tape checksums
    std::vector<uint8_t> bad_src = jnl3;
    struct veriobjc_tape_header *th = (struct veriobjc_tape_header *)bad_src.data();
    struct veriobjc_journal_record_v1 *recs =
        (struct veriobjc_journal_record_v1 *)(bad_src.data() + sizeof(*th));
    recs[0].source_kind = 99u;
    recs[0].chain_hash = veriobjc_journal_record_hash(&recs[0]);
    recs[1].prev_chain_hash = recs[0].chain_hash;
    recs[1].chain_hash = veriobjc_journal_record_hash(&recs[1]);
    recs[2].prev_chain_hash = recs[1].chain_hash;
    recs[2].chain_hash = veriobjc_journal_record_hash(&recs[2]);
    th->checksum = veriobjc_tape_checksum(th, (const uint8_t *)recs, th->payload_bytes);
    CHECK_EQUAL(VJOURNAL_ERR_INVALID_ARG,
                vjournal_validate_bytes(bad_src.data(), bad_src.size(), NULL, NULL));
    CHECK_EQUAL(RT_JOURNAL_REPLAY_ERR_SOURCE_KIND,
                rt_journal_replay_and_verify_vobj(
                    bad_src.data(), bad_src.size(),
                    replay_book_callback, &replayed,
                    &replayed, sizeof(replayed), 1u, TAG_BOOK_STATE,
                    st3.data(), st3.size(), &rep));

    // Corrupt prev_chain_hash directly (with recomputed record & outer tape checksums)
    std::vector<uint8_t> bad_prev = jnl3;
    struct veriobjc_tape_header *th_prev = (struct veriobjc_tape_header *)bad_prev.data();
    struct veriobjc_journal_record_v1 *recs_prev =
        (struct veriobjc_journal_record_v1 *)(bad_prev.data() + sizeof(*th_prev));
    recs_prev[0].prev_chain_hash = 0xDEADBEEFu;
    recs_prev[0].chain_hash = veriobjc_journal_record_hash(&recs_prev[0]);
    th_prev->checksum = veriobjc_tape_checksum(th_prev, (const uint8_t *)recs_prev, th_prev->payload_bytes);
    CHECK_EQUAL(VJOURNAL_ERR_CHAIN_HASH,
                vjournal_validate_bytes(bad_prev.data(), bad_prev.size(), NULL, NULL));
    CHECK_EQUAL(RT_JOURNAL_REPLAY_ERR_CHAIN_HASH,
                rt_journal_replay_and_verify_vobj(
                    bad_prev.data(), bad_prev.size(),
                    replay_book_callback, &replayed,
                    &replayed, sizeof(replayed), 1u, TAG_BOOK_STATE,
                    st3.data(), st3.size(), &rep));

    // Payload mismatch when header checksum matches? Also test payload byte mismatch (when header differs at byte 6 via wrong tag)
    // Note: wrong tag mismatches inside header (offset 6), while altered.net_position mismatched at header checksum (offset 20).
    // Also test a crafted expected_vobj_buf whose 24-byte header matches actual_hdr identically,
    // differing ONLY in payload byte 24, so pay_bytes[...] mismatch branch is exercised!
    std::vector<uint8_t> same_hdr_bad_pay = st3;
    same_hdr_bad_pay[sizeof(struct veriobjc_tape_header)] ^= 0xFFu;
    memset(&replayed, 0, sizeof(replayed));
    CHECK_EQUAL(RT_JOURNAL_REPLAY_ERR_STATE_DIVERGENCE,
                rt_journal_replay_and_verify_vobj(
                    jnl3.data(), jnl3.size(),
                    replay_book_callback, &replayed,
                    &replayed, sizeof(replayed), 1u, TAG_BOOK_STATE,
                    same_hdr_bad_pay.data(), same_hdr_bad_pay.size(), &rep));
    UNSIGNED_LONGS_EQUAL(sizeof(struct veriobjc_tape_header), rep.divergence_byte_offset);
}

TEST(VstdJournalGroup, CheckpointedReplayMatchesFullReplayAndRejectsTamperedGoldens) {
    // Build a 6-record journal:
    //   seq 0: SPSC order (+50, acct 10 -> +60) at tick 10
    //   seq 1: DMA frame (4B) at tick 20
    //   seq 2: CHECKPOINT mark capturing mid-run jnl_book_state VOBJ v1 at tick 25
    //   seq 3: SPSC order (-15, acct 5 -> -10) at tick 30
    //   seq 4: DMA frame (4B) at tick 40
    //   seq 5: SPSC order (+25, acct 2 -> +27) at tick 50
    JnlCmdChan chan;
    JnlDmaRing ring;
    TestJournal8 jnl;
    vspsc_channel_init(&chan);
    vdma_ring_init(&ring);
    vjournal_init(&jnl, (vticks){ .raw = 0ULL });

    struct jnl_book_state live_st = {};
    struct jnl_order_cmd c0 = { 10u, 50 };
    CHECK_EQUAL(VJOURNAL_OK, vjournal_send_spsc(&jnl, (vticks){ .raw = 10ULL }, 1u, &chan, c0));
    apply_book_event(&live_st, 10ULL, VJOURNAL_SRC_SPSC, (const uint8_t *)&c0, sizeof(c0));

    const uint8_t d1[4] = { 0xAAu, 0xBBu, 0xCCu, 0xDDu };
    CHECK_EQUAL(VJOURNAL_OK, vjournal_submit_dma(&jnl, (vticks){ .raw = 20ULL }, 2u, &ring, d1, 4u));
    apply_book_event(&live_st, 20ULL, VJOURNAL_SRC_DMA_RING, d1, 4u);

    alignas(8) uint8_t ckpt_vobj[128];
    size_t ckpt_len = 0u;
    struct veriobjc_journal_checkpoint_v1 ckpt_desc = {};
    CHECK_EQUAL(VJOURNAL_OK,
                vjournal_mark_checkpoint(
                    &jnl, (vticks){ .raw = 25ULL }, 3u,
                    &live_st, sizeof(live_st), 1u, TAG_BOOK_STATE,
                    ckpt_vobj, sizeof(ckpt_vobj), &ckpt_len, &ckpt_desc));
    CHECK_EQUAL(2u, ckpt_desc.journal_seq);
    CHECK_EQUAL(25ULL, ckpt_desc.tick_raw);

    struct jnl_order_cmd c3 = { 5u, -15 };
    CHECK_EQUAL(VJOURNAL_OK, vjournal_send_spsc(&jnl, (vticks){ .raw = 30ULL }, 1u, &chan, c3));
    apply_book_event(&live_st, 30ULL, VJOURNAL_SRC_SPSC, (const uint8_t *)&c3, sizeof(c3));

    const uint8_t d4[4] = { 0x11u, 0x22u, 0x33u, 0x44u };
    CHECK_EQUAL(VJOURNAL_OK, vjournal_submit_dma(&jnl, (vticks){ .raw = 40ULL }, 2u, &ring, d4, 4u));
    apply_book_event(&live_st, 40ULL, VJOURNAL_SRC_DMA_RING, d4, 4u);

    struct jnl_order_cmd c5 = { 2u, 25 };
    CHECK_EQUAL(VJOURNAL_OK, vjournal_send_spsc(&jnl, (vticks){ .raw = 50ULL }, 1u, &chan, c5));
    apply_book_event(&live_st, 50ULL, VJOURNAL_SRC_SPSC, (const uint8_t *)&c5, sizeof(c5));

    alignas(8) uint8_t jnl_wire[1024];
    size_t jnl_wire_len = 0u;
    CHECK_EQUAL(VJOURNAL_OK, vjournal_to_bytes(&jnl, jnl_wire, sizeof(jnl_wire), &jnl_wire_len));

    uint32_t validated_cnt = 0u;
    CHECK_EQUAL(VJOURNAL_OK, vjournal_validate_bytes(jnl_wire, jnl_wire_len, &validated_cnt, NULL));
    CHECK_EQUAL(6u, validated_cnt);

    alignas(8) uint8_t final_vobj[128];
    size_t final_vobj_len = veriobjc_to_bytes(
        &live_st, sizeof(live_st), 1u, TAG_BOOK_STATE, final_vobj, sizeof(final_vobj));
    CHECK_TRUE(final_vobj_len > 0u);

    // 1. Full-history replay skips the checkpoint marker and matches final_vobj bit-exact
    struct jnl_book_state full_replayed = {};
    struct rt_journal_replay_report rep_full = {};
    CHECK_EQUAL(RT_JOURNAL_REPLAY_OK,
                rt_journal_replay_and_verify_vobj(
                    jnl_wire, jnl_wire_len,
                    replay_book_callback, &full_replayed,
                    &full_replayed, sizeof(full_replayed), 1u, TAG_BOOK_STATE,
                    final_vobj, final_vobj_len, &rep_full));
    CHECK_EQUAL(5u, rep_full.records_replayed);

    // 2. Replay-from-checkpoint (seq 2) replays ONLY records 3..5 (3 events) and matches bit-exact!
    struct jnl_book_state ckpt_replayed = {};
    struct rt_journal_replay_report rep_ckpt = {};
    CHECK_EQUAL(RT_JOURNAL_REPLAY_OK,
                rt_journal_replay_from_checkpoint_vobj(
                    jnl_wire, jnl_wire_len,
                    2u,
                    ckpt_vobj, ckpt_len,
                    replay_book_callback, &ckpt_replayed,
                    &ckpt_replayed, sizeof(ckpt_replayed), 1u, TAG_BOOK_STATE,
                    final_vobj, final_vobj_len, &rep_ckpt));
    CHECK_EQUAL(3u, rep_ckpt.records_replayed);
    CHECK_EQUAL(0, memcmp(&full_replayed, &ckpt_replayed, sizeof(full_replayed)));

    // 3. Verify committed golden corpus under fixtures/journal_v1/checkpoint/{accept,reject}
    std::vector<uint8_t> g_jnl = load_journal_fixture("fixtures/journal_v1/checkpoint/accept/ckpt_6event_journal.bin");
    std::vector<uint8_t> g_ckpt = load_journal_fixture("fixtures/journal_v1/checkpoint/accept/ckpt_at_seq2_state.bin");
    std::vector<uint8_t> g_fin = load_journal_fixture("fixtures/journal_v1/checkpoint/accept/ckpt_final_state.bin");
    CHECK_EQUAL(jnl_wire_len, g_jnl.size());
    CHECK_EQUAL(0, memcmp(jnl_wire, g_jnl.data(), jnl_wire_len));
    CHECK_EQUAL(ckpt_len, g_ckpt.size());
    CHECK_EQUAL(0, memcmp(ckpt_vobj, g_ckpt.data(), ckpt_len));
    CHECK_EQUAL(final_vobj_len, g_fin.size());
    CHECK_EQUAL(0, memcmp(final_vobj, g_fin.data(), final_vobj_len));

    std::vector<uint8_t> r_bad_ckpt = load_journal_fixture("fixtures/journal_v1/checkpoint/reject/mismatched_ckpt_checksum.bin");
    CHECK_EQUAL(RT_JOURNAL_REPLAY_ERR_CHECKPOINT_MISMATCH,
                rt_journal_replay_from_checkpoint_vobj(
                    g_jnl.data(), g_jnl.size(), 2u,
                    r_bad_ckpt.data(), r_bad_ckpt.size(),
                    replay_book_callback, &ckpt_replayed,
                    &ckpt_replayed, sizeof(ckpt_replayed), 1u, TAG_BOOK_STATE,
                    g_fin.data(), g_fin.size(), &rep_ckpt));

    std::vector<uint8_t> r_bad_chain = load_journal_fixture("fixtures/journal_v1/checkpoint/reject/tampered_post_ckpt_chain.bin");
    CHECK_EQUAL(RT_JOURNAL_REPLAY_ERR_CHAIN_HASH,
                rt_journal_replay_from_checkpoint_vobj(
                    r_bad_chain.data(), r_bad_chain.size(), 2u,
                    g_ckpt.data(), g_ckpt.size(),
                    replay_book_callback, &ckpt_replayed,
                    &ckpt_replayed, sizeof(ckpt_replayed), 1u, TAG_BOOK_STATE,
                    g_fin.data(), g_fin.size(), &rep_ckpt));

    std::vector<uint8_t> r_bad_fin = load_journal_fixture("fixtures/journal_v1/checkpoint/reject/post_ckpt_divergent_state.bin");
    CHECK_EQUAL(RT_JOURNAL_REPLAY_ERR_STATE_DIVERGENCE,
                rt_journal_replay_from_checkpoint_vobj(
                    g_jnl.data(), g_jnl.size(), 2u,
                    g_ckpt.data(), g_ckpt.size(),
                    replay_book_callback, &ckpt_replayed,
                    &ckpt_replayed, sizeof(ckpt_replayed), 1u, TAG_BOOK_STATE,
                    r_bad_fin.data(), r_bad_fin.size(), &rep_ckpt));

    // 4. Exhaustive edge/guard coverage for vjournal_mark_checkpoint & rt_journal_replay_from_checkpoint_vobj
    CHECK_EQUAL(VJOURNAL_ERR_INVALID_ARG,
                vjournal_mark_checkpoint(
                    (TestJournal8 *)NULL, (vticks){ .raw = 60ULL }, 3u,
                    &live_st, sizeof(live_st), 1u, TAG_BOOK_STATE, ckpt_vobj, sizeof(ckpt_vobj), NULL, NULL));
    CHECK_EQUAL(VJOURNAL_ERR_INVALID_ARG,
                vjournal_mark_checkpoint(
                    &jnl, (vticks){ .raw = 60ULL }, 3u,
                    NULL, sizeof(live_st), 1u, TAG_BOOK_STATE, ckpt_vobj, sizeof(ckpt_vobj), NULL, NULL));
    CHECK_EQUAL(VJOURNAL_ERR_INVALID_ARG,
                vjournal_mark_checkpoint(
                    &jnl, (vticks){ .raw = 60ULL }, 3u,
                    &live_st, 0u, 1u, TAG_BOOK_STATE, ckpt_vobj, sizeof(ckpt_vobj), NULL, NULL));
    CHECK_EQUAL(VJOURNAL_ERR_INVALID_ARG,
                vjournal_mark_checkpoint(
                    &jnl, (vticks){ .raw = 60ULL }, 3u,
                    &live_st, sizeof(live_st), 0u, TAG_BOOK_STATE, ckpt_vobj, sizeof(ckpt_vobj), NULL, NULL));
    CHECK_EQUAL(VJOURNAL_ERR_INVALID_ARG,
                vjournal_mark_checkpoint(
                    &jnl, (vticks){ .raw = 60ULL }, 3u,
                    &live_st, sizeof(live_st), 1u, TAG_BOOK_STATE, NULL, sizeof(ckpt_vobj), NULL, NULL));
    CHECK_EQUAL(VJOURNAL_ERR_CLOCK_REGRESSION,
                vjournal_mark_checkpoint(
                    &jnl, (vticks){ .raw = 1ULL }, 3u,
                    &live_st, sizeof(live_st), 1u, TAG_BOOK_STATE, ckpt_vobj, sizeof(ckpt_vobj), NULL, NULL));
    uint8_t tiny_ckpt[8];
    CHECK_EQUAL(VJOURNAL_ERR_BUFFER_TOO_SMALL,
                vjournal_mark_checkpoint(
                    &jnl, (vticks){ .raw = 60ULL }, 3u,
                    &live_st, sizeof(live_st), 1u, TAG_BOOK_STATE, tiny_ckpt, sizeof(tiny_ckpt), NULL, NULL));
    // Fill remaining 2 slots (count 6 -> 8), then 9th checkpoint fails CAPACITY_FULL
    CHECK_EQUAL(VJOURNAL_OK,
                vjournal_mark_checkpoint(
                    &jnl, (vticks){ .raw = 60ULL }, 3u,
                    &live_st, sizeof(live_st), 1u, TAG_BOOK_STATE, ckpt_vobj, sizeof(ckpt_vobj), NULL, NULL));
    CHECK_EQUAL(VJOURNAL_OK,
                vjournal_mark_checkpoint(
                    &jnl, (vticks){ .raw = 61ULL }, 3u,
                    &live_st, sizeof(live_st), 1u, TAG_BOOK_STATE, ckpt_vobj, sizeof(ckpt_vobj), NULL, NULL));
    CHECK_EQUAL(VJOURNAL_ERR_CAPACITY_FULL,
                vjournal_mark_checkpoint(
                    &jnl, (vticks){ .raw = 62ULL }, 3u,
                    &live_st, sizeof(live_st), 1u, TAG_BOOK_STATE, ckpt_vobj, sizeof(ckpt_vobj), NULL, NULL));

    // Invalid arg / bad tape / out-of-range / non-checkpoint record / malformed ckpt payload_len / callback abort
    CHECK_EQUAL(RT_JOURNAL_REPLAY_ERR_INVALID_ARG,
                rt_journal_replay_from_checkpoint_vobj(
                    NULL, 0u, 2u, g_ckpt.data(), g_ckpt.size(),
                    replay_book_callback, &ckpt_replayed, &ckpt_replayed, sizeof(ckpt_replayed), 1u, TAG_BOOK_STATE,
                    g_fin.data(), g_fin.size(), NULL));
    CHECK_EQUAL(RT_JOURNAL_REPLAY_ERR_INVALID_ARG,
                rt_journal_replay_from_checkpoint_vobj(
                    g_jnl.data(), g_jnl.size(), 2u, NULL, 0u,
                    replay_book_callback, &ckpt_replayed, &ckpt_replayed, sizeof(ckpt_replayed), 1u, TAG_BOOK_STATE,
                    g_fin.data(), g_fin.size(), NULL));
    CHECK_EQUAL(RT_JOURNAL_REPLAY_ERR_INVALID_ARG,
                rt_journal_replay_from_checkpoint_vobj(
                    g_jnl.data(), g_jnl.size(), 2u, g_ckpt.data(), g_ckpt.size(),
                    NULL, &ckpt_replayed, &ckpt_replayed, sizeof(ckpt_replayed), 1u, TAG_BOOK_STATE,
                    g_fin.data(), g_fin.size(), NULL));
    CHECK_EQUAL(RT_JOURNAL_REPLAY_ERR_INVALID_ARG,
                rt_journal_replay_from_checkpoint_vobj(
                    g_jnl.data(), g_jnl.size(), 2u, g_ckpt.data(), g_ckpt.size(),
                    replay_book_callback, &ckpt_replayed, NULL, sizeof(ckpt_replayed), 1u, TAG_BOOK_STATE,
                    g_fin.data(), g_fin.size(), NULL));
    CHECK_EQUAL(RT_JOURNAL_REPLAY_ERR_INVALID_ARG,
                rt_journal_replay_from_checkpoint_vobj(
                    g_jnl.data(), g_jnl.size(), 2u, g_ckpt.data(), g_ckpt.size(),
                    replay_book_callback, &ckpt_replayed, &ckpt_replayed, 0u, 1u, TAG_BOOK_STATE,
                    g_fin.data(), g_fin.size(), NULL));
    CHECK_EQUAL(RT_JOURNAL_REPLAY_ERR_INVALID_ARG,
                rt_journal_replay_from_checkpoint_vobj(
                    g_jnl.data(), g_jnl.size(), 2u, g_ckpt.data(), g_ckpt.size(),
                    replay_book_callback, &ckpt_replayed, &ckpt_replayed, sizeof(ckpt_replayed), 1u, TAG_BOOK_STATE,
                    NULL, 0u, NULL));

    uint8_t bogus_jnl[8] = { 0 };
    CHECK_EQUAL(RT_JOURNAL_REPLAY_ERR_TAPE_FRAME,
                rt_journal_replay_from_checkpoint_vobj(
                    bogus_jnl, sizeof(bogus_jnl), 0u, g_ckpt.data(), g_ckpt.size(),
                    replay_book_callback, &ckpt_replayed, &ckpt_replayed, sizeof(ckpt_replayed), 1u, TAG_BOOK_STATE,
                    g_fin.data(), g_fin.size(), NULL));

    CHECK_EQUAL(RT_JOURNAL_REPLAY_ERR_CHECKPOINT_RANGE,
                rt_journal_replay_from_checkpoint_vobj(
                    g_jnl.data(), g_jnl.size(), 99u, g_ckpt.data(), g_ckpt.size(),
                    replay_book_callback, &ckpt_replayed, &ckpt_replayed, sizeof(ckpt_replayed), 1u, TAG_BOOK_STATE,
                    g_fin.data(), g_fin.size(), NULL));

    // Bad ckpt VOBJ buffer & mismatched elem_count
    CHECK_EQUAL(RT_JOURNAL_REPLAY_ERR_CHECKPOINT_MISMATCH,
                rt_journal_replay_from_checkpoint_vobj(
                    g_jnl.data(), g_jnl.size(), 2u, bogus_jnl, sizeof(bogus_jnl),
                    replay_book_callback, &ckpt_replayed, &ckpt_replayed, sizeof(ckpt_replayed), 1u, TAG_BOOK_STATE,
                    g_fin.data(), g_fin.size(), NULL));
    CHECK_EQUAL(RT_JOURNAL_REPLAY_ERR_CHECKPOINT_MISMATCH,
                rt_journal_replay_from_checkpoint_vobj(
                    g_jnl.data(), g_jnl.size(), 2u, g_ckpt.data(), g_ckpt.size(),
                    replay_book_callback, &ckpt_replayed, &ckpt_replayed, sizeof(ckpt_replayed), 2u, TAG_BOOK_STATE,
                    g_fin.data(), g_fin.size(), NULL));

    // Pointing checkpoint_seq at a non-checkpoint SPSC record (seq 0)
    CHECK_EQUAL(RT_JOURNAL_REPLAY_ERR_CHECKPOINT_MISMATCH,
                rt_journal_replay_from_checkpoint_vobj(
                    g_jnl.data(), g_jnl.size(), 0u, g_ckpt.data(), g_ckpt.size(),
                    replay_book_callback, &ckpt_replayed, &ckpt_replayed, sizeof(ckpt_replayed), 1u, TAG_BOOK_STATE,
                    g_fin.data(), g_fin.size(), NULL));

    // Corrupted checkpoint record chain_hash / seq at seq 2 (outer VOBJ checksum recomputed)
    auto tamper_ckpt_jnl = [&](auto mutator) -> std::vector<uint8_t> {
        std::vector<uint8_t> copy = g_jnl;
        auto *hdr = reinterpret_cast<struct veriobjc_tape_header *>(copy.data());
        auto *rs = reinterpret_cast<struct veriobjc_journal_record_v1 *>(copy.data() + sizeof(*hdr));
        mutator(rs);
        hdr->checksum = veriobjc_tape_checksum(hdr, reinterpret_cast<const uint8_t *>(rs), hdr->payload_bytes);
        return copy;
    };

    auto bad_ckpt_hash = tamper_ckpt_jnl([](struct veriobjc_journal_record_v1 *rs) {
        rs[2].chain_hash ^= 0x1u;
    });
    CHECK_EQUAL(RT_JOURNAL_REPLAY_ERR_CHAIN_HASH,
                rt_journal_replay_from_checkpoint_vobj(
                    bad_ckpt_hash.data(), bad_ckpt_hash.size(), 2u, g_ckpt.data(), g_ckpt.size(),
                    replay_book_callback, &ckpt_replayed, &ckpt_replayed, sizeof(ckpt_replayed), 1u, TAG_BOOK_STATE,
                    g_fin.data(), g_fin.size(), NULL));

    auto bad_ckpt_seq = tamper_ckpt_jnl([](struct veriobjc_journal_record_v1 *rs) {
        rs[2].seq = 99ULL;
        rs[2].chain_hash = veriobjc_journal_record_hash(&rs[2]);
    });
    CHECK_EQUAL(RT_JOURNAL_REPLAY_ERR_CHAIN_HASH,
                rt_journal_replay_from_checkpoint_vobj(
                    bad_ckpt_seq.data(), bad_ckpt_seq.size(), 2u, g_ckpt.data(), g_ckpt.size(),
                    replay_book_callback, &ckpt_replayed, &ckpt_replayed, sizeof(ckpt_replayed), 1u, TAG_BOOK_STATE,
                    g_fin.data(), g_fin.size(), NULL));

    auto bad_ckpt_plen = tamper_ckpt_jnl([](struct veriobjc_journal_record_v1 *rs) {
        rs[2].payload_len = 8u;
        rs[2].chain_hash = veriobjc_journal_record_hash(&rs[2]);
        for (uint32_t k = 3u; k < 6u; ++k) {
            rs[k].prev_chain_hash = rs[k - 1u].chain_hash;
            rs[k].chain_hash = veriobjc_journal_record_hash(&rs[k]);
        }
    });
    CHECK_EQUAL(RT_JOURNAL_REPLAY_ERR_CHECKPOINT_MISMATCH,
                rt_journal_replay_and_verify_vobj(
                    bad_ckpt_plen.data(), bad_ckpt_plen.size(),
                    replay_book_callback, &ckpt_replayed, &ckpt_replayed, sizeof(ckpt_replayed), 1u, TAG_BOOK_STATE,
                    g_fin.data(), g_fin.size(), NULL));
    CHECK_EQUAL(RT_JOURNAL_REPLAY_ERR_CHECKPOINT_MISMATCH,
                rt_journal_replay_from_checkpoint_vobj(
                    bad_ckpt_plen.data(), bad_ckpt_plen.size(), 2u, g_ckpt.data(), g_ckpt.size(),
                    replay_book_callback, &ckpt_replayed, &ckpt_replayed, sizeof(ckpt_replayed), 1u, TAG_BOOK_STATE,
                    g_fin.data(), g_fin.size(), NULL));

    // Exercise each remaining ckpt_meta mismatch arm (journal_seq, tick_raw, chain_hash_at_mark, state_type_tag, state_payload_bytes)
    for (int field_id = 0; field_id < 5; ++field_id) {
        auto bad_meta = tamper_ckpt_jnl([field_id](struct veriobjc_journal_record_v1 *rs) {
            struct veriobjc_journal_checkpoint_v1 m;
            memcpy(&m, rs[2].payload, sizeof(m));
            if (field_id == 0) m.journal_seq = 77ULL;
            if (field_id == 1) m.tick_raw = 777ULL;
            if (field_id == 2) m.chain_hash_at_mark ^= 1u;
            if (field_id == 3) m.state_type_tag ^= 1u;
            if (field_id == 4) m.state_payload_bytes += 8u;
            memcpy(rs[2].payload, &m, sizeof(m));
            rs[2].chain_hash = veriobjc_journal_record_hash(&rs[2]);
        });
        CHECK_EQUAL(RT_JOURNAL_REPLAY_ERR_CHECKPOINT_MISMATCH,
                    rt_journal_replay_from_checkpoint_vobj(
                        bad_meta.data(), bad_meta.size(), 2u, g_ckpt.data(), g_ckpt.size(),
                        replay_book_callback, &ckpt_replayed, &ckpt_replayed, sizeof(ckpt_replayed), 1u, TAG_BOOK_STATE,
                        g_fin.data(), g_fin.size(), NULL));
    }

    // Callback abort during post-checkpoint replay
    CHECK_EQUAL(RT_JOURNAL_REPLAY_ERR_CALLBACK_ABORT,
                rt_journal_replay_from_checkpoint_vobj(
                    g_jnl.data(), g_jnl.size(), 2u, g_ckpt.data(), g_ckpt.size(),
                    failing_user_callback, &ckpt_replayed, &ckpt_replayed, sizeof(ckpt_replayed), 1u, TAG_BOOK_STATE,
                    g_fin.data(), g_fin.size(), NULL));
}
