// Task 7c.1 (§1.1 #2, Red -> Green): Guarantee-direction subtyping test.
// A `veriObjC(nolatency)` function promises LESS than `fn_effect(pure, nolatency)`
// demands (`guarantees(F) = {nolatency} !>= {pure, nolatency} = guarantees(T)`),
// so conversion must fail closed with VOBJC-META-015.
#include "veriobjc_runtime.h"

typedef int32_t (*pure_pricer_fn_t)(int32_t px) veriObjC(fn_effect(pure, nolatency));

static int32_t g_mut_counter = 0;

veriObjC(nolatency)
static int32_t mutating_nolatency_pricer(int32_t px) {
    g_mut_counter += 1;
    return px + g_mut_counter;
}

int32_t reject_nolatency_as_pure_fn(int32_t px) {
    pure_pricer_fn_t fn = mutating_nolatency_pricer;
    return fn(px);
}
