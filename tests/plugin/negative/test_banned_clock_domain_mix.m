// EXPECTED_DIAGNOSTIC: incompatible
// Cross-domain type mixing: passing vticks where vns is expected.
// This is a C-level type error (struct incompatibility), not a plugin check.
// The test validates that vticks and vns are truly distinct types.
#include "veriobjc_runtime.h"
#include <sys0/time.h>

static vns wrong_domain(void) {
    vticks t = { .raw = 42ULL };
    // ERROR: vticks is not vns — struct type mismatch
    return vns_add(t, t);
}
