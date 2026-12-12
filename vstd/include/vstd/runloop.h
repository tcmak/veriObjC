#pragma once
#include "veriobjc_runtime.h"
#include <vstd/channel.h>
#include <vstd/io.h>
#include <vstd/timer.h>

// ---------------------------------------------------------------------------
// <vstd/runloop.h> — Step-Based Runloop & Bounded Pollables (Task 7a.4)
// Layer: vstd (depends on: rt, <vstd/channel.h>, <vstd/io.h>, <vstd/timer.h>;
//        zero sys0, hw, or host imports)
//
// Design:
//   Busy-poll deterministic event-loop engine composing shipped SPSC flat-value
//   channels (Task 3.8), non-blocking DMA descriptor rings (Task 3.11), and
//   hierarchical timing wheels (Task 7a.3) into a bounded `step()` loop over
//   virtual or calibrated `vticks`.
//
// Contract Scorecard (Phase 7a Convention vs. Checked-Property Discipline):
//   - [CHECKED BY COMPILER / PLUGIN TODAY]:
//       * Static runloop geometry (`MaxPollables` in [1, 32],
//         `MaxWorkPerPollable` in [1, 4096]) enforced at compile time via
//         `_Static_assert` / `static_assert`.
//       * `@blocking` / `@io` / `@alloc` / `@cold` calls inside any
//         `veriObjC(nolatency)` step function or `veriObjC(nolatency)` pollable
//         callback are rejected at compile time by the shipped Task 2.8.1
//         effect gate (`AstBanChecks.cpp`).
//       * SPSC single-producer invariant (`vspsc_channel`) and static ring
//         capacity (`vdma_ring`) are enforced by `ContainerChecks.cpp`.
//       * Indirect `vrunloop_poll_fn` callbacks registered into `vrunloop_def`
//         carry `veriObjC(fn_effect(nolatency))` (Task 7c.1, `VOBJC-META-014` /
//         `VOBJC-META-015`, closing `LG-002` & `LG-003`): registering an
//         unannotated, `@cold`, `@io`, `@blocking`, or `@alloc` function fails
//         at compile time at the `vrunloop_register` site with zero runtime
//         representation overhead.
//   - [DOCUMENTED CONVENTION / RUNTIME FAIL-CLOSED IN 7a]:
//       * Per-step work bound (`lmax` convention, `1 <= budget <= MaxWorkPerPollable`
//         and `<= VRUNLOOP_LMAX_CAP`): `vrunloop_register` and the direct drain
//         adapters reject `budget == 0` (`VRUNLOOP_ERR_BUDGET_ZERO`) and
//         unbounded / over-ceiling budgets (`VRUNLOOP_ERR_BUDGET_EXCEEDED`),
//         and `vrunloop_step` fails closed if a pollable reports `work > budget`.
//         Static AST/CFG loop-trip (`lmax`) discharge on arbitrary user loops
//         is deferred to Block 7c (Candidate 7c.3, gated on Block 7b evidence).
//
// Virtual Clock Rule (7a):
//   Time enters `vrunloop_step` and `vrunloop_poll_timers` strictly as an
//   explicit `vticks` value. Zero wall-clock or `rdtsc` reads appear here.
// ---------------------------------------------------------------------------

#ifdef __cplusplus
extern "C" {
#endif

#define VRUNLOOP_MAX_POLLABLES_TRACE 32u
#define VRUNLOOP_LMAX_CAP            4096u

typedef enum
#ifdef __cplusplus
    : uint32_t
#endif
{
    VRUNLOOP_OK                   = 0u,
    VRUNLOOP_ERR_INVALID_ARG      = 1u,
    VRUNLOOP_ERR_CAPACITY_FULL    = 2u,
    VRUNLOOP_ERR_BUDGET_ZERO      = 3u,
    VRUNLOOP_ERR_BUDGET_EXCEEDED  = 4u,
    VRUNLOOP_ERR_CLOCK_REGRESSION = 5u
} vrunloop_status_t;

// ---------------------------------------------------------------------------
// 1. Direct Bounded Primitive Drain Adapters (zero function-pointer indirection)
// ---------------------------------------------------------------------------

static inline vrunloop_status_t vrunloop_drain_spsc_raw_(
    void *chan_raw,
    size_t head_off,
    size_t tail_off,
    size_t cap_off,
    size_t slots_off,
    size_t elem_size,
    void *out_items,
    uint32_t max_items,
    uint32_t *out_drained)
{
    if (!chan_raw || !out_items) {
        return VRUNLOOP_ERR_INVALID_ARG;
    }
    if (max_items == 0u) {
        return VRUNLOOP_ERR_BUDGET_ZERO;
    }
    if (max_items > VRUNLOOP_LMAX_CAP) {
        return VRUNLOOP_ERR_BUDGET_EXCEEDED;
    }

    uint8_t *base = (uint8_t *)chan_raw;
    const uint32_t *head_ptr = (const uint32_t *)(base + head_off);
    uint32_t *tail_ptr = (uint32_t *)(base + tail_off);
    uint32_t cap_val = *(const uint32_t *)(base + cap_off);
    const void *slots_ptr = (const void *)(base + slots_off);

    uint32_t drained = 0u;
    uint8_t *dst_base = (uint8_t *)out_items;
    for (uint32_t i = 0u; i < max_items; ++i) {
        if (!__vspsc_channel_recv_raw(
                chan_raw, head_ptr, tail_ptr, cap_val,
                slots_ptr, elem_size,
                (void *)(dst_base + (size_t)i * elem_size))) {
            break;
        }
        drained++;
    }
    if (out_drained) {
        *out_drained = drained;
    }
    return VRUNLOOP_OK;
}

#define vrunloop_drain_spsc(chan_ptr, out_items_ptr, max_items, out_drained_ptr) \
    vrunloop_drain_spsc_raw_( \
        (void *)(chan_ptr), \
        __builtin_offsetof(__typeof__(*(chan_ptr)), head), \
        __builtin_offsetof(__typeof__(*(chan_ptr)), tail), \
        __builtin_offsetof(__typeof__(*(chan_ptr)), cap), \
        __builtin_offsetof(__typeof__(*(chan_ptr)), slots), \
        sizeof((chan_ptr)->slots[0]), \
        (void *)(out_items_ptr), \
        (uint32_t)(max_items), \
        (out_drained_ptr))

static inline vrunloop_status_t vrunloop_drain_dma_ring_raw_(
    void *ring_raw,
    size_t head_off,
    size_t tail_off,
    size_t cap_off,
    size_t line_size_off,
    size_t frame_lens_off,
    size_t lines_off,
    uint8_t *out_frames,
    uint32_t frame_stride,
    uint32_t max_frames,
    uint32_t *out_lens,
    uint32_t *out_drained)
{
    if (!ring_raw || !out_frames || frame_stride == 0u || !out_lens) {
        return VRUNLOOP_ERR_INVALID_ARG;
    }
    if (max_frames == 0u) {
        return VRUNLOOP_ERR_BUDGET_ZERO;
    }
    if (max_frames > VRUNLOOP_LMAX_CAP) {
        return VRUNLOOP_ERR_BUDGET_EXCEEDED;
    }

    uint8_t *base = (uint8_t *)ring_raw;
    uint32_t head_val = *(const uint32_t *)(base + head_off);
    uint32_t *tail_ptr = (uint32_t *)(base + tail_off);
    uint32_t cap_val = *(const uint32_t *)(base + cap_off);
    uint32_t line_size_val = *(const uint32_t *)(base + line_size_off);
    const uint32_t *frame_lens = (const uint32_t *)(base + frame_lens_off);
    const uint8_t *lines_base = (const uint8_t *)(base + lines_off);

    uint32_t drained = 0u;
    for (uint32_t i = 0u; i < max_frames; ++i) {
        uint32_t flen = 0u;
        if (!__vdma_ring_poll_raw(
                ring_raw, head_val, tail_ptr, cap_val, line_size_val,
                frame_lens, lines_base,
                out_frames + (size_t)i * (size_t)frame_stride,
                frame_stride, &flen)) {
            break;
        }
        out_lens[i] = flen;
        drained++;
    }
    if (out_drained) {
        *out_drained = drained;
    }
    return VRUNLOOP_OK;
}

#define vrunloop_drain_dma_ring(ring_ptr, out_frames_ptr, frame_stride, max_frames, out_lens_ptr, out_drained_ptr) \
    vrunloop_drain_dma_ring_raw_( \
        (void *)(ring_ptr), \
        __builtin_offsetof(__typeof__(*(ring_ptr)), head), \
        __builtin_offsetof(__typeof__(*(ring_ptr)), tail), \
        __builtin_offsetof(__typeof__(*(ring_ptr)), ring_cap), \
        __builtin_offsetof(__typeof__(*(ring_ptr)), line_size), \
        __builtin_offsetof(__typeof__(*(ring_ptr)), frame_lens), \
        __builtin_offsetof(__typeof__(*(ring_ptr)), lines), \
        (uint8_t *)(out_frames_ptr), \
        (uint32_t)(frame_stride), \
        (uint32_t)(max_frames), \
        (out_lens_ptr), \
        (out_drained_ptr))

static inline vrunloop_status_t vrunloop_poll_timers_raw_(
    void *wheel_raw,
    size_t buckets_off,
    size_t entries_off,
    vticks now,
    uint32_t *out_expired_ids,
    uint32_t max_expired,
    uint32_t *out_fired)
{
    if (!wheel_raw || !out_expired_ids) {
        return VRUNLOOP_ERR_INVALID_ARG;
    }
    if (max_expired == 0u) {
        return VRUNLOOP_ERR_BUDGET_ZERO;
    }
    if (max_expired > VRUNLOOP_LMAX_CAP) {
        return VRUNLOOP_ERR_BUDGET_EXCEEDED;
    }

    vtimer_status_t rc = vtimer_wheel_advance_raw_(
        wheel_raw, buckets_off, entries_off,
        now, out_expired_ids, max_expired, out_fired);
    if (rc == VTIMER_ERR_CLOCK_REGRESSION) {
        return VRUNLOOP_ERR_CLOCK_REGRESSION;
    }
    return VRUNLOOP_OK;
}

#define vrunloop_poll_timers(wheel_ptr, now, out_expired_ids, max_expired, out_fired_ptr) \
    vrunloop_poll_timers_raw_( \
        (void *)(wheel_ptr), \
        __builtin_offsetof(__typeof__(*(wheel_ptr)), bucket_heads), \
        __builtin_offsetof(__typeof__(*(wheel_ptr)), entries), \
        (now), \
        (out_expired_ids), \
        (uint32_t)(max_expired), \
        (out_fired_ptr))

// ---------------------------------------------------------------------------
// 2. Composable Step-Based Runloop Engine (vrunloop_def)
// ---------------------------------------------------------------------------

// Pollable callback contract: enforced at compile time via
// `veriObjC(fn_effect(nolatency))` (Task 7c.1, closing LG-002/LG-003); must
// process at most `budget` items and return the count processed (`<= budget`).
typedef uint32_t (*vrunloop_poll_fn)(void *ctx, vticks now, uint32_t budget)
    veriObjC(fn_effect(nolatency));

struct vrunloop_pollable {
    vrunloop_poll_fn poll_fn;
    void            *ctx;
    uint32_t         budget;
};

struct vrunloop_core {
    vticks   now;
    uint64_t step_seq;
    uint32_t pollable_count;
    uint32_t max_pollables;
    uint32_t max_work_per_pollable;
};

struct vrunloop_step_result {
    vticks   tick;
    uint64_t step_seq;
    uint32_t total_work;
    uint32_t pollable_count;
    uint32_t per_pollable_work[VRUNLOOP_MAX_POLLABLES_TRACE];
};

#ifdef __cplusplus
#define VRUNLOOP_STATIC_ASSERT(cond, msg) static_assert(cond, msg)
#else
#define VRUNLOOP_STATIC_ASSERT(cond, msg) _Static_assert(cond, msg)
#endif

VRUNLOOP_STATIC_ASSERT(
    sizeof(struct vrunloop_step_result) ==
        sizeof(vticks) + sizeof(uint64_t) + 2u * sizeof(uint32_t) +
            VRUNLOOP_MAX_POLLABLES_TRACE * sizeof(uint32_t),
    "vrunloop_step_result must have zero implicit padding bytes");

#define vrunloop_def(Name, MaxPollables, MaxWorkPerPollable) \
    VRUNLOOP_STATIC_ASSERT((MaxPollables) >= 1 && (MaxPollables) <= VRUNLOOP_MAX_POLLABLES_TRACE, \
        #Name ": MaxPollables must be in [1, 32]"); \
    VRUNLOOP_STATIC_ASSERT((MaxWorkPerPollable) >= 1 && (MaxWorkPerPollable) <= VRUNLOOP_LMAX_CAP, \
        #Name ": MaxWorkPerPollable must be in [1, 4096]"); \
    typedef struct { \
        struct vrunloop_core core; \
        struct vrunloop_pollable pollables[(MaxPollables)]; \
        uint8_t _cfg_max_work[(MaxWorkPerPollable)]; \
    } Name

static inline void vrunloop_init_raw_(
    void *loop_raw,
    size_t pollables_off,
    uint32_t max_pollables,
    uint32_t max_work_per_pollable,
    vticks start)
{
    if (!loop_raw) {
        return;
    }
    uint8_t *base = (uint8_t *)loop_raw;
    struct vrunloop_core *core = (struct vrunloop_core *)base;
    struct vrunloop_pollable *pollables = (struct vrunloop_pollable *)(base + pollables_off);

    core->now = start;
    core->step_seq = 0ULL;
    core->pollable_count = 0u;
    core->max_pollables = max_pollables;
    core->max_work_per_pollable = max_work_per_pollable;

    for (uint32_t i = 0u; i < max_pollables; ++i) {
        pollables[i].poll_fn = (vrunloop_poll_fn)NULL;
        pollables[i].ctx = NULL;
        pollables[i].budget = 0u;
    }
}

#define vrunloop_init(loop_ptr, start_ticks) \
    vrunloop_init_raw_( \
        (void *)(loop_ptr), \
        __builtin_offsetof(__typeof__(*(loop_ptr)), pollables), \
        (uint32_t)(sizeof((loop_ptr)->pollables) / sizeof(struct vrunloop_pollable)), \
        (uint32_t)sizeof((loop_ptr)->_cfg_max_work), \
        (start_ticks))

static inline vrunloop_status_t vrunloop_register_raw_(
    void *loop_raw,
    size_t pollables_off,
    vrunloop_poll_fn poll_fn,
    void *ctx,
    uint32_t budget,
    uint32_t *out_poll_id)
{
    if (!loop_raw || !poll_fn) {
        return VRUNLOOP_ERR_INVALID_ARG;
    }
    uint8_t *base = (uint8_t *)loop_raw;
    struct vrunloop_core *core = (struct vrunloop_core *)base;
    struct vrunloop_pollable *pollables = (struct vrunloop_pollable *)(base + pollables_off);

    if (budget == 0u) {
        return VRUNLOOP_ERR_BUDGET_ZERO;
    }
    if (budget > core->max_work_per_pollable) {
        return VRUNLOOP_ERR_BUDGET_EXCEEDED;
    }
    if (core->pollable_count >= core->max_pollables) {
        return VRUNLOOP_ERR_CAPACITY_FULL;
    }

    uint32_t idx = core->pollable_count;
    pollables[idx].poll_fn = poll_fn;
    pollables[idx].ctx = ctx;
    pollables[idx].budget = budget;
    core->pollable_count++;

    if (out_poll_id) {
        *out_poll_id = idx;
    }
    return VRUNLOOP_OK;
}

#define vrunloop_register(loop_ptr, poll_fn, ctx, budget, out_poll_id) \
    vrunloop_register_raw_( \
        (void *)(loop_ptr), \
        __builtin_offsetof(__typeof__(*(loop_ptr)), pollables), \
        (poll_fn), (ctx), (uint32_t)(budget), (out_poll_id))

static inline vrunloop_status_t vrunloop_step_raw_(
    void *loop_raw,
    size_t pollables_off,
    vticks now,
    struct vrunloop_step_result *out_trace)
{
    if (!loop_raw) {
        return VRUNLOOP_ERR_INVALID_ARG;
    }
    uint8_t *base = (uint8_t *)loop_raw;
    struct vrunloop_core *core = (struct vrunloop_core *)base;
    struct vrunloop_pollable *pollables = (struct vrunloop_pollable *)(base + pollables_off);

    if (vticks_lt(now, core->now)) {
        return VRUNLOOP_ERR_CLOCK_REGRESSION;
    }

    struct vrunloop_step_result local_trace;
    struct vrunloop_step_result *tr = out_trace ? out_trace : &local_trace;
    tr->tick = now;
    tr->step_seq = core->step_seq + 1ULL;
    tr->total_work = 0u;
    tr->pollable_count = core->pollable_count;
    for (uint32_t i = 0u; i < VRUNLOOP_MAX_POLLABLES_TRACE; ++i) {
        tr->per_pollable_work[i] = 0u;
    }

    for (uint32_t i = 0u; i < core->pollable_count; ++i) {
        uint32_t w = pollables[i].poll_fn(pollables[i].ctx, now, pollables[i].budget);
        if (w > pollables[i].budget) {
            return VRUNLOOP_ERR_BUDGET_EXCEEDED;
        }
        tr->per_pollable_work[i] = w;
        tr->total_work += w;
    }

    core->now = now;
    core->step_seq++;
    return VRUNLOOP_OK;
}

#define vrunloop_step(loop_ptr, now, out_trace_ptr) \
    vrunloop_step_raw_( \
        (void *)(loop_ptr), \
        __builtin_offsetof(__typeof__(*(loop_ptr)), pollables), \
        (now), (out_trace_ptr))

#ifdef __cplusplus
}
#endif
