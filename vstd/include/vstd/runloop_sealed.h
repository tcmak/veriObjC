#pragma once
#include "veriobjc_runtime.h"
#include <rt/dispatch.h>
#include <vstd/result.h>
#include <vstd/span.h>
#include <vstd/runloop.h>

// ---------------------------------------------------------------------------
// @vstd-header: <vstd/runloop_sealed.h>
// @vstd-purpose: Closed-world `@sealed` object runloop generator (`vrunloop_sealed_def`) dispatching `-[BaseClass poll:budget:]` via static 16-bit `type_tag` switches with zero `void *ctx` callbacks.
// @vstd-tier: Experimental
// @vstd-errors: Tier 2 (multi-failure `vresult` subsystem): `poll:budget:` returns `vrunloop_poll_result_t` and `stepAt:trace:` returns `vrunloop_sealed_step_result_t` checked by `VOBJC-MEM-014`.
// @vstd-example-begin
// #include <veriobjc_runtime.h>
// #include <vstd/runloop_sealed.h>
//
// __attribute__((objc_root_class))
// veriObjC(sealed)
// @interface DemoPollable
// - (vrunloop_poll_result_t)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency);
// @end
// @implementation DemoPollable
// - (vrunloop_poll_result_t)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency) {
//     (void)now;
//     return vresult_ok(vrunloop_poll_result_t, (budget > 0u) ? 1u : 0u);
// }
// @end
//
// vrunloop_sealed_def(DemoSealedLoop2, DemoPollable, 2)
// @vstd-example-end
// ---------------------------------------------------------------------------

/// Error code (`1`) returned in `vrunloop_sealed_step_result_t` when runloop state is invalid.
#define VRUNLOOP_SEALED_ERR_INVALID_STATE    1u
/// Error code (`3`) returned in `vrunloop_sealed_step_result_t` when `now < last_step_tick`.
#define VRUNLOOP_SEALED_ERR_CLOCK_REGRESSION 3u
/// Error code (`4`) returned in `vrunloop_sealed_step_result_t` when a pollable reports `work > budget`.
#define VRUNLOOP_SEALED_ERR_BUDGET_EXCEEDED  4u

/// `vresult` type (`uint32_t` work count or `uint32_t` error code) returned by `-[BaseClass poll:budget:]`.
vresult_def(vrunloop_poll_result_t, uint32_t, uint32_t);
/// `vresult` type (`uint32_t` total work or `VRUNLOOP_SEALED_ERR_*` code) returned by `-[Name stepAt:trace:]`.
vresult_def(vrunloop_sealed_step_result_t, uint32_t, uint32_t);

#ifdef __OBJC__

#ifdef __cplusplus
#define __VRUNLOOP_SEALED_STATIC_ASSERT(cond, msg) static_assert((cond), msg)
#else
#define __VRUNLOOP_SEALED_STATIC_ASSERT(cond, msg) _Static_assert((cond), msg)
#endif

/// Declares the `@interface` of a `@sealed, final` object runloop `Name` over `BaseClass` with capacity `N` (header half for multi-TU builds).
#define vrunloop_sealed_decl(Name, BaseClass, N) \
    __VRUNLOOP_SEALED_STATIC_ASSERT( \
        (N) >= 1u && (N) <= VRUNLOOP_MAX_POLLABLES_TRACE, \
        "vrunloop_sealed_def capacity N must be in [1, VRUNLOOP_MAX_POLLABLES_TRACE]"); \
    vspan_def(VERIOBJC_CONCAT(Name, _PollableSpan_), BaseClass *); \
    __attribute__((objc_root_class)) \
    veriObjC(sealed, final) \
    @interface Name { \
    @private \
        BaseClass *slots[N]; \
        uint32_t   budgets[N]; \
        uint32_t   count; \
        vticks     last_step_tick; \
        uint64_t   step_seq; \
    } \
    - (bool)initAtTick:(vticks)start_tick veriObjC(cold); \
    - (bool)registerPollable:(BaseClass *)pollable budget:(uint32_t)budget veriObjC(cold); \
    - (vrunloop_sealed_step_result_t)stepAt:(vticks)now \
                                      trace:(struct vrunloop_step_result *)out_trace veriObjC(nolatency); \
    @end

/// Emits the `@implementation` of a `@sealed, final` object runloop `Name` declared by `vrunloop_sealed_decl` (`.m` half for multi-TU builds).
#define vrunloop_sealed_impl(Name, BaseClass, N) \
    @implementation Name \
    - (bool)initAtTick:(vticks)start_tick veriObjC(cold) { \
        for (uint32_t i = 0u; i < (uint32_t)(N); ++i) { \
            self->slots[i]   = (BaseClass *)NULL; \
            self->budgets[i] = 0u; \
        } \
        self->count          = 0u; \
        self->last_step_tick = start_tick; \
        self->step_seq       = 0ULL; \
        return true; \
    } \
    - (bool)registerPollable:(BaseClass *)pollable budget:(uint32_t)budget veriObjC(cold) { \
        if (!pollable || budget == 0u || budget > VRUNLOOP_LMAX_CAP || \
            self->count >= (uint32_t)(N)) { \
            return false; \
        } \
        self->slots[self->count]   = pollable; \
        self->budgets[self->count] = budget; \
        self->count += 1u; \
        return true; \
    } \
    - (vrunloop_sealed_step_result_t)stepAt:(vticks)now \
                                      trace:(struct vrunloop_step_result *)out_trace veriObjC(nolatency) { \
        if (vticks_lt(now, self->last_step_tick)) { \
            return vresult_err(vrunloop_sealed_step_result_t, VRUNLOOP_SEALED_ERR_CLOCK_REGRESSION); \
        } \
        VERIOBJC_CONCAT(Name, _PollableSpan_) pollables = \
            vspan_from_array(VERIOBJC_CONCAT(Name, _PollableSpan_), self->slots); \
        uint32_t total_work = 0u; \
        for (size_t i = 0u; i < (size_t)self->count && i < pollables.len; ++i) { \
            BaseClass **p_slot = vspan_at(&pollables, i); \
            uint32_t budget = self->budgets[i]; \
            vrunloop_poll_result_t res = [*p_slot poll:now budget:budget]; \
            if (vresult_is_ok(res)) { \
                uint32_t work = vresult_unwrap_checked(res); \
                if (work > budget) { \
                    return vresult_err(vrunloop_sealed_step_result_t, VRUNLOOP_SEALED_ERR_BUDGET_EXCEEDED); \
                } \
                total_work += work; \
            } else { \
                return vresult_err(vrunloop_sealed_step_result_t, res.err); \
            } \
        } \
        self->last_step_tick = now; \
        self->step_seq += 1ULL; \
        if (out_trace) { \
            *out_trace = (struct vrunloop_step_result){ \
                .tick           = now, \
                .step_seq       = self->step_seq, \
                .pollable_count = self->count, \
                .total_work     = total_work \
            }; \
        } \
        return vresult_ok(vrunloop_sealed_step_result_t, total_work); \
    } \
    @end

/// Single-TU convenience macro emitting both `vrunloop_sealed_decl(Name, BaseClass, N)` and `vrunloop_sealed_impl(Name, BaseClass, N)`.
#define vrunloop_sealed_def(Name, BaseClass, N) \
    vrunloop_sealed_decl(Name, BaseClass, N) \
    vrunloop_sealed_impl(Name, BaseClass, N)

#endif /* __OBJC__ */
