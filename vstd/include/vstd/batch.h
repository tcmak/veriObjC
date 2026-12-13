#pragma once
#include "veriobjc_runtime.h"
#include <vstd/channel.h>

#ifdef __cplusplus
extern "C" {
#endif

// ---------------------------------------------------------------------------
// @vstd-header: <vstd/batch.h>
// @vstd-purpose: Paired lock-free SPSC request/response batch exchange (`vbatch_exchange_def`) bridging `@nolatency` steady paths and `@cold @io @blocking` workers.
// @vstd-tier: Stable
// @vstd-errors: Tier 2 (multi-failure subsystem): operations return `vbatch_status_t` (`VBATCH_OK`, `VBATCH_ERR_INVALID_ARG`, `VBATCH_ERR_QUEUE_FULL`, `VBATCH_ERR_HANDLER_FAILED`).
// @vstd-example-begin
// #include <veriobjc_runtime.h>
// #include <vstd/batch.h>
//
// vbatch_exchange_def(AckExchange4, uint32_t, uint32_t, 4);
//
// veriObjC(cold, effect_io, effect_blocking)
// static bool echo_ack_cold(const void *req, void *resp, void *ctx) {
//     (void)ctx;
//     *(uint32_t *)resp = *(const uint32_t *)req + 100u;
//     return true;
// }
//
// veriObjC(cold, effect_io, effect_blocking)
// static uint32_t run_batch_roundtrip(AckExchange4 *ex) {
//     uint32_t processed = 0u, out_ack = 0u, drained = 0u;
//     (void)vbatch_exchange_init(ex);
//     (void)vbatch_submit_steady(ex, 7u);
//     (void)vbatch_cold_drain_batch(ex, 4u, echo_ack_cold, NULL, NULL, NULL, &processed);
//     (void)vbatch_poll_completions_steady(ex, &out_ack, 1u, &drained);
//     return (drained == 1u) ? out_ack : 0u;
// }
// @vstd-example-end
//
// Topology:
//   - Layer: vstd (depends on: rt, <vstd/channel.h> ONLY — 100% freestanding).
//   - Steady `@nolatency` side calls `vbatch_submit_steady` and
//     `vbatch_poll_completions_steady` (non-blocking, bounded SPSC ring ops).
//   - Cold worker side calls `vbatch_cold_drain_batch` (`@cold @io @blocking`,
//     statically rejected outside `@cold` quarantine by `VOBJC-MEM-006`).
// ---------------------------------------------------------------------------

#ifdef __cplusplus
#define VBATCH_STATIC_ASSERT(cond, msg) static_assert((cond), msg)
#else
#define VBATCH_STATIC_ASSERT(cond, msg) _Static_assert((cond), msg)
#endif

/// Named status codes for steady submission, completion polling, and cold batch draining.
typedef enum : uint32_t {
    VBATCH_OK                 = 0u,
    VBATCH_ERR_INVALID_ARG    = 1u,
    VBATCH_ERR_QUEUE_FULL     = 2u,
    VBATCH_ERR_HANDLER_FAILED = 3u
} vbatch_status_t;

/// Effect-typed (`veriObjC(fn_effect(cold, effect_io, effect_blocking))`) handler callback transforming one request into a response.
typedef bool (*vbatch_handler_fn)(const void *req_ptr, void *out_resp_ptr, void *ctx) veriObjC(fn_effect(cold, effect_io, effect_blocking));
/// Effect-typed (`veriObjC(fn_effect(cold, effect_io, effect_blocking))`) idle-wait callback invoked when `0` requests were ready.
typedef void (*vbatch_cold_wait_fn)(void *wait_ctx) veriObjC(fn_effect(cold, effect_io, effect_blocking));

/// Defines a flat paired request/response SPSC exchange struct with power-of-two ring capacity `CapPow2 >= 2`.
#define vbatch_exchange_def(Name, ReqType, RespType, CapPow2) \
    VBATCH_STATIC_ASSERT((CapPow2) >= 2u && (((CapPow2) & ((CapPow2) - 1u)) == 0u), \
                         #Name ": CapPow2 must be a power of two >= 2"); \
    vspsc_channel_def(VERIOBJC_CONCAT(Name, _ReqChan), ReqType, CapPow2); \
    vspsc_channel_def(VERIOBJC_CONCAT(Name, _RespChan), RespType, CapPow2); \
    typedef struct veriObjC(flat) Name { \
        VERIOBJC_CONCAT(Name, _ReqChan)  req_chan; \
        VERIOBJC_CONCAT(Name, _RespChan) resp_chan; \
        ReqType                          req_scratch; \
        RespType                         resp_scratch; \
    } Name

static inline vbatch_status_t vbatch_exchange_init_raw_(
    void *ex_raw, size_t req_off, size_t req_head_off, size_t req_tail_off, size_t req_cap_off,
    size_t resp_off, size_t resp_head_off, size_t resp_tail_off, size_t resp_cap_off, uint32_t cap_val)
{
    if (!ex_raw) {
        return VBATCH_ERR_INVALID_ARG;
    }
    uint8_t *base = (uint8_t *)ex_raw;
    uint8_t *req_c = base + req_off;
    uint8_t *resp_c = base + resp_off;
    __vspsc_channel_init_raw(
        req_c,
        (uint32_t *)(req_c + req_head_off),
        (uint32_t *)(req_c + req_tail_off),
        (uint32_t *)(req_c + req_cap_off),
        cap_val);
    __vspsc_channel_init_raw(
        resp_c,
        (uint32_t *)(resp_c + resp_head_off),
        (uint32_t *)(resp_c + resp_tail_off),
        (uint32_t *)(resp_c + resp_cap_off),
        cap_val);
    return VBATCH_OK;
}

/// Initializes both request and response SPSC channels of `ex_ptr`, returning `vbatch_status_t`.
#define vbatch_exchange_init(ex_ptr) \
    vbatch_exchange_init_raw_( \
        (void *)(ex_ptr), \
        __builtin_offsetof(__typeof__(*(ex_ptr)), req_chan), \
        __builtin_offsetof(__typeof__((ex_ptr)->req_chan), head), \
        __builtin_offsetof(__typeof__((ex_ptr)->req_chan), tail), \
        __builtin_offsetof(__typeof__((ex_ptr)->req_chan), cap), \
        __builtin_offsetof(__typeof__(*(ex_ptr)), resp_chan), \
        __builtin_offsetof(__typeof__((ex_ptr)->resp_chan), head), \
        __builtin_offsetof(__typeof__((ex_ptr)->resp_chan), tail), \
        __builtin_offsetof(__typeof__((ex_ptr)->resp_chan), cap), \
        (uint32_t)(sizeof((ex_ptr)->req_chan.slots) / sizeof((ex_ptr)->req_chan.slots[0])))

static inline vbatch_status_t vbatch_submit_steady_raw_(
    void *ex_raw, size_t req_off, size_t head_off, size_t tail_off,
    size_t cap_off, size_t slots_off, size_t elem_size, const void *val_ptr)
{
    if (!ex_raw) {
        return VBATCH_ERR_INVALID_ARG;
    }
    uint8_t *req_c = (uint8_t *)ex_raw + req_off;
    bool ok = __vspsc_channel_send_raw(
        req_c,
        (uint32_t *)(req_c + head_off),
        (const uint32_t *)(req_c + tail_off),
        *(const uint32_t *)(req_c + cap_off),
        (void *)(req_c + slots_off),
        elem_size,
        val_ptr);
    return ok ? VBATCH_OK : VBATCH_ERR_QUEUE_FULL;
}

/// Enqueues `req_val` from a `@nolatency` steady path without blocking (`VBATCH_ERR_QUEUE_FULL` if full).
#define vbatch_submit_steady(ex_ptr, req_val) \
    vbatch_submit_steady_raw_( \
        (void *)(ex_ptr), \
        __builtin_offsetof(__typeof__(*(ex_ptr)), req_chan), \
        __builtin_offsetof(__typeof__((ex_ptr)->req_chan), head), \
        __builtin_offsetof(__typeof__((ex_ptr)->req_chan), tail), \
        __builtin_offsetof(__typeof__((ex_ptr)->req_chan), cap), \
        __builtin_offsetof(__typeof__((ex_ptr)->req_chan), slots), \
        sizeof((ex_ptr)->req_chan.slots[0]), \
        __vspsc_val_ptr(__typeof__((ex_ptr)->req_chan.slots[0]), (req_val)))

static inline vbatch_status_t vbatch_poll_completions_steady_raw_(
    void *ex_raw, size_t resp_off, size_t head_off, size_t tail_off, size_t cap_off,
    size_t slots_off, size_t elem_size, void *out_resps, uint32_t max_items, uint32_t *out_drained)
{
    if (!ex_raw || !out_resps || max_items == 0u) {
        return VBATCH_ERR_INVALID_ARG;
    }
    uint8_t *resp_c = (uint8_t *)ex_raw + resp_off;
    const uint32_t *head_ptr = (const uint32_t *)(resp_c + head_off);
    uint32_t *tail_ptr = (uint32_t *)(resp_c + tail_off);
    uint32_t cap_val = *(const uint32_t *)(resp_c + cap_off);
    const void *slots_ptr = (const void *)(resp_c + slots_off);

    uint32_t count = 0u;
    uint8_t *dst_base = (uint8_t *)out_resps;
    while (count < max_items) {
        if (!__vspsc_channel_recv_raw(
                resp_c, head_ptr, tail_ptr, cap_val, slots_ptr,
                elem_size, dst_base + (size_t)count * elem_size)) {
            break;
        }
        count++;
    }
    if (out_drained) {
        *out_drained = count;
    }
    return VBATCH_OK;
}

/// Drains up to `max_items` completed responses on the `@nolatency` steady path into `out_resps_ptr`.
#define vbatch_poll_completions_steady(ex_ptr, out_resps_ptr, max_items, out_drained_ptr) \
    vbatch_poll_completions_steady_raw_( \
        (void *)(ex_ptr), \
        __builtin_offsetof(__typeof__(*(ex_ptr)), resp_chan), \
        __builtin_offsetof(__typeof__((ex_ptr)->resp_chan), head), \
        __builtin_offsetof(__typeof__((ex_ptr)->resp_chan), tail), \
        __builtin_offsetof(__typeof__((ex_ptr)->resp_chan), cap), \
        __builtin_offsetof(__typeof__((ex_ptr)->resp_chan), slots), \
        sizeof((ex_ptr)->resp_chan.slots[0]), \
        (void *)(out_resps_ptr), (uint32_t)(max_items), (out_drained_ptr))

veriObjC(cold, effect_io, effect_blocking)
static inline vbatch_status_t vbatch_cold_drain_batch_raw_(
    void *ex_raw, size_t req_off, size_t req_head_off, size_t req_tail_off,
    size_t req_cap_off, size_t req_slots_off, size_t req_elem_size,
    size_t resp_off, size_t resp_head_off, size_t resp_tail_off,
    size_t resp_cap_off, size_t resp_slots_off, size_t resp_elem_size,
    size_t req_scratch_off, size_t resp_scratch_off,
    uint32_t max_batch,
    vbatch_handler_fn handler_fn,
    void *handler_ctx,
    vbatch_cold_wait_fn wait_fn,
    void *wait_ctx,
    uint32_t *out_processed)
{
    uint32_t local_proc = 0u;
    uint32_t *proc_out = out_processed ? out_processed : &local_proc;
    *proc_out = 0u;
    if (!ex_raw || max_batch == 0u || !handler_fn) {
        return VBATCH_ERR_INVALID_ARG;
    }

    uint8_t *base = (uint8_t *)ex_raw;
    uint8_t *req_c = base + req_off;
    uint8_t *resp_c = base + resp_off;
    void *req_tmp = (void *)(base + req_scratch_off);
    void *resp_tmp = (void *)(base + resp_scratch_off);

    const uint32_t *req_head_ptr = (const uint32_t *)(req_c + req_head_off);
    uint32_t *req_tail_ptr = (uint32_t *)(req_c + req_tail_off);
    uint32_t req_cap = *(const uint32_t *)(req_c + req_cap_off);
    const void *req_slots = (const void *)(req_c + req_slots_off);

    uint32_t *resp_head_ptr = (uint32_t *)(resp_c + resp_head_off);
    const uint32_t *resp_tail_ptr = (const uint32_t *)(resp_c + resp_tail_off);
    uint32_t resp_cap = *(const uint32_t *)(resp_c + resp_cap_off);
    void *resp_slots = (void *)(resp_c + resp_slots_off);

    uint32_t processed = 0u;
    while (processed < max_batch) {
        uint32_t req_tail = __atomic_load_n(req_tail_ptr, __ATOMIC_RELAXED);
        uint32_t req_head = __atomic_load_n(req_head_ptr, __ATOMIC_ACQUIRE);
        if (req_tail == req_head) {
            break;
        }
        uint32_t resp_head = __atomic_load_n(resp_head_ptr, __ATOMIC_RELAXED);
        uint32_t resp_tail = __atomic_load_n(resp_tail_ptr, __ATOMIC_ACQUIRE);
        if ((resp_head - resp_tail) >= resp_cap) {
            *proc_out = processed;
            return VBATCH_ERR_QUEUE_FULL;
        }

        (void)__vspsc_channel_recv_raw(
            req_c, req_head_ptr, req_tail_ptr, req_cap, req_slots, req_elem_size, req_tmp);
        __builtin_memset(resp_tmp, 0, resp_elem_size);
        if (!handler_fn(req_tmp, resp_tmp, handler_ctx)) {
            *proc_out = processed;
            return VBATCH_ERR_HANDLER_FAILED;
        }
        (void)__vspsc_channel_send_raw(
            resp_c, resp_head_ptr, resp_tail_ptr, resp_cap, resp_slots, resp_elem_size, resp_tmp);
        processed++;
    }

    if (processed == 0u && wait_fn) {
        wait_fn(wait_ctx);
    }
    *proc_out = processed;
    return VBATCH_OK;
}

/// Drains up to `max_batch` requests inside `@cold` quarantine via `handler_fn` (`VOBJC-MEM-006` forbids steady calls).
#define vbatch_cold_drain_batch(ex_ptr, max_batch, handler_fn, handler_ctx, wait_fn, wait_ctx, out_processed_ptr) \
    vbatch_cold_drain_batch_raw_( \
        (void *)(ex_ptr), \
        __builtin_offsetof(__typeof__(*(ex_ptr)), req_chan), \
        __builtin_offsetof(__typeof__((ex_ptr)->req_chan), head), \
        __builtin_offsetof(__typeof__((ex_ptr)->req_chan), tail), \
        __builtin_offsetof(__typeof__((ex_ptr)->req_chan), cap), \
        __builtin_offsetof(__typeof__((ex_ptr)->req_chan), slots), \
        sizeof((ex_ptr)->req_chan.slots[0]), \
        __builtin_offsetof(__typeof__(*(ex_ptr)), resp_chan), \
        __builtin_offsetof(__typeof__((ex_ptr)->resp_chan), head), \
        __builtin_offsetof(__typeof__((ex_ptr)->resp_chan), tail), \
        __builtin_offsetof(__typeof__((ex_ptr)->resp_chan), cap), \
        __builtin_offsetof(__typeof__((ex_ptr)->resp_chan), slots), \
        sizeof((ex_ptr)->resp_chan.slots[0]), \
        __builtin_offsetof(__typeof__(*(ex_ptr)), req_scratch), \
        __builtin_offsetof(__typeof__(*(ex_ptr)), resp_scratch), \
        (uint32_t)(max_batch), (handler_fn), (handler_ctx), (wait_fn), (wait_ctx), (out_processed_ptr))

#ifdef __cplusplus
}
#endif
