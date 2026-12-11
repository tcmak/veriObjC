// Task 9.1.2c (case iii, positive control paired structurally with
// test_banned_vconstexpr_forward_proto_fuel.m): identical forward-prototype +
// definition-below layout, with bounded recursion well within the compile-time
// fuel budget (MAX_STEPS = 4096, MAX_DEPTH = 64).
#include "veriobjc_runtime.h"

static inline uint32_t forward_bounded_countdown(uint32_t n);

uint32_t trigger_forward_bounded_eval(void) {
    return forward_bounded_countdown(16u);
}

vconstexpr uint32_t forward_bounded_countdown(uint32_t n) {
    if (n == 0u) {
        return 7u;
    }
    return forward_bounded_countdown(n - 1u) + 1u;
}
