// Ban Corpus Twin (Task 7c.2 — VOBJC-MEM-032, LG-001 static half):
// Forging an opaque boot capability (`vcore_set` / `varena_cap` / `vmap_cap`)
// via C23 aggregate initialization (`{0}` / `{}`) compiles `-Werror` clean
// under stock Clang 23, but is statically rejected by VeriObjC outside `sys0/`.
#include "veriobjc_runtime.h"
#include <sys0/mem.h>

uint32_t corpus_forge_core_set_via_initlist(void) {
    vcore_set forged = { { 0ULL, 0ULL, 0u, 0u } };
    return sys0_core_set_count(forged);
}
