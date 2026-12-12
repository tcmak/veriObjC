// Task 7c.1 (§1.1 #6, Red -> Green): Calling through an unqualified
// function-pointer typedef or raw function pointer inside `veriObjC(nolatency)`
// or `veriObjC(pure)` code must be rejected outright with VOBJC-META-014
// (closes LG-002's unqualified indirect-call hole).
#include "veriobjc_runtime.h"

typedef uint32_t (*unqualified_hook_fn)(uint32_t x);

veriObjC(nolatency)
uint32_t steady_calls_unqualified_fn_ptr(unqualified_hook_fn hook, uint32_t v) {
    return hook(v);
}
