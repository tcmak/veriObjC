#ifndef VERIOBJC_HOST_JOURNAL_REPLAY_H
#define VERIOBJC_HOST_JOURNAL_REPLAY_H

#include "veriobjc_runtime.h"
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

// ---------------------------------------------------------------------------
// <host/journal_replay.h> — Host Journal Replay & Bit-Exact VOBJ v1 Verifier
// Layer: host (depends on: rt + hosted <stdio.h>; zero vstd, sys0, or hw imports)
//
// Validates a VOBJ v1 journal snapshot (`VERIOBJC_JOURNAL_V1_TAG`), checks the
// per-record FNV-1a-32 checksum chain + sequence/tick invariants, replays each
// event deterministically through `step_fn`, and bit-compares the resulting
// VOBJ v1 state frame byte-for-byte against `expected_vobj_buf`. Any mismatch
// fails closed with a named Goose-style divergence diagnostic.
// ---------------------------------------------------------------------------

enum rt_journal_replay_status {
    RT_JOURNAL_REPLAY_OK                   = 0,
    RT_JOURNAL_REPLAY_ERR_INVALID_ARG      = 1,
    RT_JOURNAL_REPLAY_ERR_TAPE_FRAME       = 2,
    RT_JOURNAL_REPLAY_ERR_CHAIN_HASH       = 3,
    RT_JOURNAL_REPLAY_ERR_SEQ_GAP          = 4,
    RT_JOURNAL_REPLAY_ERR_CLOCK_REGRESSION = 5,
    RT_JOURNAL_REPLAY_ERR_PAYLOAD_LEN      = 6,
    RT_JOURNAL_REPLAY_ERR_SOURCE_KIND      = 7,
    RT_JOURNAL_REPLAY_ERR_CALLBACK_ABORT   = 8,
    RT_JOURNAL_REPLAY_ERR_STATE_DIVERGENCE = 9
};

typedef bool (*rt_journal_replay_step_fn)(
    const struct veriobjc_journal_record_v1 *rec,
    void *ctx);

struct rt_journal_replay_report {
    enum rt_journal_replay_status status;
    uint32_t records_replayed;
    uint32_t final_chain_hash;
    size_t   divergence_byte_offset;
    char     diagnostic[256];
};

static inline enum rt_journal_replay_status rt_journal_replay_and_verify_vobj(
    const void *journal_buf,
    size_t journal_len,
    rt_journal_replay_step_fn step_fn,
    void *step_ctx,
    const void *actual_state_payload,
    uint32_t actual_elem_size,
    uint32_t actual_elem_count,
    uint16_t state_type_tag,
    const void *expected_vobj_buf,
    size_t expected_vobj_len,
    struct rt_journal_replay_report *out_report)
{
    struct rt_journal_replay_report local_rep;
    struct rt_journal_replay_report *rep = out_report ? out_report : &local_rep;
    rep->status = RT_JOURNAL_REPLAY_ERR_INVALID_ARG;
    rep->records_replayed = 0u;
    rep->final_chain_hash = VERIOBJC_JOURNAL_GENESIS_HASH;
    rep->divergence_byte_offset = 0u;
    rep->diagnostic[0] = '\0';

    if (!journal_buf || !step_fn || !actual_state_payload ||
        actual_elem_size == 0u || !expected_vobj_buf) {
        (void)snprintf(rep->diagnostic, sizeof(rep->diagnostic),
                       "VeriObjC Journal Replay Error: invalid NULL or zero-size argument");
        return RT_JOURNAL_REPLAY_ERR_INVALID_ARG;
    }

    uint32_t rec_count = 0u;
    const struct veriobjc_journal_record_v1 *recs =
        (const struct veriobjc_journal_record_v1 *)veriobjc_from_bytes(
            journal_buf, journal_len,
            VERIOBJC_JOURNAL_V1_TAG,
            (uint32_t)sizeof(struct veriobjc_journal_record_v1),
            &rec_count);
    if (!recs) {
        rep->status = RT_JOURNAL_REPLAY_ERR_TAPE_FRAME;
        (void)snprintf(rep->diagnostic, sizeof(rep->diagnostic),
                       "VeriObjC Journal Replay Error: invalid VOBJ v1 journal header or outer checksum");
        return rep->status;
    }

    uint32_t expected_prev = VERIOBJC_JOURNAL_GENESIS_HASH;
    uint64_t prev_tick = 0ULL;
    for (uint32_t i = 0u; i < rec_count; ++i) {
        const struct veriobjc_journal_record_v1 *r = &recs[i];
        if (r->prev_chain_hash != expected_prev ||
            r->chain_hash != veriobjc_journal_record_hash(r)) {
            rep->status = RT_JOURNAL_REPLAY_ERR_CHAIN_HASH;
            (void)snprintf(rep->diagnostic, sizeof(rep->diagnostic),
                           "VeriObjC Journal Replay Error: broken FNV-1a chain hash at record %u", i);
            return rep->status;
        }
        if (r->seq != (uint64_t)i) {
            rep->status = RT_JOURNAL_REPLAY_ERR_SEQ_GAP;
            (void)snprintf(rep->diagnostic, sizeof(rep->diagnostic),
                           "VeriObjC Journal Replay Error: sequence gap at index %u (seq=%llu)",
                           i, (unsigned long long)r->seq);
            return rep->status;
        }
        if (i > 0u && r->tick_raw < prev_tick) {
            rep->status = RT_JOURNAL_REPLAY_ERR_CLOCK_REGRESSION;
            (void)snprintf(rep->diagnostic, sizeof(rep->diagnostic),
                           "VeriObjC Journal Replay Error: clock regression at record %u (%llu < %llu)",
                           i, (unsigned long long)r->tick_raw, (unsigned long long)prev_tick);
            return rep->status;
        }
        if (r->payload_len > VERIOBJC_JOURNAL_PAYLOAD_CAP) {
            rep->status = RT_JOURNAL_REPLAY_ERR_PAYLOAD_LEN;
            (void)snprintf(rep->diagnostic, sizeof(rep->diagnostic),
                           "VeriObjC Journal Replay Error: payload_len %u exceeds cap %u at record %u",
                           r->payload_len, VERIOBJC_JOURNAL_PAYLOAD_CAP, i);
            return rep->status;
        }
        if (r->source_kind != 1u && r->source_kind != 2u) {
            rep->status = RT_JOURNAL_REPLAY_ERR_SOURCE_KIND;
            (void)snprintf(rep->diagnostic, sizeof(rep->diagnostic),
                           "VeriObjC Journal Replay Error: unknown source_kind %u at record %u",
                           (unsigned)r->source_kind, i);
            return rep->status;
        }
        if (!step_fn(r, step_ctx)) {
            rep->status = RT_JOURNAL_REPLAY_ERR_CALLBACK_ABORT;
            (void)snprintf(rep->diagnostic, sizeof(rep->diagnostic),
                           "VeriObjC Journal Replay Error: step callback aborted at record %u", i);
            return rep->status;
        }
        expected_prev = r->chain_hash;
        prev_tick = r->tick_raw;
        rep->records_replayed = i + 1u;
        rep->final_chain_hash = expected_prev;
    }

    uint64_t payload_bytes = (uint64_t)actual_elem_size * (uint64_t)actual_elem_count;
    size_t actual_total = sizeof(struct veriobjc_tape_header) + (size_t)payload_bytes;
    if (actual_total != expected_vobj_len) {
        rep->status = RT_JOURNAL_REPLAY_ERR_STATE_DIVERGENCE;
        rep->divergence_byte_offset =
            (actual_total < expected_vobj_len) ? actual_total : expected_vobj_len;
        (void)snprintf(
            rep->diagnostic, sizeof(rep->diagnostic),
            "VeriObjC Journal Replay Divergence: VOBJ v1 state length mismatch (expected=%zu, actual=%zu, records=%u, chain_hash=0x%08x)",
            expected_vobj_len, actual_total, rep->records_replayed, rep->final_chain_hash);
        return rep->status;
    }

    struct veriobjc_tape_header actual_hdr = {
        .magic         = VERIOBJC_TAPE_MAGIC,
        .version       = VERIOBJC_TAPE_VERSION,
        .type_tag      = state_type_tag,
        .elem_size     = actual_elem_size,
        .elem_count    = actual_elem_count,
        .payload_bytes = (uint32_t)payload_bytes,
        .checksum      = 0u
    };
    actual_hdr.checksum = veriobjc_tape_checksum(
        &actual_hdr, (const uint8_t *)actual_state_payload, (size_t)payload_bytes);

    const uint8_t *exp_bytes = (const uint8_t *)expected_vobj_buf;
    const uint8_t *hdr_bytes = (const uint8_t *)&actual_hdr;
    const uint8_t *pay_bytes = (const uint8_t *)actual_state_payload;

    for (size_t i = 0u; i < actual_total; ++i) {
        uint8_t act_b = (i < sizeof(actual_hdr))
                            ? hdr_bytes[i]
                            : pay_bytes[i - sizeof(actual_hdr)];
        if (act_b != exp_bytes[i]) {
            rep->status = RT_JOURNAL_REPLAY_ERR_STATE_DIVERGENCE;
            rep->divergence_byte_offset = i;
            (void)snprintf(
                rep->diagnostic, sizeof(rep->diagnostic),
                "VeriObjC Journal Replay Divergence: VOBJ v1 state mismatch at byte %zu (expected=0x%02x, actual=0x%02x, records=%u, chain_hash=0x%08x)",
                i, (unsigned)exp_bytes[i], (unsigned)act_b,
                rep->records_replayed, rep->final_chain_hash);
            return rep->status;
        }
    }

    rep->status = RT_JOURNAL_REPLAY_OK;
    (void)snprintf(rep->diagnostic, sizeof(rep->diagnostic),
                   "VeriObjC Journal Replay Verified: bit-exact VOBJ v1 match (%u records, chain_hash=0x%08x)",
                   rep->records_replayed, rep->final_chain_hash);
    return RT_JOURNAL_REPLAY_OK;
}

#ifdef __cplusplus
}
#endif

#endif // VERIOBJC_HOST_JOURNAL_REPLAY_H
