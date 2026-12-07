// Valid stock Objective-C (Task 7f.3 — VOBJC-META-013 Dual-Direction Ban Corpus):
// Compiles cleanly under stock Clang 23 (-Werror), but rejected by VeriObjCPlugin
// because user code bypasses canonical `veriObjC(...)` via raw `annotate("objc_*")`
// and private `_VERIOBJC_*` runtime plumbing.

#include "veriobjc_runtime.h"

__attribute__((annotate("objc_nolatency")))
uint32_t corpus_raw_annotate_bypass(uint32_t v) {
    return v + 1u;
}

_VERIOBJC_ATTR_cold
void corpus_private_plumbing_bypass(void) {}
