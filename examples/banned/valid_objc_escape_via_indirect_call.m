// Ban Corpus Twin (Task 7f.5 / 7f.6 #4 — VOBJC-MEM-034):
// Passing a `VERIOBJC_SCOPED_STACK` data-stack reference into an indirect
// function-pointer call (which can stash the pointer into a global outliving
// the single-store scope reset) compiles `-Werror` clean under stock Clang 23,
// but is statically rejected by VeriObjC's CFG escape analysis.
#include "veriobjc_runtime.h"

typedef void (*corpus_stash_cb_t)(uint32_t *ptr);

static uint32_t *g_corpus_escaped_ptr = (uint32_t *)0;

static void corpus_stash_target(uint32_t *ptr) {
    g_corpus_escaped_ptr = ptr;
}

uint32_t corpus_leak_scoped_ref_through_fn_ptr(void) {
    uint8_t backing[128] veriObjC(aligned(64));
    struct veriobjc_stack arena;
    veriobjc_stack_init(&arena, backing, sizeof(backing));
    corpus_stash_cb_t cb = corpus_stash_target;
    {
        VERIOBJC_SCOPED_STACK(&arena);
        uint32_t *slot = (uint32_t *)veriobjc_stack_alloc(&arena, sizeof(uint32_t));
        if (slot) {
            *slot = 99u;
            cb(slot);
        }
    }
    return g_corpus_escaped_ptr ? 1u : 0u;
}
