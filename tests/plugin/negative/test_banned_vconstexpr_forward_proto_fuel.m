// Task 9.1.2c (Red -> Green, case i): A fuel-exhausting vconstexpr function
// called through a forward prototype whose definition appears BELOW the call
// site MUST still be fuel-checked in the whole-TU HandleTranslationUnit pass
// and rejected with VOBJC-META-005 (position-independent fuel verdict).
#include "veriobjc_runtime.h"

static inline uint32_t forward_step_explosion(uint32_t n);

uint32_t trigger_forward_fuel_exhaustion(void) {
    return forward_step_explosion(1u);
}

vconstexpr uint32_t forward_step_explosion(uint32_t n) {
    return forward_step_explosion(n + 1u) + 1u;
}
