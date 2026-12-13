// Task 7c.2 (§2.1, VOBJC-MEM-033, LG-004):
// Reject any function or Objective-C method defined inside a
// `veriObjC(steady_begin)` / `veriObjC(steady_end)` region that declares or
// transitively invokes `@cold`, `@io`, `@blocking`, `@alloc`, `@shared-retain`,
// or an unannotated bodyless `extern` function (including via `@sealed`
// Objective-C message dispatch).
#include "veriobjc_runtime.h"
#include <rt/dispatch.h>

extern uint32_t opaque_unannotated_os_probe(uint32_t arg);

veriObjC(cold)
static uint32_t outside_direct_cold_stage(uint32_t v) {
    return v + 5u;
}

veriObjC(effect_blocking)
static uint32_t outside_blocking_stage(uint32_t v) {
    return v + 10u;
}

veriObjC(nolatency, effect_io)
static uint32_t outside_io_mmio_doorbell(uint32_t v) {
    return v ^ 0xFFu;
}

static uint32_t unannotated_mid_helper_calling_blocking(uint32_t v) {
    return outside_blocking_stage(v);
}

__attribute__((objc_root_class))
veriObjC(sealed)
@interface SteadyGateNode {
@public
    uint32_t bias;
}
- (uint32_t)stepVal:(uint32_t)v;
- (uint32_t)doorbellIo:(uint32_t)v veriObjC(effect_io);
- (void)reconfigureCold:(uint32_t)b veriObjC(cold);
@end

__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface BodylessExternGateNode {
@public
    uint32_t tag;
}
- (uint32_t)opaqueStep:(uint32_t)v;
@end

veriObjC(sealed, final)
@interface IoLeafGateNode : SteadyGateNode
- (uint32_t)stepVal:(uint32_t)v;
@end

@implementation SteadyGateNode
- (uint32_t)stepVal:(uint32_t)v {
    return v + self->bias;
}
- (uint32_t)doorbellIo:(uint32_t)v veriObjC(effect_io) {
    return outside_io_mmio_doorbell(v);
}

veriObjC(steady_begin);
// 1. `@cold` ObjC method defined directly inside an `@implementation` steady sub-region
- (void)reconfigureCold:(uint32_t)b veriObjC(cold) {
    self->bias = b;
}
veriObjC(steady_end);
@end

@implementation IoLeafGateNode
- (uint32_t)stepVal:(uint32_t)v {
    return outside_io_mmio_doorbell(v + self->bias);
}
@end

veriObjC(steady_begin);

// 2. Function declaring `@cold @io @blocking` directly inside steady region
veriObjC(cold, effect_io, effect_blocking)
uint32_t steady_region_explicit_cold_def(uint32_t x) {
    return x + 1u;
}

// 3. Unannotated function transitively calling `@blocking` through an unannotated helper
uint32_t steady_region_transitive_cold_call(uint32_t x) {
    return unannotated_mid_helper_calling_blocking(x);
}

// 4. Unannotated function calling an `@io` routine inside steady region
uint32_t steady_region_transitive_io_call(uint32_t x) {
    return outside_io_mmio_doorbell(x);
}

// 5. Unannotated function calling an unannotated bodyless `extern` C function
uint32_t steady_region_unannotated_extern_call(uint32_t x) {
    return opaque_unannotated_os_probe(x);
}

// 6. Unannotated function sending `@sealed` messages to transitive `@io`, declared `@io`,
//    bodyless `@interface`, and direct `@cold` C function
uint32_t steady_region_sealed_io_dispatch(
    SteadyGateNode *node,
    BodylessExternGateNode *ext_node,
    uint32_t x
) {
    uint32_t a = node ? ([node stepVal:x] + [node doorbellIo:x]) : 0u;
    uint32_t b = ext_node ? [ext_node opaqueStep:x] : 0u;
    return a + b + outside_direct_cold_stage(x);
}

veriObjC(steady_end);
