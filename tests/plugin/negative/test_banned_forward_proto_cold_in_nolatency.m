// Task 9.1.2a (Red -> Green): Forward-prototype @cold quarantine bypass test.
// An unannotated forward prototype above a @nolatency caller MUST NOT mask
// veriObjC(cold, effect_io) declared on the definition below (`effects = union` across redecls).
#include "veriobjc_runtime.h"

static uint32_t sneaky_forward_cold_drain(uint32_t val);

veriObjC(nolatency)
uint32_t steady_hot_calls_forward_cold(uint32_t x) {
    return sneaky_forward_cold_drain(x);
}

veriObjC(cold, effect_io)
static uint32_t sneaky_forward_cold_drain(uint32_t val) {
    return val + 1u;
}
