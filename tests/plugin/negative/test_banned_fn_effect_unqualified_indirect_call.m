// Task 7c.1 (§1.1 #6, Red -> Green): Calling through an unqualified
// function-pointer typedef or raw function pointer inside `veriObjC(nolatency)`
// or `veriObjC(pure)` code must be rejected outright with VOBJC-META-014
// (closes LG-002's unqualified indirect-call hole).
#include "veriobjc_runtime.h"

typedef uint32_t (*unqualified_hook_fn)(uint32_t x);
typedef uint32_t (*fn_only_nolatency_t)(uint32_t x) veriObjC(fn_effect(nolatency));
typedef uint32_t (*fn_only_io_perm_t)(uint32_t x) veriObjC(fn_effect(effect_io));
typedef uint32_t (*fn_pure_with_fence_t)(uint32_t x) veriObjC(fn_effect(pure, effect_fence));
typedef uint32_t (*fn_cold_only_t)(uint32_t x) veriObjC(fn_effect(cold));
typedef uint32_t (*fn_shared_retain_t)(uint32_t x) veriObjC(fn_effect(effect_shared_retain));
typedef uint32_t (*fn_blocking_perm_t)(uint32_t x) veriObjC(fn_effect(nolatency, effect_blocking));
typedef uint32_t (*fn_alloc_perm_t)(uint32_t x) veriObjC(fn_effect(nolatency, effect_alloc));

veriObjC(nolatency)
uint32_t steady_calls_unqualified_fn_ptr(unqualified_hook_fn hook, uint32_t v) {
    return hook(v);
}

veriObjC(pure)
uint32_t pure_calls_deref_and_cast_unqualified(unqualified_hook_fn hook, void *raw_fn, uint32_t v) {
    return (*hook)(v) + ((unqualified_hook_fn)raw_fn)(v);
}

veriObjC(pure)
uint32_t pure_calls_nolatency_without_pure_guarantee(fn_only_nolatency_t hook, uint32_t v) {
    return hook(v);
}

veriObjC(nolatency)
uint32_t steady_calls_io_without_nolatency_guarantee(fn_only_io_perm_t hook, uint32_t v) {
    return hook(v);
}

veriObjC(pure)
uint32_t pure_calls_effectful_fence_ptr(fn_pure_with_fence_t hook, uint32_t v) {
    return hook(v);
}

veriObjC(pure, cold)
uint32_t pure_cold_calls_cold_perm_ptr(fn_cold_only_t hook, uint32_t v) {
    return hook(v);
}

uint32_t non_cold_calls_cold_fn_ptr(fn_cold_only_t hook, uint32_t v) {
    return hook(v);
}

uint32_t non_cold_calls_shared_retain_fn_ptr(fn_shared_retain_t hook, uint32_t v) {
    return hook(v);
}

veriObjC(nolatency)
uint32_t steady_calls_blocking_fn_ptr(fn_blocking_perm_t hook, uint32_t v) {
    return hook(v);
}

veriObjC(nolatency)
uint32_t steady_calls_alloc_fn_ptr(fn_alloc_perm_t hook, uint32_t v) {
    return hook(v);
}
