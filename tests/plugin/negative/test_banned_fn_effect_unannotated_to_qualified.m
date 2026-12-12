// Task 7c.1 (§1.1 #3, Red -> Green): Fail-closed unannotated conversion test.
// An unannotated function (unknown effects, zero guarantees) OR an unqualified
// function-pointer variable converted to ANY qualified `veriObjC(fn_effect(...))`
// type — even a permissive `fn_effect(cold, effect_io, effect_blocking)` — must
// be rejected with VOBJC-META-015.
#include "veriobjc_runtime.h"

typedef void (*permissive_cold_cb_t)(void *ctx)
    veriObjC(fn_effect(cold, effect_io, effect_blocking));

static void unannotated_mystery_cb(void *ctx) {
    (void)ctx;
}

veriObjC(cold, effect_io, effect_blocking)
void reject_unannotated_into_qualified_cb(void (*raw_unqualified)(void *)) {
    permissive_cold_cb_t a = unannotated_mystery_cb;
    permissive_cold_cb_t b = raw_unqualified;
    (void)a;
    (void)b;
}
