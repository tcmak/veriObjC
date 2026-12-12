// Task 7c.1 (§1.1 #4, #5, #8): Positive split-polarity subtyping & call tests
// for `veriObjC(fn_effect(...))` function-pointer types:
//   - Contravariant guarantees: `veriObjC(pure, nolatency)` and `veriObjC(pure)`
//     (`pure => nolatency`) convert to `fn_effect(nolatency)`.
//   - Covariant permissions: `veriObjC(nolatency)` and `veriObjC(pure, nolatency)`
//     convert to `fn_effect(cold, effect_io, effect_blocking)`.
//   - Pointer-to-pointer conversions, struct designated initializers, ternaries
//     with NULL, return values, ObjC method parameters, and indirect calls in
//     `@pure` / `@nolatency` / `@cold` contexts.
#include "veriobjc_runtime.h"
#include "rt/dispatch.h"

typedef int32_t (*fn_pure_t)(int32_t x)
    veriObjC(fn_effect(pure, nolatency));
typedef int32_t (*fn_nolatency_t)(int32_t x)
    veriObjC(fn_effect(nolatency));
typedef int32_t (*fn_cold_io_t)(int32_t x)
    veriObjC(fn_effect(cold, effect_io));
typedef int32_t (*fn_cold_blocking_t)(int32_t x)
    veriObjC(fn_effect(cold, effect_io, effect_blocking));

struct fn_holder_box {
    fn_nolatency_t     steady_cb;
    fn_cold_blocking_t cold_cb;
};

veriObjC(pure, nolatency)
static int32_t pure_both_impl(int32_t x) {
    return x + 10;
}

veriObjC(pure)
static int32_t pure_only_impl(int32_t x) {
    return x * 2;
}

static int32_t g_steady_seq = 0;

veriObjC(nolatency)
static int32_t steady_mut_impl(int32_t x) {
    g_steady_seq += 1;
    return x + g_steady_seq;
}

veriObjC(cold, effect_io)
static int32_t cold_io_impl(int32_t x) {
    return x - 1;
}

__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface FnEffectDispatcher {
@private
    fn_nolatency_t active_cb;
}
- (void)bindCallback:(fn_nolatency_t)cb veriObjC(cold);
- (int32_t)evalSteady:(int32_t)v veriObjC(nolatency);
@end

@implementation FnEffectDispatcher
- (void)bindCallback:(fn_nolatency_t)cb veriObjC(cold) {
    self->active_cb = cb;
}

- (int32_t)evalSteady:(int32_t)v veriObjC(nolatency) {
    fn_nolatency_t fn = self->active_cb;
    return fn ? fn(v) : 0;
}
@end

veriObjC(pure, nolatency)
int32_t call_pure_fn_ptr(fn_pure_t f, int32_t v) {
    return f(v);
}

veriObjC(nolatency)
int32_t call_steady_fn_ptr(fn_nolatency_t f, int32_t v) {
    return f(v);
}

veriObjC(pure, nolatency)
static fn_nolatency_t select_steady_fn_from_pure(bool use_first) {
    return use_first ? pure_both_impl : pure_only_impl;
}

veriObjC(cold, effect_io, effect_blocking)
int32_t run_valid_fn_effect_subtyping_demo(bool flag) {
    // 1. Guarantee contravariance: pure -> nolatency
    fn_pure_t p0 = pure_both_impl;
    fn_pure_t p1 = pure_only_impl;
    fn_nolatency_t nl0 = p0;
    fn_nolatency_t nl1 = pure_only_impl;
    fn_nolatency_t nl2 = select_steady_fn_from_pure(flag);

    // 2. Permission covariance: nolatency / pure / cold+io -> cold+io+blocking
    fn_cold_io_t cio = cold_io_impl;
    fn_cold_blocking_t cb_from_pure   = p1;
    fn_cold_blocking_t cb_from_steady = steady_mut_impl;
    fn_cold_blocking_t cb_from_cio    = cio;
    fn_cold_blocking_t cb_nullable    = flag ? cb_from_steady : (fn_cold_blocking_t)NULL;

    struct fn_holder_box box = {
        .steady_cb = pure_both_impl,
        .cold_cb   = steady_mut_impl
    };

    alignas(64) uint8_t backing[128];
    struct veriobjc_stack arena;
    veriobjc_stack_init(&arena, backing, sizeof(backing));
    VERIOBJC_SCOPED_STACK(&arena);
    FnEffectDispatcher *disp = veriobjc_alloc_sealed(FnEffectDispatcher, &arena);
    if (!disp) {
        return -1;
    }
    [disp bindCallback:nl0];

    int32_t acc = call_pure_fn_ptr(p0, 5)
                + call_steady_fn_ptr(nl1, 3)
                + call_steady_fn_ptr(nl2, 4)
                + [disp evalSteady:7]
                + box.steady_cb(1)
                + box.cold_cb(2)
                + cb_from_pure(2)
                + cb_from_cio(5)
                + (cb_nullable ? cb_nullable(1) : 0);
    return acc;
}
