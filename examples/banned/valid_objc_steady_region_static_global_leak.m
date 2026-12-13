// Ban Corpus Twin (Task 7c.2 — VOBJC-MEM-033, LG-004 mutable static leak):
// Declaring a non-capability mutable `static` global inside a
// `veriObjC(steady_begin)` / `veriObjC(steady_end)` region compiles `-Werror`
// clean under stock Clang 23, but is rejected by VeriObjC's phase barrier.
#include "veriobjc_runtime.h"

veriObjC(steady_begin);

static uint64_t g_corpus_hidden_steady_state = 0ULL;

uint64_t corpus_steady_accumulate_hidden_global(uint64_t qty) {
    g_corpus_hidden_steady_state += qty;
    return g_corpus_hidden_steady_state;
}

veriObjC(steady_end);
