#pragma once
#include "veriobjc_runtime.h"

// Intentionally unclosed `steady_begin` inside an `#include`d header:
// must fail closed in THIS `FileID` at end-of-file rather than leaking into
// the including translation unit.
veriObjC(steady_begin);

static inline uint32_t included_header_steady_helper(uint32_t x) {
    return x + 1u;
}
