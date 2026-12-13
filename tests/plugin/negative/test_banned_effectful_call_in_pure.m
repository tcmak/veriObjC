// EXPECTED_DIAGNOSTIC: VeriObjC Violation: Effectful call
#include "veriobjc_runtime.h"

veriObjC(effect_io)
static void emit_pure_violation_log(int32_t code) {
    (void)code;
}

typedef void (* veriObjC(fn_effect(effect_fence)) fence_cb_fn)(void);

veriObjC(pure)
int32_t illegal_direct_effect_in_pure(int32_t x) {
    emit_pure_violation_log(x);
    return x + 1;
}

veriObjC(pure)
int32_t illegal_indirect_effect_in_pure(fence_cb_fn cb, int32_t x) {
    if (cb) {
        cb();
    }
    return x;
}
