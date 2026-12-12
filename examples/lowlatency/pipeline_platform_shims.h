#pragma once
// ---------------------------------------------------------------------------
// pipeline_platform_shims.h — Single Edge-Shim Boundary (Task 7f.2)
//
// Principle ("One program, two shim sets"):
//   Steady and cold pipeline logic in `examples/lowlatency/*.m` never imports
//   `<host/*.h>` directly and contains zero `#if` platform conditionals.
//   All host/OS vs. bare-metal edge differences live strictly in this file,
//   selected by the explicit `-DVERIOBJC_BAREMETAL_BUILD=1` build macro:
//     - Hosted build (`!defined(VERIOBJC_BAREMETAL_BUILD)`): delegates cold
//       wait/yield to `<host/batch_worker.h>` and offline replay verification
//       to `<host/journal_replay.h>`.
//     - Bare-metal build (`defined(VERIOBJC_BAREMETAL_BUILD)`): uses only
//       `<sys0/time.h>`, `<sys0/mem.h>`, and `<vstd/journal.h>` (zero POSIX /
//       libc / `host/` headers).
// ---------------------------------------------------------------------------

#include "veriobjc_runtime.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef bool (*hft_shim_replay_step_fn)(
    const struct veriobjc_journal_record_v1 *rec,
    void *ctx) veriObjC(fn_effect(cold, effect_io));

enum hft_shim_replay_status {
    HFT_SHIM_REPLAY_OK                      = 0,
    HFT_SHIM_REPLAY_ERR_INVALID_ARG         = 1,
    HFT_SHIM_REPLAY_ERR_TAPE_FRAME          = 2,
    HFT_SHIM_REPLAY_ERR_CHAIN_HASH          = 3,
    HFT_SHIM_REPLAY_ERR_SEQ_GAP             = 4,
    HFT_SHIM_REPLAY_ERR_CLOCK_REGRESSION    = 5,
    HFT_SHIM_REPLAY_ERR_PAYLOAD_LEN         = 6,
    HFT_SHIM_REPLAY_ERR_SOURCE_KIND         = 7,
    HFT_SHIM_REPLAY_ERR_CALLBACK_ABORT      = 8,
    HFT_SHIM_REPLAY_ERR_STATE_DIVERGENCE    = 9,
    HFT_SHIM_REPLAY_ERR_CHECKPOINT_RANGE    = 10,
    HFT_SHIM_REPLAY_ERR_CHECKPOINT_MISMATCH = 11
};

struct hft_shim_replay_summary {
    enum hft_shim_replay_status status;
    uint32_t records_replayed;
    uint32_t final_chain_hash;
};

#if defined(VERIOBJC_BAREMETAL_BUILD)

#include <sys0/mem.h>
#include <sys0/time.h>
#include <vstd/journal.h>

struct hft_shim_wait_ctx {
    uint32_t sleep_ns;
    uint32_t reserved_pad;
    uint64_t wait_calls;
};

veriObjC(cold, effect_io, effect_blocking)
static inline void hft_shim_cold_yield_or_wait(void *raw_ctx) {
    if (!raw_ctx) {
        return;
    }
    struct hft_shim_wait_ctx *cfg = (struct hft_shim_wait_ctx *)raw_ctx;
    cfg->wait_calls++;
    sys0_lfence();
}

veriObjC(cold, effect_io, effect_blocking)
static inline void hft_shim_cold_yield_or_wait_oo(void *raw_ctx) {
    if (!raw_ctx) {
        return;
    }
    struct hft_shim_wait_ctx bm_cfg;
    sys0_memcpy(&bm_cfg, raw_ctx, sizeof(bm_cfg));
    bm_cfg.wait_calls++;
    sys0_memcpy(raw_ctx, &bm_cfg, sizeof(bm_cfg));
    sys0_lfence();
}

static inline enum hft_shim_replay_status hft_shim_verify_state_bytes_bm_(
    const void *actual_payload,
    uint32_t elem_size,
    uint32_t elem_count,
    uint16_t state_tag,
    const void *expected_vobj_buf,
    size_t expected_vobj_len
) {
    size_t payload_bytes = (size_t)elem_size * (size_t)elem_count;
    size_t total_bytes = sizeof(struct veriobjc_tape_header) + payload_bytes;
    if (total_bytes != expected_vobj_len) {
        return HFT_SHIM_REPLAY_ERR_STATE_DIVERGENCE;
    }
    struct veriobjc_tape_header hdr = {
        .magic         = VERIOBJC_TAPE_MAGIC,
        .version       = VERIOBJC_TAPE_VERSION,
        .type_tag      = state_tag,
        .elem_size     = elem_size,
        .elem_count    = elem_count,
        .payload_bytes = (uint32_t)payload_bytes,
        .checksum      = 0u
    };
    hdr.checksum = veriobjc_tape_checksum(&hdr, (const uint8_t *)actual_payload, payload_bytes);
    const uint8_t *exp = (const uint8_t *)expected_vobj_buf;
    if (sys0_memcmp(&hdr, exp, sizeof(hdr)) != 0 ||
        sys0_memcmp(actual_payload, exp + sizeof(hdr), payload_bytes) != 0) {
        return HFT_SHIM_REPLAY_ERR_STATE_DIVERGENCE;
    }
    return HFT_SHIM_REPLAY_OK;
}

veriObjC(cold, effect_io)
static inline enum hft_shim_replay_status hft_shim_validate_and_step_record_bm_(
    const struct veriobjc_journal_record_v1 *r,
    uint32_t idx,
    bool check_tick_regression,
    uint64_t prev_tick,
    uint32_t expected_prev_hash,
    hft_shim_replay_step_fn step_fn,
    void *step_ctx,
    struct hft_shim_replay_summary *sum
) {
    if (r->prev_chain_hash != expected_prev_hash ||
        r->chain_hash != veriobjc_journal_record_hash(r)) {
        sum->status = HFT_SHIM_REPLAY_ERR_CHAIN_HASH;
        return sum->status;
    }
    if (r->seq != (uint64_t)idx) {
        sum->status = HFT_SHIM_REPLAY_ERR_SEQ_GAP;
        return sum->status;
    }
    if (check_tick_regression && r->tick_raw < prev_tick) {
        sum->status = HFT_SHIM_REPLAY_ERR_CLOCK_REGRESSION;
        return sum->status;
    }
    if (r->payload_len > VERIOBJC_JOURNAL_PAYLOAD_CAP) {
        sum->status = HFT_SHIM_REPLAY_ERR_PAYLOAD_LEN;
        return sum->status;
    }
    if (r->source_kind == VERIOBJC_JOURNAL_SRC_CHECKPOINT) {
        if (r->payload_len != sizeof(struct veriobjc_journal_checkpoint_v1)) {
            sum->status = HFT_SHIM_REPLAY_ERR_CHECKPOINT_MISMATCH;
            return sum->status;
        }
        sum->final_chain_hash = r->chain_hash;
        return HFT_SHIM_REPLAY_OK;
    }
    if (r->source_kind != 1u && r->source_kind != 2u) {
        sum->status = HFT_SHIM_REPLAY_ERR_SOURCE_KIND;
        return sum->status;
    }
    if (!step_fn(r, step_ctx)) {
        sum->status = HFT_SHIM_REPLAY_ERR_CALLBACK_ABORT;
        return sum->status;
    }
    sum->records_replayed++;
    sum->final_chain_hash = r->chain_hash;
    return HFT_SHIM_REPLAY_OK;
}

veriObjC(cold, effect_io)
static inline enum hft_shim_replay_status hft_shim_verify_full_replay(
    const void *journal_buf,
    size_t journal_len,
    hft_shim_replay_step_fn step_fn,
    void *step_ctx,
    const void *actual_state_payload,
    uint32_t actual_elem_size,
    uint32_t actual_elem_count,
    uint16_t state_type_tag,
    const void *expected_vobj_buf,
    size_t expected_vobj_len,
    struct hft_shim_replay_summary *out_sum
) {
    struct hft_shim_replay_summary local_sum;
    struct hft_shim_replay_summary *sum = out_sum ? out_sum : &local_sum;
    sum->status           = HFT_SHIM_REPLAY_ERR_INVALID_ARG;
    sum->records_replayed = 0u;
    sum->final_chain_hash = VERIOBJC_JOURNAL_GENESIS_HASH;
    if (!journal_buf || !step_fn || !actual_state_payload || actual_elem_size == 0u || !expected_vobj_buf) {
        return sum->status;
    }
    uint32_t rec_count = 0u;
    const struct veriobjc_journal_record_v1 *recs =
        (const struct veriobjc_journal_record_v1 *)veriobjc_from_bytes(
            journal_buf, journal_len, VERIOBJC_JOURNAL_V1_TAG,
            (uint32_t)sizeof(struct veriobjc_journal_record_v1), &rec_count);
    if (!recs) {
        sum->status = HFT_SHIM_REPLAY_ERR_TAPE_FRAME;
        return sum->status;
    }
    uint32_t expected_prev = VERIOBJC_JOURNAL_GENESIS_HASH;
    uint64_t prev_tick = 0ULL;
    for (uint32_t i = 0u; i < rec_count; ++i) {
        enum hft_shim_replay_status rc = hft_shim_validate_and_step_record_bm_(
            &recs[i], i, i > 0u, prev_tick, expected_prev, step_fn, step_ctx, sum);
        if (rc != HFT_SHIM_REPLAY_OK) {
            return rc;
        }
        expected_prev = recs[i].chain_hash;
        prev_tick = recs[i].tick_raw;
    }
    sum->status = hft_shim_verify_state_bytes_bm_(
        actual_state_payload, actual_elem_size, actual_elem_count,
        state_type_tag, expected_vobj_buf, expected_vobj_len);
    return sum->status;
}

veriObjC(cold, effect_io)
static inline enum hft_shim_replay_status hft_shim_verify_checkpoint_replay(
    const void *journal_buf,
    size_t journal_len,
    uint32_t checkpoint_seq,
    const void *checkpoint_vobj_buf,
    size_t checkpoint_vobj_len,
    hft_shim_replay_step_fn step_fn,
    void *step_ctx,
    void *working_state_payload,
    uint32_t state_elem_size,
    uint32_t state_elem_count,
    uint16_t state_type_tag,
    const void *expected_final_vobj_buf,
    size_t expected_final_vobj_len,
    struct hft_shim_replay_summary *out_sum
) {
    struct hft_shim_replay_summary local_sum;
    struct hft_shim_replay_summary *sum = out_sum ? out_sum : &local_sum;
    sum->status           = HFT_SHIM_REPLAY_ERR_INVALID_ARG;
    sum->records_replayed = 0u;
    sum->final_chain_hash = VERIOBJC_JOURNAL_GENESIS_HASH;
    if (!journal_buf || !checkpoint_vobj_buf || !step_fn || !working_state_payload ||
        state_elem_size == 0u || !expected_final_vobj_buf) {
        return sum->status;
    }
    uint32_t rec_count = 0u;
    const struct veriobjc_journal_record_v1 *recs =
        (const struct veriobjc_journal_record_v1 *)veriobjc_from_bytes(
            journal_buf, journal_len, VERIOBJC_JOURNAL_V1_TAG,
            (uint32_t)sizeof(struct veriobjc_journal_record_v1), &rec_count);
    if (!recs) {
        sum->status = HFT_SHIM_REPLAY_ERR_TAPE_FRAME;
        return sum->status;
    }
    if (checkpoint_seq >= rec_count) {
        sum->status = HFT_SHIM_REPLAY_ERR_CHECKPOINT_RANGE;
        return sum->status;
    }
    uint32_t ckpt_cnt = 0u;
    const void *ckpt_payload = veriobjc_from_bytes(
        checkpoint_vobj_buf, checkpoint_vobj_len, state_type_tag, state_elem_size, &ckpt_cnt);
    if (!ckpt_payload || ckpt_cnt != state_elem_count) {
        sum->status = HFT_SHIM_REPLAY_ERR_CHECKPOINT_MISMATCH;
        return sum->status;
    }
    const struct veriobjc_journal_record_v1 *ckpt_rec = &recs[checkpoint_seq];
    if (ckpt_rec->chain_hash != veriobjc_journal_record_hash(ckpt_rec) ||
        ckpt_rec->seq != (uint64_t)checkpoint_seq) {
        sum->status = HFT_SHIM_REPLAY_ERR_CHAIN_HASH;
        return sum->status;
    }
    if (ckpt_rec->source_kind != VERIOBJC_JOURNAL_SRC_CHECKPOINT ||
        ckpt_rec->payload_len != sizeof(struct veriobjc_journal_checkpoint_v1)) {
        sum->status = HFT_SHIM_REPLAY_ERR_CHECKPOINT_MISMATCH;
        return sum->status;
    }
    struct veriobjc_journal_checkpoint_v1 ckpt_meta;
    sys0_memcpy(&ckpt_meta, ckpt_rec->payload, sizeof(ckpt_meta));
    struct veriobjc_tape_header ckpt_hdr;
    sys0_memcpy(&ckpt_hdr, checkpoint_vobj_buf, sizeof(ckpt_hdr));
    if (ckpt_meta.journal_seq != (uint64_t)checkpoint_seq ||
        ckpt_meta.tick_raw != ckpt_rec->tick_raw ||
        ckpt_meta.chain_hash_at_mark != ckpt_rec->prev_chain_hash ||
        ckpt_meta.state_type_tag != state_type_tag ||
        ckpt_meta.state_payload_bytes != ckpt_hdr.payload_bytes ||
        ckpt_meta.state_vobj_checksum != ckpt_hdr.checksum) {
        sum->status = HFT_SHIM_REPLAY_ERR_CHECKPOINT_MISMATCH;
        return sum->status;
    }
    sys0_memcpy(working_state_payload, ckpt_payload, (size_t)ckpt_hdr.payload_bytes);
    sum->final_chain_hash = ckpt_rec->chain_hash;
    uint32_t expected_prev = ckpt_rec->chain_hash;
    uint64_t prev_tick = ckpt_rec->tick_raw;
    for (uint32_t i = checkpoint_seq + 1u; i < rec_count; ++i) {
        enum hft_shim_replay_status rc = hft_shim_validate_and_step_record_bm_(
            &recs[i], i, true, prev_tick, expected_prev, step_fn, step_ctx, sum);
        if (rc != HFT_SHIM_REPLAY_OK) {
            return rc;
        }
        expected_prev = recs[i].chain_hash;
        prev_tick = recs[i].tick_raw;
    }
    sum->status = hft_shim_verify_state_bytes_bm_(
        working_state_payload, state_elem_size, state_elem_count,
        state_type_tag, expected_final_vobj_buf, expected_final_vobj_len);
    return sum->status;
}

#else /* Hosted build (`!defined(VERIOBJC_BAREMETAL_BUILD)`) */

#include <host/batch_worker.h>
#include <host/journal_replay.h>

typedef struct rt_batch_os_wait_config hft_shim_wait_ctx;
#define hft_shim_wait_ctx rt_batch_os_wait_config

veriObjC(cold, effect_io, effect_blocking)
static inline void hft_shim_cold_yield_or_wait(void *raw_ctx) {
    rt_batch_os_yield_or_sleep_cold(raw_ctx);
}

veriObjC(cold, effect_io, effect_blocking)
static inline void hft_shim_cold_yield_or_wait_oo(void *raw_ctx) {
    if (!raw_ctx) {
        return;
    }
    struct rt_batch_os_wait_config host_cfg;
    __builtin_memcpy(&host_cfg, raw_ctx, sizeof(host_cfg));
    rt_batch_os_yield_or_sleep_cold(&host_cfg);
    __builtin_memcpy(raw_ctx, &host_cfg, sizeof(host_cfg));
}

veriObjC(cold, effect_io)
static inline enum hft_shim_replay_status hft_shim_verify_full_replay(
    const void *journal_buf,
    size_t journal_len,
    hft_shim_replay_step_fn step_fn,
    void *step_ctx,
    const void *actual_state_payload,
    uint32_t actual_elem_size,
    uint32_t actual_elem_count,
    uint16_t state_type_tag,
    const void *expected_vobj_buf,
    size_t expected_vobj_len,
    struct hft_shim_replay_summary *out_sum
) {
    struct rt_journal_replay_report rep;
    enum rt_journal_replay_status rc = rt_journal_replay_and_verify_vobj(
        journal_buf, journal_len, step_fn, step_ctx,
        actual_state_payload, actual_elem_size, actual_elem_count, state_type_tag,
        expected_vobj_buf, expected_vobj_len, &rep);
    if (out_sum) {
        out_sum->status           = (enum hft_shim_replay_status)rc;
        out_sum->records_replayed = rep.records_replayed;
        out_sum->final_chain_hash = rep.final_chain_hash;
    }
    return (enum hft_shim_replay_status)rc;
}

veriObjC(cold, effect_io)
static inline enum hft_shim_replay_status hft_shim_verify_checkpoint_replay(
    const void *journal_buf,
    size_t journal_len,
    uint32_t checkpoint_seq,
    const void *checkpoint_vobj_buf,
    size_t checkpoint_vobj_len,
    hft_shim_replay_step_fn step_fn,
    void *step_ctx,
    void *working_state_payload,
    uint32_t state_elem_size,
    uint32_t state_elem_count,
    uint16_t state_type_tag,
    const void *expected_final_vobj_buf,
    size_t expected_final_vobj_len,
    struct hft_shim_replay_summary *out_sum
) {
    struct rt_journal_replay_report rep;
    enum rt_journal_replay_status rc = rt_journal_replay_from_checkpoint_vobj(
        journal_buf, journal_len, checkpoint_seq, checkpoint_vobj_buf, checkpoint_vobj_len,
        step_fn, step_ctx, working_state_payload,
        state_elem_size, state_elem_count, state_type_tag,
        expected_final_vobj_buf, expected_final_vobj_len, &rep);
    if (out_sum) {
        out_sum->status           = (enum hft_shim_replay_status)rc;
        out_sum->records_replayed = rep.records_replayed;
        out_sum->final_chain_hash = rep.final_chain_hash;
    }
    return (enum hft_shim_replay_status)rc;
}

#endif /* VERIOBJC_BAREMETAL_BUILD */

#ifdef __cplusplus
}
#endif
