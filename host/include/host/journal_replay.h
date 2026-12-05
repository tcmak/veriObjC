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
// Supports both:
//   1. Full-history replay (`rt_journal_replay_and_verify_vobj`, Task 7a.5)
//   2. O(events since mark) checkpointed replay (`rt_journal_replay_from_checkpoint_vobj`,
//      Task 7e.3), verifying the checkpoint VOBJ v1 image checksum and binding
//      against the journal's `VERIOBJC_JOURNAL_SRC_CHECKPOINT` record before
//      replaying only post-checkpoint records.
// ---------------------------------------------------------------------------

enum rt_journal_replay_status {
    RT_JOURNAL_REPLAY_OK                      = 0,
    RT_JOURNAL_REPLAY_ERR_INVALID_ARG         = 1,
    RT_JOURNAL_REPLAY_ERR_TAPE_FRAME          = 2,
    RT_JOURNAL_REPLAY_ERR_CHAIN_HASH          = 3,
    RT_JOURNAL_REPLAY_ERR_SEQ_GAP             = 4,
    RT_JOURNAL_REPLAY_ERR_CLOCK_REGRESSION    = 5,
    RT_JOURNAL_REPLAY_ERR_PAYLOAD_LEN         = 6,
    RT_JOURNAL_REPLAY_ERR_SOURCE_KIND         = 7,
    RT_JOURNAL_REPLAY_ERR_CALLBACK_ABORT      = 8,
    RT_JOURNAL_REPLAY_ERR_STATE_DIVERGENCE    = 9,
    RT_JOURNAL_REPLAY_ERR_CHECKPOINT_RANGE    = 10,
    RT_JOURNAL_REPLAY_ERR_CHECKPOINT_MISMATCH = 11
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

static inline enum rt_journal_replay_status rt_journal_validate_and_step_record_(
    const struct veriobjc_journal_record_v1 *r,
    uint32_t idx,
    bool check_tick_regression,
    uint64_t prev_tick,
    uint32_t expected_prev_hash,
    rt_journal_replay_step_fn step_fn,
    void *step_ctx,
    struct rt_journal_replay_report *rep)
{
    if (r->prev_chain_hash != expected_prev_hash ||
        r->chain_hash != veriobjc_journal_record_hash(r)) {
        rep->status = RT_JOURNAL_REPLAY_ERR_CHAIN_HASH;
        (void)snprintf(rep->diagnostic, sizeof(rep->diagnostic),
                       "VeriObjC Journal Replay Error: broken FNV-1a chain hash at record %u", idx);
        return rep->status;
    }
    if (r->seq != (uint64_t)idx) {
        rep->status = RT_JOURNAL_REPLAY_ERR_SEQ_GAP;
        (void)snprintf(rep->diagnostic, sizeof(rep->diagnostic),
                       "VeriObjC Journal Replay Error: sequence gap at index %u (seq=%llu)",
                       idx, (unsigned long long)r->seq);
        return rep->status;
    }
    if (check_tick_regression && r->tick_raw < prev_tick) {
        rep->status = RT_JOURNAL_REPLAY_ERR_CLOCK_REGRESSION;
        (void)snprintf(rep->diagnostic, sizeof(rep->diagnostic),
                       "VeriObjC Journal Replay Error: clock regression at record %u (%llu < %llu)",
                       idx, (unsigned long long)r->tick_raw, (unsigned long long)prev_tick);
        return rep->status;
    }
    if (r->payload_len > VERIOBJC_JOURNAL_PAYLOAD_CAP) {
        rep->status = RT_JOURNAL_REPLAY_ERR_PAYLOAD_LEN;
        (void)snprintf(rep->diagnostic, sizeof(rep->diagnostic),
                       "VeriObjC Journal Replay Error: payload_len %u exceeds cap %u at record %u",
                       r->payload_len, VERIOBJC_JOURNAL_PAYLOAD_CAP, idx);
        return rep->status;
    }
    if (r->source_kind == VERIOBJC_JOURNAL_SRC_CHECKPOINT) {
        if (r->payload_len != sizeof(struct veriobjc_journal_checkpoint_v1)) {
            rep->status = RT_JOURNAL_REPLAY_ERR_CHECKPOINT_MISMATCH;
            (void)snprintf(rep->diagnostic, sizeof(rep->diagnostic),
                           "VeriObjC Journal Replay Error: malformed checkpoint record payload_len %u at record %u",
                           r->payload_len, idx);
            return rep->status;
        }
        rep->final_chain_hash = r->chain_hash;
        return RT_JOURNAL_REPLAY_OK;
    }
    if (r->source_kind != 1u && r->source_kind != 2u) {
        rep->status = RT_JOURNAL_REPLAY_ERR_SOURCE_KIND;
        (void)snprintf(rep->diagnostic, sizeof(rep->diagnostic),
                       "VeriObjC Journal Replay Error: unknown source_kind %u at record %u",
                       (unsigned)r->source_kind, idx);
        return rep->status;
    }
    if (!step_fn(r, step_ctx)) {
        rep->status = RT_JOURNAL_REPLAY_ERR_CALLBACK_ABORT;
        (void)snprintf(rep->diagnostic, sizeof(rep->diagnostic),
                       "VeriObjC Journal Replay Error: step callback aborted at record %u", idx);
        return rep->status;
    }
    rep->records_replayed++;
    rep->final_chain_hash = r->chain_hash;
    return RT_JOURNAL_REPLAY_OK;
}

static inline enum rt_journal_replay_status rt_journal_verify_final_vobj_bytes_(
    const void *actual_state_payload,
    uint32_t actual_elem_size,
    uint32_t actual_elem_count,
    uint16_t state_type_tag,
    const void *expected_vobj_buf,
    size_t expected_vobj_len,
    struct rt_journal_replay_report *rep)
{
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
        enum rt_journal_replay_status rc = rt_journal_validate_and_step_record_(
            &recs[i], i, i > 0u, prev_tick, expected_prev, step_fn, step_ctx, rep);
        if (rc != RT_JOURNAL_REPLAY_OK) {
            return rc;
        }
        expected_prev = recs[i].chain_hash;
        prev_tick = recs[i].tick_raw;
    }

    return rt_journal_verify_final_vobj_bytes_(
        actual_state_payload, actual_elem_size, actual_elem_count,
        state_type_tag, expected_vobj_buf, expected_vobj_len, rep);
}

// Task 7e.3: O(events since mark) replay from a validated VOBJ v1 checkpoint snapshot.
// Quarantined @cold @io so steady @nolatency hot loops never invoke host replay.
__attribute__((annotate("objc_cold"), annotate("objc_effect_io")))
static inline enum rt_journal_replay_status rt_journal_replay_from_checkpoint_vobj(
    const void *journal_buf,
    size_t journal_len,
    uint32_t checkpoint_seq,
    const void *checkpoint_vobj_buf,
    size_t checkpoint_vobj_len,
    rt_journal_replay_step_fn step_fn,
    void *step_ctx,
    void *working_state_payload,
    uint32_t state_elem_size,
    uint32_t state_elem_count,
    uint16_t state_type_tag,
    const void *expected_final_vobj_buf,
    size_t expected_final_vobj_len,
    struct rt_journal_replay_report *out_report)
{
    struct rt_journal_replay_report local_rep;
    struct rt_journal_replay_report *rep = out_report ? out_report : &local_rep;
    rep->status = RT_JOURNAL_REPLAY_ERR_INVALID_ARG;
    rep->records_replayed = 0u;
    rep->final_chain_hash = VERIOBJC_JOURNAL_GENESIS_HASH;
    rep->divergence_byte_offset = 0u;
    rep->diagnostic[0] = '\0';

    if (!journal_buf || !checkpoint_vobj_buf || !step_fn ||
        !working_state_payload || state_elem_size == 0u || !expected_final_vobj_buf) {
        (void)snprintf(rep->diagnostic, sizeof(rep->diagnostic),
                       "VeriObjC Checkpoint Replay Error: invalid NULL or zero-size argument");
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
                       "VeriObjC Checkpoint Replay Error: invalid VOBJ v1 journal frame");
        return rep->status;
    }

    if (checkpoint_seq >= rec_count) {
        rep->status = RT_JOURNAL_REPLAY_ERR_CHECKPOINT_RANGE;
        (void)snprintf(rep->diagnostic, sizeof(rep->diagnostic),
                       "VeriObjC Checkpoint Replay Error: checkpoint_seq %u out of range (rec_count=%u)",
                       checkpoint_seq, rec_count);
        return rep->status;
    }

    uint32_t ckpt_elem_count = 0u;
    const void *ckpt_payload = veriobjc_from_bytes(
        checkpoint_vobj_buf, checkpoint_vobj_len,
        state_type_tag, state_elem_size, &ckpt_elem_count);
    if (!ckpt_payload || ckpt_elem_count != state_elem_count) {
        rep->status = RT_JOURNAL_REPLAY_ERR_CHECKPOINT_MISMATCH;
        (void)snprintf(rep->diagnostic, sizeof(rep->diagnostic),
                       "VeriObjC Checkpoint Replay Error: invalid or mismatched checkpoint VOBJ v1 snapshot");
        return rep->status;
    }

    const struct veriobjc_journal_record_v1 *ckpt_rec = &recs[checkpoint_seq];
    if (ckpt_rec->chain_hash != veriobjc_journal_record_hash(ckpt_rec) ||
        ckpt_rec->seq != (uint64_t)checkpoint_seq) {
        rep->status = RT_JOURNAL_REPLAY_ERR_CHAIN_HASH;
        (void)snprintf(rep->diagnostic, sizeof(rep->diagnostic),
                       "VeriObjC Checkpoint Replay Error: corrupted checkpoint journal record at seq %u",
                       checkpoint_seq);
        return rep->status;
    }

    if (ckpt_rec->source_kind != VERIOBJC_JOURNAL_SRC_CHECKPOINT ||
        ckpt_rec->payload_len != sizeof(struct veriobjc_journal_checkpoint_v1)) {
        rep->status = RT_JOURNAL_REPLAY_ERR_CHECKPOINT_MISMATCH;
        (void)snprintf(rep->diagnostic, sizeof(rep->diagnostic),
                       "VeriObjC Checkpoint Replay Error: record %u is not a valid checkpoint marker",
                       checkpoint_seq);
        return rep->status;
    }

    struct veriobjc_journal_checkpoint_v1 ckpt_meta;
    __builtin_memcpy(&ckpt_meta, ckpt_rec->payload, sizeof(ckpt_meta));

    struct veriobjc_tape_header ckpt_hdr;
    __builtin_memcpy(&ckpt_hdr, checkpoint_vobj_buf, sizeof(ckpt_hdr));

    if (ckpt_meta.journal_seq != (uint64_t)checkpoint_seq ||
        ckpt_meta.tick_raw != ckpt_rec->tick_raw ||
        ckpt_meta.chain_hash_at_mark != ckpt_rec->prev_chain_hash ||
        ckpt_meta.state_type_tag != state_type_tag ||
        ckpt_meta.state_payload_bytes != ckpt_hdr.payload_bytes ||
        ckpt_meta.state_vobj_checksum != ckpt_hdr.checksum) {
        rep->status = RT_JOURNAL_REPLAY_ERR_CHECKPOINT_MISMATCH;
        (void)snprintf(rep->diagnostic, sizeof(rep->diagnostic),
                       "VeriObjC Checkpoint Replay Error: checkpoint snapshot checksum/metadata mismatch at seq %u",
                       checkpoint_seq);
        return rep->status;
    }

    __builtin_memcpy(working_state_payload, ckpt_payload, (size_t)ckpt_hdr.payload_bytes);
    rep->final_chain_hash = ckpt_rec->chain_hash;

    uint32_t expected_prev = ckpt_rec->chain_hash;
    uint64_t prev_tick = ckpt_rec->tick_raw;
    for (uint32_t i = checkpoint_seq + 1u; i < rec_count; ++i) {
        enum rt_journal_replay_status rc = rt_journal_validate_and_step_record_(
            &recs[i], i, true, prev_tick, expected_prev, step_fn, step_ctx, rep);
        if (rc != RT_JOURNAL_REPLAY_OK) {
            return rc;
        }
        expected_prev = recs[i].chain_hash;
        prev_tick = recs[i].tick_raw;
    }

    return rt_journal_verify_final_vobj_bytes_(
        working_state_payload, state_elem_size, state_elem_count,
        state_type_tag, expected_final_vobj_buf, expected_final_vobj_len, rep);
}

#ifdef __cplusplus
}
#endif

#endif // VERIOBJC_HOST_JOURNAL_REPLAY_H
