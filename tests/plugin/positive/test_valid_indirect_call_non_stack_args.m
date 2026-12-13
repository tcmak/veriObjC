// Task 7f.5: Valid twin for indirect-call stack-reference escape checking (VOBJC-MEM-034).
// Verifies that indirect function-pointer calls (including `<vstd/runloop.h>`
// `vrunloop_poll_fn` callbacks) accept:
//   1. Flat value structs (`veriObjC(flat)`), scalars, and `veriobjc_handle`s
//      computed from `VERIOBJC_SCOPED_STACK` scratch (copied out by value),
//   2. Pointers to `static` / file-scope storage (`Depth = 0`), and
//   3. Caller-supplied pointer parameters (`ParmVarDecl`, `Depth = 0`).
#include "veriobjc_runtime.h"
#include <vstd/runloop.h>

struct veriObjC(flat) flat_order_summary {
    uint64_t order_id;
    uint32_t total_lots;
    uint32_t checksum;
};

typedef uint32_t (*summary_observer_fn_t)(
    struct flat_order_summary summary,
    const uint32_t *caller_ctx_table,
    struct veriobjc_handle slot_handle
) veriObjC(fn_effect(nolatency));

vrunloop_def(ValidIndirectLoop2, 2, 16);

static uint32_t g_static_lookup_weights[4] = { 10u, 20u, 30u, 40u };

veriObjC(pure, nolatency)
static uint32_t observe_flat_summary(
    struct flat_order_summary summary,
    const uint32_t *caller_ctx_table,
    struct veriobjc_handle slot_handle
) {
    uint32_t base = caller_ctx_table ? caller_ctx_table[summary.checksum & 3u] : 0u;
    return summary.total_lots + base + slot_handle.generation;
}

veriObjC(nolatency)
static uint32_t valid_steady_poll_cb(void *ctx, vticks now, uint32_t budget) {
    uint32_t *acc = (uint32_t *)ctx;
    if (acc && budget > 0u) {
        *acc += (uint32_t)(now.raw & 0xFFULL);
        return 1u;
    }
    return 0u;
}

veriObjC(nolatency)
uint32_t dispatch_non_escaping_indirect_calls(
    summary_observer_fn_t obs_cb,
    const uint32_t *caller_supplied_table,
    uint8_t *caller_arena_buf,
    size_t caller_arena_len
) {
    struct veriobjc_stack scratch;
    veriobjc_stack_init(&scratch, caller_arena_buf, caller_arena_len);
    VERIOBJC_SCOPED_STACK(&scratch);

    // Allocate scratch on `VERIOBJC_SCOPED_STACK`, fold into a flat value struct,
    // and pass ONLY the flat value + Depth-0 pointers across the indirect call.
    uint32_t *tmp = (uint32_t *)veriobjc_stack_alloc(&scratch, 2u * sizeof(uint32_t));
    if (!tmp || !obs_cb) {
        return 0u;
    }
    tmp[0] = 25u;
    tmp[1] = 35u;

    struct flat_order_summary flat_copy = {
        .order_id   = 7001ULL,
        .total_lots = tmp[0] + tmp[1],
        .checksum   = 2u
    };
    struct veriobjc_handle h = { .slot = 0u, .generation = 1u };

    uint32_t a = obs_cb(flat_copy, caller_supplied_table, h);
    uint32_t b = obs_cb(flat_copy, g_static_lookup_weights, h);
    return a + b;
}

veriObjC(cold)
uint32_t run_valid_indirect_runloop_twin(void) {
    static uint8_t arena_mem[256] veriObjC(aligned(64));
    static uint32_t poll_acc = 0u;
    ValidIndirectLoop2 loop;
    vrunloop_init(&loop, (vticks){ .raw = 10ULL });
    if (vrunloop_register(&loop, valid_steady_poll_cb, &poll_acc, 4u, NULL) != VRUNLOOP_OK) {
        return 0u;
    }
    if (vrunloop_step(&loop, (vticks){ .raw = 15ULL }, NULL) != VRUNLOOP_OK) {
        return 0u;
    }
    return poll_acc + dispatch_non_escaping_indirect_calls(
        observe_flat_summary, g_static_lookup_weights, arena_mem, sizeof(arena_mem));
}
