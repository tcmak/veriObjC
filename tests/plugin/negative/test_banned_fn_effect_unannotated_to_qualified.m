// Task 7c.1 (§1.1 #3, Red -> Green): Fail-closed unannotated conversion test.
// An unannotated function (unknown effects, zero guarantees) OR an unqualified
// function-pointer variable converted to ANY qualified `veriObjC(fn_effect(...))`
// type — even a permissive `fn_effect(cold, effect_io, effect_blocking)` — must
// be rejected with VOBJC-META-015.
#include "veriobjc_runtime.h"

typedef void (*permissive_cold_cb_t)(void *ctx)
    veriObjC(fn_effect(cold, effect_io, effect_blocking));
typedef void *(*steady_alloc_probe_fn_t)(size_t n)
    veriObjC(fn_effect(nolatency));
typedef int (*steady_sleep_probe_fn_t)(unsigned int usec)
    veriObjC(fn_effect(nolatency));
typedef void (*steady_retain_probe_fn_t)(void *obj)
    veriObjC(fn_effect(nolatency));

extern void *malloc(size_t size);
extern int usleep(unsigned int usec);
extern void veriobjc_shared_retain(void *obj);

static void unannotated_mystery_cb(void *ctx) {
    (void)ctx;
}

veriObjC(cold, effect_io, effect_blocking)
void reject_unannotated_into_qualified_cb(void (*raw_unqualified)(void *)) {
    permissive_cold_cb_t a = unannotated_mystery_cb;
    permissive_cold_cb_t b = raw_unqualified;
    steady_alloc_probe_fn_t  c = malloc;
    steady_sleep_probe_fn_t  d = usleep;
    steady_retain_probe_fn_t e = veriobjc_shared_retain;
    (void)a;
    (void)b;
    (void)c;
    (void)d;
    (void)e;
}
