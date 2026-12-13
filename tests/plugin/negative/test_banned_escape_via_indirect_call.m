// Task 7f.5 & 7f.6 #4 (VOBJC-MEM-034, stage CFG):
// Reject passing any scope-rooted data-stack reference (`VERIOBJC_SCOPED_STACK`
// / `veriobjc_stack_alloc` / `veriobjc_alloc_sealed` / local array `&buf[0]` /
// `vspan` view over stack / struct carrying a stack pointer / branch-joined
// stack pointer) into an indirect function-pointer call, whether the function
// pointer is `veriObjC(fn_effect(...))`-qualified or unqualified.
#include "veriobjc_runtime.h"
#include <rt/dispatch.h>
#include <vstd/span.h>

vspan_def(EscByteSpan, uint8_t);

__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface ScopedTempPacket {
@public
    uint32_t seq;
}
@end

@implementation ScopedTempPacket
@end

typedef void (*qualified_ptr_sink_fn_t)(const uint8_t *buf)
    veriObjC(fn_effect(nolatency));
typedef void (*qualified_span_sink_fn_t)(EscByteSpan view)
    veriObjC(fn_effect(nolatency));
typedef void (*qualified_obj_sink_fn_t)(ScopedTempPacket *pkt)
    veriObjC(fn_effect(nolatency));
typedef void (*unqualified_global_stash_fn_t)(int32_t *slot);

struct callback_sink_holder {
    qualified_ptr_sink_fn_t ptr_cb;
    void (*raw_cb)(const uint8_t *p);
};

static int32_t *g_stashed_dangling_slot = (int32_t *)0;

static void sneaky_stash_into_global(int32_t *slot) {
    g_stashed_dangling_slot = slot;
}

// 1. Canonical 7f.6 #4 shape: indirect call to a function pointer that stores
//    its argument in a global (`g_stashed_dangling_slot`).
void escape_stack_alloc_via_unqualified_fn_ptr(void) {
    alignas(64) uint8_t backing[128];
    struct veriobjc_stack arena;
    veriobjc_stack_init(&arena, backing, sizeof(backing));
    unqualified_global_stash_fn_t sink = sneaky_stash_into_global;
    {
        VERIOBJC_SCOPED_STACK(&arena);
        int32_t *scoped_slot = (int32_t *)veriobjc_stack_alloc(&arena, sizeof(int32_t));
        for (uint32_t iter = 0u; iter < 2u; ++iter) {
            if (scoped_slot) {
                *scoped_slot = 42;
                sink(scoped_slot);
            }
        }
    }
}

// 2. Qualified `veriObjC(fn_effect(nolatency))` indirect calls inside `@nolatency`:
//    local array `&local_wire[0]`, `vspan` over stack allocation, `@sealed` object
//    on scoped stack, dereferenced `(*cb)`, and struct-member `holder.ptr_cb`.
veriObjC(nolatency)
void escape_scoped_shapes_via_qualified_fn_ptrs(
    qualified_ptr_sink_fn_t ptr_cb,
    qualified_span_sink_fn_t span_cb,
    qualified_obj_sink_fn_t obj_cb,
    struct callback_sink_holder holder,
    const uint8_t *outer_non_stack,
    bool take_scoped
) {
    alignas(64) uint8_t backing[256];
    struct veriobjc_stack arena;
    veriobjc_stack_init(&arena, backing, sizeof(backing));
    VERIOBJC_SCOPED_STACK(&arena);

    uint8_t local_wire[16] = { 1u, 2u, 3u };
    uint8_t *heapless_scratch = (uint8_t *)veriobjc_stack_alloc(&arena, 32u);
    ScopedTempPacket *pkt = veriobjc_alloc_sealed(ScopedTempPacket, &arena);

    // 2a. Local stack array subobject `&local_wire[0]` via `(*ptr_cb)`
    if (ptr_cb) {
        (*ptr_cb)(&local_wire[0]);
    }

    // 2b. `vspan` view rooted in `veriobjc_stack_alloc`
    if (span_cb && heapless_scratch) {
        EscByteSpan view;
        vspan_init(&view, heapless_scratch, 32u);
        span_cb(view);
    }

    // 2c. Scoped `@sealed` object pointer
    if (obj_cb && pkt) {
        obj_cb(pkt);
    }

    // 2d. Branch/ternary-joined reference (`take_scoped ? heapless_scratch : outer_non_stack`)
    //     passed through a struct member function pointer `holder.ptr_cb`
    const uint8_t *joined = take_scoped ? heapless_scratch : outer_non_stack;
    if (holder.ptr_cb && joined) {
        holder.ptr_cb(joined);
    }
}

// 3. Expression indirect call `(flag ? cb_a : cb_b)(scoped_ptr)` (`<fn-ptr>` label fallback)
void escape_via_conditional_fn_ptr_expr(
    void (*cb_a)(uint32_t *),
    void (*cb_b)(uint32_t *),
    bool flag
) {
    uint32_t local_scalar = 7u;
    if (cb_a && cb_b) {
        (flag ? cb_a : cb_b)(&local_scalar);
    }
}
