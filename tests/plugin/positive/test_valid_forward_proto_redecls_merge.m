// Task 9.1.2a: Positive twin for split-polarity redecls effect/guarantee merge.
// Unannotated C forward prototypes paired with annotated definitions below (and
// annotated prototypes paired with unannotated definitions below) preserve the
// single annotated declaration's guarantees when no conflicting redecl exists.
#include "veriobjc_runtime.h"

static uint32_t pure_helper_defined_below(uint32_t x);
veriObjC(pure, nolatency) static uint32_t proto_annotated_helper(uint32_t x);

veriObjC(pure, nolatency)
uint32_t steady_pure_orchestrator(uint32_t seed) {
    return pure_helper_defined_below(seed) + proto_annotated_helper(seed);
}

veriObjC(pure, nolatency)
static uint32_t pure_helper_defined_below(uint32_t x) {
    return x + 7u;
}

static uint32_t proto_annotated_helper(uint32_t x) {
    return x * 3u;
}
