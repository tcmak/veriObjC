// Task 7c.2 (§2.1, VOBJC-MEM-033 + 7c.1 composition):
// An unannotated function defined inside `veriObjC(steady_begin)` /
// `veriObjC(steady_end)` calling through a `@blocking` / `@io` qualified
// `veriObjC(fn_effect(...))` kit typedef (`vbatch_cold_wait_fn`) or an
// unqualified function-pointer typedef must be rejected fail-closed.
#include "veriobjc_runtime.h"
#include <vstd/batch.h>

typedef uint32_t (*unqualified_step_cb_t)(uint32_t x);
typedef void (*blocking_wait_step_cb_t)(void *ctx)
    veriObjC(fn_effect(effect_io, effect_blocking));
typedef uint32_t (*io_only_step_cb_t)(uint32_t x)
    veriObjC(fn_effect(nolatency, effect_io));

veriObjC(steady_begin);

void steady_region_calls_kit_blocking_wait_ptr(blocking_wait_step_cb_t wait_cb, void *ctx) {
    if (wait_cb) {
        wait_cb(ctx);
    }
}

uint32_t steady_region_calls_io_qualified_ptr(io_only_step_cb_t io_cb, uint32_t v) {
    return io_cb ? io_cb(v) : 0u;
}

uint32_t steady_region_calls_unqualified_ptr(unqualified_step_cb_t raw_cb, uint32_t v) {
    return raw_cb ? raw_cb(v) : 0u;
}

veriObjC(steady_end);
