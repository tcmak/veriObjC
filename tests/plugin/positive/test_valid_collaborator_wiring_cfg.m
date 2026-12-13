// Positive Plugin Test (Task 7u.8.3 / VOBJC-MEM-036 / LG-013):
// Syntactic/CFG collaborator wiring definite-assignment & dominating initializer guards:
//   - bool, vresult, pointer-returning, and void @cold initializers
//   - Error return exemptions (return false, vresult_err, return NULL)
//   - Optional `_Nullable` @private collaborator ivar allowed to remain NULL
//   - Zero defensive per-method NULL guards needed on proven non-null collaborators

#include "rt/dispatch.h"
#include "veriobjc_runtime.h"
#include "vstd/result.h"
#include <stdalign.h>
#include <stdbool.h>
#include <stdint.h>

vresult_def(CollabBootRes, uint32_t, uint32_t);

veriObjC(sealed, final) __attribute__((objc_root_class))
@interface ValidSourceCollaborator {
@private
    uint32_t base_val;
}
- (void)initVal:(uint32_t)v veriObjC(cold);
- (uint32_t)sample veriObjC(pure, nolatency);
@end

@implementation ValidSourceCollaborator
- (void)initVal:(uint32_t)v veriObjC(cold) {
    self->base_val = v;
}
- (uint32_t)sample veriObjC(pure, nolatency) {
    return self->base_val;
}
@end

veriObjC(sealed, final) __attribute__((objc_root_class))
@interface ValidOptionalObserver {
@private
    uint32_t scale;
}
- (void)initScale:(uint32_t)s veriObjC(cold);
- (uint32_t)adjust:(uint32_t)v veriObjC(pure, nolatency);
@end

@implementation ValidOptionalObserver
- (void)initScale:(uint32_t)s veriObjC(cold) {
    self->scale = s;
}
- (uint32_t)adjust:(uint32_t)v veriObjC(pure, nolatency) {
    return v + self->scale;
}
@end

// 1. bool initializer + optional `_Nullable` collaborator ivar
veriObjC(sealed, final) __attribute__((objc_root_class))
@interface ValidBoolWiredNode {
@private
    ValidSourceCollaborator           *source;
    ValidOptionalObserver * _Nullable  opt_observer;
}
- (bool)initWithSource:(ValidSourceCollaborator *)src
              observer:(ValidOptionalObserver * _Nullable)obs veriObjC(cold);
- (uint32_t)evalSteady veriObjC(pure, nolatency);
@end

@implementation ValidBoolWiredNode
- (bool)initWithSource:(ValidSourceCollaborator *)src
              observer:(ValidOptionalObserver * _Nullable)obs veriObjC(cold) {
    if (!src) {
        self->source = (ValidSourceCollaborator *)0;
        return false;
    }
    self->source = src;
    self->opt_observer = obs;
    return true;
}
veriObjC(steady_begin);
- (uint32_t)evalSteady veriObjC(pure, nolatency) {
    // Zero NULL guard needed on `self->source`! Optional `_Nullable` ivar unwrapped into non-null witness.
    uint32_t v = [self->source sample];
    if (self->opt_observer) {
        ValidOptionalObserver *obs = self->opt_observer;
        v = [obs adjust:v];
    }
    return v;
}
veriObjC(steady_end);
@end

// 2. vresult initializer
veriObjC(sealed, final) __attribute__((objc_root_class))
@interface ValidVResultWiredNode {
@private
    ValidSourceCollaborator *source;
}
- (CollabBootRes)bootWithSource:(ValidSourceCollaborator *)src veriObjC(cold);
- (uint32_t)readSteady veriObjC(pure, nolatency);
@end

@implementation ValidVResultWiredNode
- (CollabBootRes)bootWithSource:(ValidSourceCollaborator *)src veriObjC(cold) {
    if (!src) {
        return vresult_err(CollabBootRes, 1u);
    }
    self->source = src;
    return vresult_ok(CollabBootRes, 1u);
}
veriObjC(steady_begin);
- (uint32_t)readSteady veriObjC(pure, nolatency) {
    return [self->source sample] + 2u;
}
veriObjC(steady_end);
@end

// 3. Pointer-returning initializer (`return self` / `return NULL`)
veriObjC(sealed, final) __attribute__((objc_root_class))
@interface ValidPtrInitWiredNode {
@private
    ValidSourceCollaborator *source;
}
- (ValidPtrInitWiredNode *)initReturningSelf:(ValidSourceCollaborator *)src veriObjC(cold);
- (uint32_t)readPtrSteady veriObjC(pure, nolatency);
@end

@implementation ValidPtrInitWiredNode
- (ValidPtrInitWiredNode *)initReturningSelf:(ValidSourceCollaborator *)src veriObjC(cold) {
    if (!src) {
        return (ValidPtrInitWiredNode *)0;
    }
    self->source = src;
    return self;
}
- (uint32_t)readPtrSteady veriObjC(pure, nolatency) {
    return [self->source sample] + 4u;
}
@end

veriObjC(cold)
ValidBoolWiredNode *valid_factory_create_wired_node(
    struct veriobjc_stack *arena,
    ValidSourceCollaborator *src
) {
    if (!arena || !src) return (ValidBoolWiredNode *)0;
    ValidBoolWiredNode *node = veriobjc_alloc_sealed(ValidBoolWiredNode, arena);
    if (!node || ![node initWithSource:src observer:(ValidOptionalObserver *)0]) {
        return (ValidBoolWiredNode *)0;
    }
    return node;
}

veriObjC(cold)
uint32_t run_valid_collaborator_wiring_probe(void) {
    alignas(64) uint8_t buf[512];
    struct veriobjc_stack arena;
    veriobjc_stack_init(&arena, buf, sizeof(buf));
    VERIOBJC_SCOPED_STACK(&arena);

    ValidSourceCollaborator *src = veriobjc_alloc_sealed(ValidSourceCollaborator, &arena);
    ValidVResultWiredNode *vres_node = veriobjc_alloc_sealed(ValidVResultWiredNode, &arena);
    ValidPtrInitWiredNode *ptr_node = veriobjc_alloc_sealed(ValidPtrInitWiredNode, &arena);
    if (!src || !vres_node || !ptr_node) return 0u;
    [src initVal:20u];

    ValidBoolWiredNode *bool_node = valid_factory_create_wired_node(&arena, src);
    if (!bool_node) return 0u;

    CollabBootRes bres = [vres_node bootWithSource:src];
    if (!vresult_is_ok(bres)) return 0u;
    (void)vresult_unwrap_checked(bres);

    if (![ptr_node initReturningSelf:src]) return 0u;

    return [bool_node evalSteady] + [vres_node readSteady] + [ptr_node readPtrSteady];
}
