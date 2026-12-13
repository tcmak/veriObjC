#pragma once
#include "veriobjc_runtime.h"
#include <vstd/channel.h>
#include <vstd/io.h>

// ---------------------------------------------------------------------------
// @vstd-header: <vstd/journal.h>
// @vstd-purpose: Cache-line-sized (64-byte) append-only FNV-1a hash-chained traffic journal (`vjournal_def`) with `VOBJ v1` snapshot & checkpoint serialization.
// @vstd-tier: Stable
// @vstd-errors: Tier 2 (multi-failure subsystem): append, send/submit, checkpoint, serialize, and wire validation return `vjournal_status_t` covering capacity, payload bound, clock regression, and chain-hash failures.
// @vstd-example-begin
// #include <veriobjc_runtime.h>
// #include <vstd/journal.h>
//
// vjournal_def(AuditJournal4, 4);
//
// veriObjC(nolatency)
// static bool append_and_verify_journal(AuditJournal4 *jnl) {
//     uint32_t msg = 0x1234u, count = 0u, hash = 0u;
//     uint8_t frame[512] = { 0u };
//     size_t written = 0u;
//     vjournal_init(jnl, (vticks){ .raw = 10ULL });
//     if (vjournal_append_raw(jnl, (vticks){ .raw = 11ULL }, VJOURNAL_SRC_SPSC, 1u, &msg, sizeof(msg)) != VJOURNAL_OK) {
//         return false;
//     }
//     if (vjournal_to_bytes(jnl, frame, sizeof(frame), &written) != VJOURNAL_OK) { return false; }
//     return vjournal_validate_bytes(frame, written, &count, &hash) == VJOURNAL_OK && count == 1u;
// }
// @vstd-example-end
// ---------------------------------------------------------------------------

#ifdef __cplusplus
extern "C" {
#endif

/// Fixed byte size (`64` bytes = 1 cache line) of each `struct veriobjc_journal_record_v1` entry.
#define VJOURNAL_RECORD_BYTES       64u
/// Fixed metadata header size (`32` bytes) inside each 64-byte `Journal v1` record.
#define VJOURNAL_RECORD_META_BYTES  32u
/// Maximum inline payload byte capacity (`32` bytes) per `Journal v1` record.
#define VJOURNAL_RECORD_PAYLOAD_CAP VERIOBJC_JOURNAL_PAYLOAD_CAP
/// Outer `VOBJ v1` (`struct veriobjc_tape_header`) frame header byte length (`24` bytes).
#define VJOURNAL_TAPE_HEADER_BYTES  ((uint32_t)sizeof(struct veriobjc_tape_header))

/// Source-kind tag (`1`) identifying a journaled `vspsc_channel` message.
#define VJOURNAL_SRC_SPSC       1u
/// Source-kind tag (`2`) identifying a journaled `vdma_ring` frame submission.
#define VJOURNAL_SRC_DMA_RING   2u
/// Source-kind tag identifying a `VOBJ v1` state checkpoint descriptor bound into the hash chain.
#define VJOURNAL_SRC_CHECKPOINT VERIOBJC_JOURNAL_SRC_CHECKPOINT

#ifdef __cplusplus
#define VJOURNAL_STATIC_ASSERT(cond, msg) static_assert(cond, msg)
#else
#define VJOURNAL_STATIC_ASSERT(cond, msg) _Static_assert(cond, msg)
#endif

VJOURNAL_STATIC_ASSERT(
    sizeof(struct veriobjc_journal_record_v1) == VJOURNAL_RECORD_BYTES,
    "veriobjc_journal_record_v1 must be exactly 64 bytes with zero implicit padding");
VJOURNAL_STATIC_ASSERT(
    sizeof(struct veriobjc_journal_checkpoint_v1) == VJOURNAL_RECORD_PAYLOAD_CAP,
    "veriobjc_journal_checkpoint_v1 must be 32 bytes with zero implicit padding");

/// Named status codes for journal appending, coupled ring writes, `VOBJ v1` framing, and hash-chain verification.
typedef enum
#ifdef __cplusplus
    : uint32_t
#endif
{
    VJOURNAL_OK                    = 0u,
    VJOURNAL_ERR_INVALID_ARG       = 1u,
    VJOURNAL_ERR_CAPACITY_FULL     = 2u,
    VJOURNAL_ERR_PAYLOAD_TOO_LARGE = 3u,
    VJOURNAL_ERR_CLOCK_REGRESSION  = 4u,
    VJOURNAL_ERR_SINK_FULL         = 5u,
    VJOURNAL_ERR_BUFFER_TOO_SMALL  = 6u,
    VJOURNAL_ERR_TAPE_FRAME        = 7u,
    VJOURNAL_ERR_CHAIN_HASH        = 8u,
    VJOURNAL_ERR_SEQ_GAP           = 9u
} vjournal_status_t;

/// Header metadata tracking monotonic `last_tick`, record `count`, `capacity`, and rolling `head_hash`.
struct vjournal_core {
    vticks   last_tick;
    uint32_t count;
    uint32_t capacity;
    uint32_t head_hash;
    uint32_t _pad;
};

/// Defines a fixed-capacity inline journal struct holding `Capacity` 64-byte `Journal v1` records.
#define vjournal_def(Name, Capacity) \
    VJOURNAL_STATIC_ASSERT((Capacity) >= 1, #Name ": Capacity must be >= 1"); \
    typedef struct { \
        struct vjournal_core core; \
        struct veriobjc_journal_record_v1 records[(Capacity)]; \
    } Name

static inline void vjournal_init_raw_(
    void *jnl_raw,
    size_t records_off,
    uint32_t capacity,
    vticks start)
{
    if (!jnl_raw) {
        return;
    }
    uint8_t *base = (uint8_t *)jnl_raw;
    struct vjournal_core *core = (struct vjournal_core *)base;
    void *records = (void *)(base + records_off);

    core->last_tick = start;
    core->count = 0u;
    core->capacity = capacity;
    core->head_hash = VERIOBJC_JOURNAL_GENESIS_HASH;
    core->_pad = 0u;
    __builtin_memset(records, 0, (size_t)capacity * sizeof(struct veriobjc_journal_record_v1));
}

/// Resets `jnl_ptr` to genesis FNV-1a hash, zero records, and monotonic floor `start_ticks`.
#define vjournal_init(jnl_ptr, start_ticks) \
    vjournal_init_raw_( \
        (void *)(jnl_ptr), \
        __builtin_offsetof(__typeof__(*(jnl_ptr)), records), \
        (uint32_t)(sizeof((jnl_ptr)->records) / sizeof(struct veriobjc_journal_record_v1)), \
        (start_ticks))

static inline vjournal_status_t vjournal_append_raw_(
    void *jnl_raw,
    size_t records_off,
    vticks now,
    uint16_t source_kind,
    uint16_t source_id,
    const void *payload,
    uint32_t payload_len)
{
    if (!jnl_raw ||
        (source_kind != VJOURNAL_SRC_SPSC &&
         source_kind != VJOURNAL_SRC_DMA_RING &&
         source_kind != VJOURNAL_SRC_CHECKPOINT) ||
        (payload_len > 0u && !payload)) {
        return VJOURNAL_ERR_INVALID_ARG;
    }
    if (payload_len > VJOURNAL_RECORD_PAYLOAD_CAP) {
        return VJOURNAL_ERR_PAYLOAD_TOO_LARGE;
    }

    uint8_t *base = (uint8_t *)jnl_raw;
    struct vjournal_core *core = (struct vjournal_core *)base;
    struct veriobjc_journal_record_v1 *records =
        (struct veriobjc_journal_record_v1 *)(base + records_off);

    if (vticks_lt(now, core->last_tick)) {
        return VJOURNAL_ERR_CLOCK_REGRESSION;
    }
    if (core->count >= core->capacity) {
        return VJOURNAL_ERR_CAPACITY_FULL;
    }

    uint32_t idx = core->count;
    struct veriobjc_journal_record_v1 *rec = &records[idx];
    rec->seq = (uint64_t)idx;
    rec->tick_raw = now.raw;
    rec->source_kind = source_kind;
    rec->source_id = source_id;
    rec->payload_len = payload_len;
    rec->prev_chain_hash = core->head_hash;
    __builtin_memset(rec->payload, 0, VJOURNAL_RECORD_PAYLOAD_CAP);
    if (payload_len > 0u) {
        __builtin_memcpy(rec->payload, payload, payload_len);
    }
    rec->chain_hash = veriobjc_journal_record_hash(rec);

    core->head_hash = rec->chain_hash;
    core->last_tick = now;
    core->count = idx + 1u;
    return VJOURNAL_OK;
}

/// Appends a raw `<= 32`-byte record at `now`, failing closed on clock regression or full capacity.
#define vjournal_append_raw(jnl_ptr, now, source_kind, source_id, payload_ptr, payload_len) \
    vjournal_append_raw_( \
        (void *)(jnl_ptr), \
        __builtin_offsetof(__typeof__(*(jnl_ptr)), records), \
        (now), (uint16_t)(source_kind), (uint16_t)(source_id), \
        (const void *)(payload_ptr), (uint32_t)(payload_len))

// Atomic steady-path send + journal on an SPSC channel (checks journal space & tick first)
static inline vjournal_status_t vjournal_send_spsc_raw_(
    void *jnl_raw,
    size_t jnl_records_off,
    vticks now,
    uint16_t source_id,
    void *chan_raw,
    size_t head_off,
    size_t tail_off,
    size_t cap_off,
    size_t slots_off,
    size_t elem_size,
    const void *val_ptr)
{
    if (!jnl_raw || !chan_raw) {
        return VJOURNAL_ERR_INVALID_ARG;
    }
    struct vjournal_core *core = (struct vjournal_core *)jnl_raw;
    if (core->count >= core->capacity) {
        return VJOURNAL_ERR_CAPACITY_FULL;
    }

    uint8_t *cbase = (uint8_t *)chan_raw;
    uint32_t *head_ptr = (uint32_t *)(cbase + head_off);
    const uint32_t *tail_ptr = (const uint32_t *)(cbase + tail_off);
    uint32_t cap_val = *(const uint32_t *)(cbase + cap_off);
    void *slots_ptr = (void *)(cbase + slots_off);

    if (!__vspsc_channel_send_raw(
            chan_raw, head_ptr, tail_ptr, cap_val,
            slots_ptr, elem_size, val_ptr)) {
        return VJOURNAL_ERR_SINK_FULL;
    }
    return vjournal_append_raw_(
        jnl_raw, jnl_records_off, now,
        VJOURNAL_SRC_SPSC, source_id, val_ptr, (uint32_t)elem_size);
}

/// Atomically verifies journal room, sends `val` on `chan_ptr`, and records `VJOURNAL_SRC_SPSC` at `now`.
#define vjournal_send_spsc(jnl_ptr, now, source_id, chan_ptr, val) \
    ((void)sizeof(uint8_t[(sizeof((chan_ptr)->slots[0]) <= VJOURNAL_RECORD_PAYLOAD_CAP) ? 1 : -1]), \
     vjournal_send_spsc_raw_( \
         (void *)(jnl_ptr), \
         __builtin_offsetof(__typeof__(*(jnl_ptr)), records), \
         (now), (uint16_t)(source_id), \
         (void *)(chan_ptr), \
         __builtin_offsetof(__typeof__(*(chan_ptr)), head), \
         __builtin_offsetof(__typeof__(*(chan_ptr)), tail), \
         __builtin_offsetof(__typeof__(*(chan_ptr)), cap), \
         __builtin_offsetof(__typeof__(*(chan_ptr)), slots), \
         sizeof((chan_ptr)->slots[0]), \
         __vspsc_val_ptr(__typeof__((chan_ptr)->slots[0]), (val))))

// Atomic steady-path submit + journal on a DMA descriptor ring
static inline vjournal_status_t vjournal_submit_dma_raw_(
    void *jnl_raw,
    size_t jnl_records_off,
    vticks now,
    uint16_t source_id,
    void *ring_raw,
    size_t head_off,
    size_t tail_off,
    size_t cap_off,
    size_t line_size_off,
    size_t frame_lens_off,
    size_t lines_off,
    const uint8_t *payload,
    uint32_t payload_len)
{
    if (!jnl_raw || !ring_raw) {
        return VJOURNAL_ERR_INVALID_ARG;
    }
    if (payload_len > VJOURNAL_RECORD_PAYLOAD_CAP) {
        return VJOURNAL_ERR_PAYLOAD_TOO_LARGE;
    }
    struct vjournal_core *core = (struct vjournal_core *)jnl_raw;
    if (core->count >= core->capacity) {
        return VJOURNAL_ERR_CAPACITY_FULL;
    }

    uint8_t *rbase = (uint8_t *)ring_raw;
    uint32_t *head_ptr = (uint32_t *)(rbase + head_off);
    uint32_t tail_val = *(const uint32_t *)(rbase + tail_off);
    uint32_t cap_val = *(const uint32_t *)(rbase + cap_off);
    uint32_t line_size_val = *(const uint32_t *)(rbase + line_size_off);
    uint32_t *frame_lens = (uint32_t *)(rbase + frame_lens_off);
    uint8_t *lines_base = (uint8_t *)(rbase + lines_off);

    if (!__vdma_ring_submit_raw(
            ring_raw, head_ptr, tail_val, cap_val, line_size_val,
            frame_lens, lines_base, payload, payload_len)) {
        return VJOURNAL_ERR_SINK_FULL;
    }
    return vjournal_append_raw_(
        jnl_raw, jnl_records_off, now,
        VJOURNAL_SRC_DMA_RING, source_id, payload, payload_len);
}

/// Atomically verifies journal room, submits `(payload_ptr, payload_len)` to `ring_ptr`, and records `VJOURNAL_SRC_DMA_RING`.
#define vjournal_submit_dma(jnl_ptr, now, source_id, ring_ptr, payload_ptr, payload_len) \
    vjournal_submit_dma_raw_( \
        (void *)(jnl_ptr), \
        __builtin_offsetof(__typeof__(*(jnl_ptr)), records), \
        (now), (uint16_t)(source_id), \
        (void *)(ring_ptr), \
        __builtin_offsetof(__typeof__(*(ring_ptr)), head), \
        __builtin_offsetof(__typeof__(*(ring_ptr)), tail), \
        __builtin_offsetof(__typeof__(*(ring_ptr)), ring_cap), \
        __builtin_offsetof(__typeof__(*(ring_ptr)), line_size), \
        __builtin_offsetof(__typeof__(*(ring_ptr)), frame_lens), \
        __builtin_offsetof(__typeof__(*(ring_ptr)), lines), \
        (const uint8_t *)(payload_ptr), (uint32_t)(payload_len))

// Emit a VOBJ v1 state snapshot and bind a VJOURNAL_SRC_CHECKPOINT record into the journal chain (Task 7e.3)
static inline vjournal_status_t vjournal_mark_checkpoint_raw_(
    void *jnl_raw,
    size_t records_off,
    vticks now,
    uint16_t source_id,
    const void *state_payload,
    uint32_t elem_size,
    uint32_t elem_count,
    uint16_t state_tag,
    void *out_state_vobj_buf,
    size_t out_cap,
    size_t *out_written,
    struct veriobjc_journal_checkpoint_v1 *out_desc)
{
    if (!jnl_raw || !state_payload || elem_size == 0u || elem_count == 0u || !out_state_vobj_buf) {
        return VJOURNAL_ERR_INVALID_ARG;
    }
    struct vjournal_core *core = (struct vjournal_core *)jnl_raw;
    if (vticks_lt(now, core->last_tick)) {
        return VJOURNAL_ERR_CLOCK_REGRESSION;
    }
    if (core->count >= core->capacity) {
        return VJOURNAL_ERR_CAPACITY_FULL;
    }

    size_t written = veriobjc_to_bytes(
        state_payload, elem_size, elem_count, state_tag, out_state_vobj_buf, out_cap);
    if (written == 0u) {
        return VJOURNAL_ERR_BUFFER_TOO_SMALL;
    }

    struct veriobjc_tape_header hdr;
    __builtin_memcpy(&hdr, out_state_vobj_buf, sizeof(hdr));

    struct veriobjc_journal_checkpoint_v1 desc = {
        .journal_seq         = (uint64_t)core->count,
        .tick_raw            = now.raw,
        .chain_hash_at_mark  = core->head_hash,
        .state_vobj_checksum = hdr.checksum,
        .state_type_tag      = state_tag,
        .reserved_pad        = 0u,
        .state_payload_bytes = hdr.payload_bytes
    };

    (void)vjournal_append_raw_(
        jnl_raw, records_off, now,
        VJOURNAL_SRC_CHECKPOINT, source_id,
        &desc, (uint32_t)sizeof(desc));

    if (out_written) {
        *out_written = written;
    }
    if (out_desc) {
        *out_desc = desc;
    }
    return VJOURNAL_OK;
}

/// Serializes `state_ptr` as a `VOBJ v1` frame and appends a `VJOURNAL_SRC_CHECKPOINT` record binding its checksum.
#define vjournal_mark_checkpoint(jnl_ptr, now, source_id, state_ptr, elem_size, elem_count, state_tag, out_vobj_buf, out_cap, out_written_ptr, out_desc_ptr) \
    vjournal_mark_checkpoint_raw_( \
        (void *)(jnl_ptr), \
        __builtin_offsetof(__typeof__(*(jnl_ptr)), records), \
        (now), (uint16_t)(source_id), \
        (const void *)(state_ptr), (uint32_t)(elem_size), (uint32_t)(elem_count), (uint16_t)(state_tag), \
        (out_vobj_buf), (out_cap), (out_written_ptr), (out_desc_ptr))

// Serialize journal into a VOBJ v1 snapshot buffer
static inline vjournal_status_t vjournal_to_bytes_raw_(
    const void *jnl_raw,
    size_t records_off,
    void *out_buf,
    size_t out_cap,
    size_t *out_written)
{
    if (!jnl_raw || !out_buf) {
        return VJOURNAL_ERR_INVALID_ARG;
    }
    const uint8_t *base = (const uint8_t *)jnl_raw;
    const struct vjournal_core *core = (const struct vjournal_core *)base;
    const void *records = (const void *)(base + records_off);

    size_t written = veriobjc_to_bytes(
        records,
        (uint32_t)sizeof(struct veriobjc_journal_record_v1),
        core->count,
        VERIOBJC_JOURNAL_V1_TAG,
        out_buf,
        out_cap);
    if (written == 0u) {
        return VJOURNAL_ERR_BUFFER_TOO_SMALL;
    }
    if (out_written) {
        *out_written = written;
    }
    return VJOURNAL_OK;
}

/// Serializes all populated records of `jnl_ptr` into a `VOBJ v1` (`0x4A4E`) byte buffer.
#define vjournal_to_bytes(jnl_ptr, out_buf, out_cap, out_written_ptr) \
    vjournal_to_bytes_raw_( \
        (const void *)(jnl_ptr), \
        __builtin_offsetof(__typeof__(*(jnl_ptr)), records), \
        (out_buf), (out_cap), (out_written_ptr))

/// Validates a `VOBJ v1` journal byte buffer's header checksum, contiguous sequence IDs, monotonic ticks, and FNV-1a chain.
static inline vjournal_status_t vjournal_validate_bytes(
    const void *in_buf,
    size_t in_len,
    uint32_t *out_count,
    uint32_t *out_final_hash)
{
    uint32_t elem_count = 0u;
    const struct veriobjc_journal_record_v1 *recs =
        (const struct veriobjc_journal_record_v1 *)veriobjc_from_bytes(
            in_buf, in_len,
            VERIOBJC_JOURNAL_V1_TAG,
            (uint32_t)sizeof(struct veriobjc_journal_record_v1),
            &elem_count);
    if (!recs) {
        return VJOURNAL_ERR_TAPE_FRAME;
    }

    uint32_t expected_prev = VERIOBJC_JOURNAL_GENESIS_HASH;
    uint64_t prev_tick = 0ULL;
    for (uint32_t i = 0u; i < elem_count; ++i) {
        const struct veriobjc_journal_record_v1 *r = &recs[i];
        if (r->prev_chain_hash != expected_prev ||
            r->chain_hash != veriobjc_journal_record_hash(r)) {
            return VJOURNAL_ERR_CHAIN_HASH;
        }
        if (r->seq != (uint64_t)i) {
            return VJOURNAL_ERR_SEQ_GAP;
        }
        if (i > 0u && r->tick_raw < prev_tick) {
            return VJOURNAL_ERR_CLOCK_REGRESSION;
        }
        if (r->payload_len > VJOURNAL_RECORD_PAYLOAD_CAP) {
            return VJOURNAL_ERR_PAYLOAD_TOO_LARGE;
        }
        if (r->source_kind != VJOURNAL_SRC_SPSC &&
            r->source_kind != VJOURNAL_SRC_DMA_RING &&
            r->source_kind != VJOURNAL_SRC_CHECKPOINT) {
            return VJOURNAL_ERR_INVALID_ARG;
        }
        expected_prev = r->chain_hash;
        prev_tick = r->tick_raw;
    }

    if (out_count) {
        *out_count = elem_count;
    }
    if (out_final_hash) {
        *out_final_hash = expected_prev;
    }
    return VJOURNAL_OK;
}

#ifdef __cplusplus
}
#endif
