// Ban Corpus Twin (Task 7c.2 — VOBJC-MEM-033, LG-004 steady-region delta):
// Unlike `valid_objc_pipeline_cold_drain_in_steady.m` (which marks the caller
// explicitly with `veriObjC(nolatency)`), `corpus_unannotated_steady_step`
// below carries NO per-function annotation at all — outside a steady region,
// calling an `@io`/`@blocking` routine from an unannotated function compiles
// cleanly; inside `veriObjC(steady_begin)` / `veriObjC(steady_end)` it is
// rejected by VOBJC-MEM-033.
#include "veriobjc_runtime.h"

veriObjC(effect_io, effect_blocking)
static uint32_t corpus_os_poll_socket_io(uint32_t seed) {
    return seed + 100u;
}

veriObjC(steady_begin);

uint32_t corpus_unannotated_steady_step(uint32_t tick) {
    return corpus_os_poll_socket_io(tick);
}

veriObjC(steady_end);
