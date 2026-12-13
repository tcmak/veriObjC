// Task 7c.2 (§2.1, VOBJC-MEM-033 region-boundary guardrails):
//   1. Unclosed `veriObjC(steady_begin);` inside an `#include`d header fails
//      closed in that header's `FileID` (never leaks into the includer).
//   2. Stray `veriObjC(steady_end);` with no open region fails closed.
//   3. Nested `veriObjC(steady_begin);` inside an already-open region fails closed.
//   4. Unclosed `veriObjC(steady_begin);` at EOF of the main file fails closed.
#include "veriobjc_runtime.h"
#include "steady_region_unclosed_helper.h"

// 2. Stray `steady_end` in main FileID (proving header's unclosed `steady_begin` did NOT leak!)
veriObjC(steady_end);

// 3. Nested `steady_begin`
veriObjC(steady_begin);
veriObjC(steady_begin);
static uint32_t inner_fn(uint32_t x) {
    return included_header_steady_helper(x);
}
veriObjC(steady_end);

// 4. Unclosed `steady_begin` at main-file EOF
veriObjC(steady_begin);
static uint32_t trailing_unclosed_fn(uint32_t x) {
    return inner_fn(x);
}
