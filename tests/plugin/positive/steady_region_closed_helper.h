#pragma once
#include "veriobjc_runtime.h"

// Closed steady region inside an `#include`d header: verifies per-`FileID`
// steady region tracking composes cleanly across `#include`s without leaking
// into `@cold` functions before or after the `#include` in the parent file.
veriObjC(steady_begin);

static inline uint32_t header_gated_scale_price(uint32_t px) {
    static const uint32_t kMultipliers[4] = { 1u, 2u, 4u, 8u };
    return px * kMultipliers[px & 3u];
}

veriObjC(steady_end);
