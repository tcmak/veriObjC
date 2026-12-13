// Negative Plugin Test (Task 7u.8.3 / VOBJC-MEM-036 / LG-013):
// Rejecting steady/non-init message sends and escapes on unwired veriobjc_alloc_sealed allocations:
//   1. Sending steady method directly on raw veriobjc_alloc_sealed variable without calling init
//   2. Ignoring bool return of `[owner initWithDep:]` before steady message send
//   3. Non-aborting `if (![owner initWithDep:])` guard fallthrough before steady send
//   4. Passing NULL literal into `@cold` collaborator initializer
//   5. Returning an unwired allocation from a `@cold` factory or passing through a noop `@cold` helper

#include "rt/dispatch.h"
#include "veriobjc_runtime.h"
#include <stdalign.h>
#include <stdbool.h>
#include <stdint.h>

veriObjC(sealed, final) __attribute__((objc_root_class))
@interface UnwiredFeedDep {
@private
    uint32_t seed;
}
- (void)initSeed:(uint32_t)s veriObjC(cold);
- (uint32_t)currentSeed veriObjC(pure, nolatency);
@end

@implementation UnwiredFeedDep
- (void)initSeed:(uint32_t)s veriObjC(cold) {
    self->seed = s;
}
- (uint32_t)currentSeed veriObjC(pure, nolatency) {
    return self->seed;
}
@end

veriObjC(sealed, final) __attribute__((objc_root_class))
@interface UnwiredStageOwner {
@private
    UnwiredFeedDep *dep;
}
- (bool)initWithDep:(UnwiredFeedDep *)d veriObjC(cold);
- (uint32_t)stepSteady veriObjC(pure, nolatency);
@end

@implementation UnwiredStageOwner
- (bool)initWithDep:(UnwiredFeedDep *)d veriObjC(cold) {
    if (!d) return false;
    self->dep = d;
    return true;
}
- (uint32_t)stepSteady veriObjC(pure, nolatency) {
    return [self->dep currentSeed] + 1u;
}
@end

// 1. Direct steady send on raw unwired allocation
veriObjC(cold)
uint32_t illegal_raw_alloc_steady_send(void) {
    alignas(64) uint8_t buf[256];
    struct veriobjc_stack arena;
    veriobjc_stack_init(&arena, buf, sizeof(buf));
    VERIOBJC_SCOPED_STACK(&arena);

    UnwiredStageOwner *raw_owner = veriobjc_alloc_sealed(UnwiredStageOwner, &arena);
    if (!raw_owner) return 0u;
    return [raw_owner stepSteady];
}

// 2. Unchecked `(void)[owner initWithDep:...]` before steady send
veriObjC(cold)
uint32_t illegal_unchecked_bool_init_send(void) {
    alignas(64) uint8_t buf[256];
    struct veriobjc_stack arena;
    veriobjc_stack_init(&arena, buf, sizeof(buf));
    VERIOBJC_SCOPED_STACK(&arena);

    UnwiredFeedDep *dep = veriobjc_alloc_sealed(UnwiredFeedDep, &arena);
    UnwiredStageOwner *unchecked_owner = veriobjc_alloc_sealed(UnwiredStageOwner, &arena);
    if (!dep || !unchecked_owner) return 0u;
    [dep initSeed:10u];
    (void)[unchecked_owner initWithDep:dep];
    return [unchecked_owner stepSteady];
}

// 3. Non-aborting `if (![owner initWithDep:...])` fallthrough before steady send
veriObjC(cold)
uint32_t illegal_fallthrough_init_guard_send(void) {
    alignas(64) uint8_t buf[256];
    struct veriobjc_stack arena;
    veriobjc_stack_init(&arena, buf, sizeof(buf));
    VERIOBJC_SCOPED_STACK(&arena);

    UnwiredFeedDep *dep = veriobjc_alloc_sealed(UnwiredFeedDep, &arena);
    UnwiredStageOwner *fallthrough_owner = veriobjc_alloc_sealed(UnwiredStageOwner, &arena);
    if (!dep || !fallthrough_owner) return 0u;
    [dep initSeed:10u];
    uint32_t failures = 0u;
    if (![fallthrough_owner initWithDep:dep]) {
        failures += 1u;
    }
    return failures + [fallthrough_owner stepSteady];
}

// 4. Passing NULL collaborator literal directly into @cold wiring initializer
veriObjC(cold)
uint32_t illegal_null_literal_init_arg(void) {
    alignas(64) uint8_t buf[256];
    struct veriobjc_stack arena;
    veriobjc_stack_init(&arena, buf, sizeof(buf));
    VERIOBJC_SCOPED_STACK(&arena);

    UnwiredStageOwner *null_arg_owner = veriobjc_alloc_sealed(UnwiredStageOwner, &arena);
    if (!null_arg_owner || ![null_arg_owner initWithDep:(UnwiredFeedDep *)0]) {
        return 0u;
    }
    return [null_arg_owner stepSteady];
}

// 5. Returning unwired allocation from @cold factory without calling initializer
veriObjC(cold)
UnwiredStageOwner *illegal_factory_return_unwired(struct veriobjc_stack *arena) {
    if (!arena) return (UnwiredStageOwner *)0;
    UnwiredStageOwner *leaked_unwired = veriobjc_alloc_sealed(UnwiredStageOwner, arena);
    return leaked_unwired;
}
