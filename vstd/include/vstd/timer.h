#pragma once
#include "veriobjc_runtime.h"

// ---------------------------------------------------------------------------
// <vstd/timer.h> — Hierarchical Timing Wheel & Deadlines (Task 7a.3)
// Layer: vstd (depends on: rt ONLY — no sys0, hw, or host)
//
// Design:
//   Constant-bounds radix-2^B hierarchical timing wheel over vticks strong
//   types (hoisted into rt/veriobjc_runtime.h so vstd never imports sys0).
//   Power-of-two slots per level => branchless bit-shift/mask indexing
//   (zero /, %, or * on schedule, advance, and cancel hot paths).
//   Deadline objects consumable by the runloop (7a.4) and vtimer_spin_until
//   bounded waits. Overflow/underflow fail closed with named vtimer_status_t
//   diagnostics.
//
// Contract Scorecard (Phase 7a Discipline):
//   - [CHECKED BY COMPILER / PLUGIN TODAY]:
//       * Cross-clock-domain mixing (vticks vs vns) rejected as nominal C
//         struct type error.
//       * Static wheel geometry invariants (BitsPerLevel in [1, 16],
//         NumLevels in [1, 8], MaxTimers >= 1, BitsPerLevel * NumLevels <= 63)
//         enforced at compile time via _Static_assert / static_assert.
//       * Blocking OS sleep/I/O calls inside @nolatency deadline waits
//         rejected by the shipped Task 2.8.1 effect gate.
//   - [DOCUMENTED CONVENTION / RUNTIME FAIL-CLOSED IN 7a]:
//       * Schedule bounds (slot_id < MaxTimers, active uniqueness, future
//         deadline > now, delta < horizon) and monotonic advance (new_now >= now)
//         fail closed at runtime via vtimer_status_t.
//       * Bounded spin trip count (max_polls) is caller-supplied and returns
//         VTIMER_ERR_SPIN_BUDGET_EXHAUSTED on exhaustion (promotion to @spin /
//         lmax check gated on Block 7b evidence in Candidate 7c.3).
//
// Virtual Clock Rule (7a):
//   All unit tests run on an injected virtual tick source instead of wall time.
//   Zero wall-clock or hardware rdtsc reads appear anywhere in this header.
// ---------------------------------------------------------------------------

#ifdef __cplusplus
extern "C" {
#endif

// ---------------------------------------------------------------------------
// Status codes — every failure is named, never silent
// ---------------------------------------------------------------------------

typedef enum
#ifdef __cplusplus
    : uint32_t
#endif
{
    VTIMER_OK                        = 0u,
    VTIMER_OK_PARTIAL                = 1u,  // output buffer full, more expired
    VTIMER_ERR_INVALID_ARG           = 2u,
    VTIMER_ERR_PAST_DEADLINE         = 3u,
    VTIMER_ERR_HORIZON_OVERFLOW      = 4u,
    VTIMER_ERR_CAPACITY_FULL         = 5u,
    VTIMER_ERR_CLOCK_REGRESSION      = 6u,
    VTIMER_ERR_SPIN_BUDGET_EXHAUSTED = 7u
} vtimer_status_t;

// ---------------------------------------------------------------------------
// vdeadline — a future expiry point in vticks
// ---------------------------------------------------------------------------

typedef struct {
    vticks expiry;
} vdeadline;

static inline vdeadline vdeadline_after(vticks now, vticks delta) {
    uint64_t sum = now.raw + delta.raw;
    if (sum < now.raw) {
        sum = UINT64_MAX;
    }
    return (vdeadline){ .expiry = { .raw = sum } };
}

static inline bool vdeadline_expired(vdeadline d, vticks now) {
    return now.raw >= d.expiry.raw;
}

// ---------------------------------------------------------------------------
// Timer entry & core wheel metadata (100% pointer-free / flat layout)
// ---------------------------------------------------------------------------

#define VTIMER_BUCKET_EMPTY UINT32_MAX

struct vtimer_entry {
    vticks   deadline;
    uint32_t next_in_bucket;  // singly-linked list within bucket (VTIMER_BUCKET_EMPTY = end)
    uint32_t bucket_idx;      // owning bucket index while active (enables O(1) cancel)
    bool     active;
};

struct vtimer_wheel_core {
    vticks   now;
    uint32_t active_count;
    uint32_t bits_per_level;
    uint32_t num_levels;
    uint32_t total_bits;       // bits_per_level * num_levels
    uint32_t slots_per_level;  // 1u << bits_per_level
    uint32_t max_timers;
    uint64_t horizon;          // 1ULL << total_bits
};

// ---------------------------------------------------------------------------
// vtimer_wheel_def — generates a fixed-capacity, pointer-free wheel struct
//
// Usage:  vtimer_wheel_def(MyWheel, 6, 2, 64);
//   BitsPerLevel=6, NumLevels=2 => 64 slots/level, horizon=4096 ticks
// ---------------------------------------------------------------------------

#ifdef __cplusplus
#define VTIMER_STATIC_ASSERT(cond, msg) static_assert(cond, msg)
#else
#define VTIMER_STATIC_ASSERT(cond, msg) _Static_assert(cond, msg)
#endif

#define vtimer_wheel_def(Name, BitsPerLevel, NumLevels, MaxTimers) \
    VTIMER_STATIC_ASSERT((BitsPerLevel) >= 1 && (BitsPerLevel) <= 16, \
        #Name ": BitsPerLevel must be in [1, 16]"); \
    VTIMER_STATIC_ASSERT((NumLevels) >= 1 && (NumLevels) <= 8, \
        #Name ": NumLevels must be in [1, 8]"); \
    VTIMER_STATIC_ASSERT((MaxTimers) >= 1, \
        #Name ": MaxTimers must be >= 1"); \
    VTIMER_STATIC_ASSERT((uint64_t)(BitsPerLevel) * (uint64_t)(NumLevels) <= 63, \
        #Name ": BitsPerLevel * NumLevels must be <= 63"); \
    typedef struct { \
        struct vtimer_wheel_core core; \
        uint32_t bucket_heads[(1u << (BitsPerLevel)) * (NumLevels)]; \
        struct vtimer_entry entries[(MaxTimers)]; \
        uint8_t _cfg_bits[(BitsPerLevel)]; \
        uint8_t _cfg_levels[(NumLevels)]; \
    } Name

// ---------------------------------------------------------------------------
// Internal radix-2^B bucket selector & Level-0 drain helper
// ---------------------------------------------------------------------------

static inline uint32_t vtimer_select_bucket_(
    const struct vtimer_wheel_core *core,
    uint64_t ref_tick,
    uint64_t exp_tick)
{
    uint64_t diff = exp_tick ^ ref_tick;
    uint32_t level = 0u;
    uint32_t level_shift = 0u;
    uint32_t shift = core->total_bits;
    for (uint32_t lv = core->num_levels; lv > 1u; ) {
        --lv;
        shift -= core->bits_per_level;
        if ((diff >> shift) != 0ULL) {
            level = lv;
            level_shift = shift;
            break;
        }
    }
    uint32_t slot = (uint32_t)((exp_tick >> level_shift) &
                               (uint64_t)(core->slots_per_level - 1u));
    return (level << core->bits_per_level) + slot;
}

static inline bool vtimer_drain_l0_at_tick_(
    struct vtimer_wheel_core *core,
    uint32_t *bucket_heads,
    struct vtimer_entry *entries,
    uint64_t tick,
    uint32_t *out_ids,
    uint32_t out_cap,
    uint32_t *collected)
{
    uint32_t l0_bucket = (uint32_t)(tick & (uint64_t)(core->slots_per_level - 1u));
    while (bucket_heads[l0_bucket] != VTIMER_BUCKET_EMPTY) {
        if (*collected >= out_cap) {
            return true;
        }
        uint32_t entry_id = bucket_heads[l0_bucket];
        bucket_heads[l0_bucket] = entries[entry_id].next_in_bucket;
        entries[entry_id].next_in_bucket = VTIMER_BUCKET_EMPTY;
        entries[entry_id].active = false;
        core->active_count--;
        out_ids[*collected] = entry_id;
        (*collected)++;
    }
    return false;
}

// ---------------------------------------------------------------------------
// vtimer_wheel_init — initialize wheel to a starting tick (in-memory, not @cold)
// ---------------------------------------------------------------------------

static inline void vtimer_wheel_init_raw_(
    void *wheel_raw,
    size_t buckets_off,
    size_t entries_off,
    uint32_t bits_per_level,
    uint32_t num_levels,
    uint32_t max_timers,
    vticks start)
{
    if (!wheel_raw) {
        return;
    }
    uint8_t *base = (uint8_t *)wheel_raw;
    struct vtimer_wheel_core *core = (struct vtimer_wheel_core *)base;
    uint32_t *bucket_heads = (uint32_t *)(base + buckets_off);
    struct vtimer_entry *entries = (struct vtimer_entry *)(base + entries_off);

    uint32_t total_bits = bits_per_level * num_levels;
    uint32_t slots_per_level = 1u << bits_per_level;
    uint32_t total_buckets = slots_per_level * num_levels;

    core->now = start;
    core->active_count = 0u;
    core->bits_per_level = bits_per_level;
    core->num_levels = num_levels;
    core->total_bits = total_bits;
    core->slots_per_level = slots_per_level;
    core->max_timers = max_timers;
    core->horizon = 1ULL << total_bits;

    for (uint32_t i = 0u; i < total_buckets; ++i) {
        bucket_heads[i] = VTIMER_BUCKET_EMPTY;
    }
    for (uint32_t i = 0u; i < max_timers; ++i) {
        entries[i].deadline = (vticks){ .raw = 0ULL };
        entries[i].next_in_bucket = VTIMER_BUCKET_EMPTY;
        entries[i].bucket_idx = 0u;
        entries[i].active = false;
    }
}

#define vtimer_wheel_init(wheel_ptr, start_ticks) \
    vtimer_wheel_init_raw_( \
        (void *)(wheel_ptr), \
        __builtin_offsetof(__typeof__(*(wheel_ptr)), bucket_heads), \
        __builtin_offsetof(__typeof__(*(wheel_ptr)), entries), \
        (uint32_t)sizeof((wheel_ptr)->_cfg_bits), \
        (uint32_t)sizeof((wheel_ptr)->_cfg_levels), \
        (uint32_t)(sizeof((wheel_ptr)->entries) / sizeof(struct vtimer_entry)), \
        (start_ticks))

// ---------------------------------------------------------------------------
// vtimer_wheel_schedule — insert a timer at a future deadline in O(levels)
// ---------------------------------------------------------------------------

static inline vtimer_status_t vtimer_wheel_schedule_raw_(
    void *wheel_raw,
    size_t buckets_off,
    size_t entries_off,
    uint32_t slot_id,
    vdeadline dl)
{
    if (!wheel_raw) {
        return VTIMER_ERR_INVALID_ARG;
    }
    uint8_t *base = (uint8_t *)wheel_raw;
    struct vtimer_wheel_core *core = (struct vtimer_wheel_core *)base;
    uint32_t *bucket_heads = (uint32_t *)(base + buckets_off);
    struct vtimer_entry *entries = (struct vtimer_entry *)(base + entries_off);

    if (slot_id >= core->max_timers || entries[slot_id].active) {
        return VTIMER_ERR_CAPACITY_FULL;
    }
    if (dl.expiry.raw <= core->now.raw) {
        return VTIMER_ERR_PAST_DEADLINE;
    }
    uint64_t delta = dl.expiry.raw - core->now.raw;
    if (delta >= core->horizon) {
        return VTIMER_ERR_HORIZON_OVERFLOW;
    }

    uint32_t bucket_idx = vtimer_select_bucket_(core, core->now.raw, dl.expiry.raw);
    entries[slot_id].deadline = dl.expiry;
    entries[slot_id].bucket_idx = bucket_idx;
    entries[slot_id].active = true;
    entries[slot_id].next_in_bucket = bucket_heads[bucket_idx];
    bucket_heads[bucket_idx] = slot_id;

    core->active_count++;
    return VTIMER_OK;
}

#define vtimer_wheel_schedule(wheel_ptr, slot_id, dl) \
    vtimer_wheel_schedule_raw_( \
        (void *)(wheel_ptr), \
        __builtin_offsetof(__typeof__(*(wheel_ptr)), bucket_heads), \
        __builtin_offsetof(__typeof__(*(wheel_ptr)), entries), \
        (slot_id), (dl))

// ---------------------------------------------------------------------------
// vtimer_wheel_advance — advance virtual/calibrated tick, collect expired IDs
// ---------------------------------------------------------------------------

static inline vtimer_status_t vtimer_wheel_advance_raw_(
    void *wheel_raw,
    size_t buckets_off,
    size_t entries_off,
    vticks new_now,
    uint32_t *out_ids,
    uint32_t out_cap,
    uint32_t *out_count)
{
    if (!wheel_raw || (out_cap > 0u && !out_ids)) {
        return VTIMER_ERR_INVALID_ARG;
    }
    uint32_t dummy_count = 0u;
    if (!out_count) {
        out_count = &dummy_count;
    }
    *out_count = 0u;

    uint8_t *base = (uint8_t *)wheel_raw;
    struct vtimer_wheel_core *core = (struct vtimer_wheel_core *)base;
    uint32_t *bucket_heads = (uint32_t *)(base + buckets_off);
    struct vtimer_entry *entries = (struct vtimer_entry *)(base + entries_off);

    if (new_now.raw < core->now.raw) {
        return VTIMER_ERR_CLOCK_REGRESSION;
    }

    uint32_t collected = 0u;

    // Drain any due timers left at core->now from a prior VTIMER_OK_PARTIAL
    if (vtimer_drain_l0_at_tick_(core, bucket_heads, entries,
                                 core->now.raw, out_ids, out_cap, &collected)) {
        *out_count = collected;
        return VTIMER_OK_PARTIAL;
    }

    while (core->now.raw < new_now.raw) {
        uint64_t next_tick = core->now.raw + 1ULL;

        // Top-down cascade: re-bucket higher levels into lower levels on wrap
        uint32_t lv_shift = core->total_bits;
        for (uint32_t lv = core->num_levels; lv > 1u; ) {
            --lv;
            lv_shift -= core->bits_per_level;
            uint64_t lv_mask = (1ULL << lv_shift) - 1ULL;
            if ((next_tick & lv_mask) == 0ULL) {
                uint32_t slot = (uint32_t)((next_tick >> lv_shift) &
                                           (uint64_t)(core->slots_per_level - 1u));
                uint32_t bkt = (lv << core->bits_per_level) + slot;
                uint32_t entry_id = bucket_heads[bkt];
                bucket_heads[bkt] = VTIMER_BUCKET_EMPTY;

                while (entry_id != VTIMER_BUCKET_EMPTY) {
                    uint32_t next_entry = entries[entry_id].next_in_bucket;
                    uint32_t dst_bkt = vtimer_select_bucket_(
                        core, next_tick, entries[entry_id].deadline.raw);
                    entries[entry_id].bucket_idx = dst_bkt;
                    entries[entry_id].next_in_bucket = bucket_heads[dst_bkt];
                    bucket_heads[dst_bkt] = entry_id;
                    entry_id = next_entry;
                }
            }
        }

        core->now.raw = next_tick;

        if (vtimer_drain_l0_at_tick_(core, bucket_heads, entries,
                                     next_tick, out_ids, out_cap, &collected)) {
            *out_count = collected;
            return VTIMER_OK_PARTIAL;
        }
    }

    *out_count = collected;
    return VTIMER_OK;
}

#define vtimer_wheel_advance(wheel_ptr, new_now, out_ids, out_cap, out_count) \
    vtimer_wheel_advance_raw_( \
        (void *)(wheel_ptr), \
        __builtin_offsetof(__typeof__(*(wheel_ptr)), bucket_heads), \
        __builtin_offsetof(__typeof__(*(wheel_ptr)), entries), \
        (new_now), (out_ids), (out_cap), (out_count))

// ---------------------------------------------------------------------------
// vtimer_wheel_cancel — cancel an active timer by slot ID
// ---------------------------------------------------------------------------

static inline vtimer_status_t vtimer_wheel_cancel_raw_(
    void *wheel_raw,
    size_t buckets_off,
    size_t entries_off,
    uint32_t slot_id)
{
    if (!wheel_raw) {
        return VTIMER_ERR_INVALID_ARG;
    }
    uint8_t *base = (uint8_t *)wheel_raw;
    struct vtimer_wheel_core *core = (struct vtimer_wheel_core *)base;
    uint32_t *bucket_heads = (uint32_t *)(base + buckets_off);
    struct vtimer_entry *entries = (struct vtimer_entry *)(base + entries_off);

    if (slot_id >= core->max_timers || !entries[slot_id].active) {
        return VTIMER_ERR_INVALID_ARG;
    }

    uint32_t bkt = entries[slot_id].bucket_idx;
    uint32_t *prev_ptr = &bucket_heads[bkt];
    while (*prev_ptr != slot_id) {
        prev_ptr = &entries[*prev_ptr].next_in_bucket;
    }
    *prev_ptr = entries[slot_id].next_in_bucket;
    entries[slot_id].next_in_bucket = VTIMER_BUCKET_EMPTY;
    entries[slot_id].active = false;
    core->active_count--;
    return VTIMER_OK;
}

#define vtimer_wheel_cancel(wheel_ptr, slot_id) \
    vtimer_wheel_cancel_raw_( \
        (void *)(wheel_ptr), \
        __builtin_offsetof(__typeof__(*(wheel_ptr)), bucket_heads), \
        __builtin_offsetof(__typeof__(*(wheel_ptr)), entries), \
        (slot_id))

// ---------------------------------------------------------------------------
// vtimer_spin_until — bounded busy-wait spin until deadline or budget
// ---------------------------------------------------------------------------

typedef vticks (*vtimer_tick_source_fn)(void *ctx) veriObjC(fn_effect(nolatency));

static inline vtimer_status_t vtimer_spin_until(
    vdeadline dl,
    uint32_t max_polls,
    vtimer_tick_source_fn poll_fn,
    void *poll_ctx)
{
    if (!poll_fn || max_polls == 0u) {
        return VTIMER_ERR_INVALID_ARG;
    }

    for (uint32_t i = 0u; i < max_polls; ++i) {
        vticks now = poll_fn(poll_ctx);
        if (vdeadline_expired(dl, now)) {
            return VTIMER_OK;
        }
    }

    return VTIMER_ERR_SPIN_BUDGET_EXHAUSTED;
}

#ifdef __cplusplus
}
#endif
