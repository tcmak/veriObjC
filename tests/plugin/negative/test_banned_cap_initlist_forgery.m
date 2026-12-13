// Task 7c.2 (§2.1, VOBJC-MEM-032, LG-001 static half):
// Reject aggregate InitListExpr and nested ImplicitValueInitExpr construction
// of `objc_opaque_cap` boot capability types (`vcore_set`, `varena_cap`,
// `vmap_cap`) outside official `sys0/` runtime headers.
#include "veriobjc_runtime.h"
#include <sys0/mem.h>
#include <sys0/mmu.h>

struct user_cap_bundle {
    uint32_t  tag;
    vcore_set hidden_cap;
};

static vcore_set g_forged_global_cores = { { 0ULL, 0ULL, 0u, 0u } };

veriObjC(cold, effect_io)
uint32_t reject_all_opaque_cap_initlist_shapes(void) {
    // 1. Direct aggregate literal `{0}` / `{}` on all three capability types
    vcore_set  c1 = { { 0 } };
    varena_cap c2 = {};
    vmap_cap   c3 = (vmap_cap){};

    // 2. Array zero-initialization implicitly forging capability elements
    vcore_set cap_arr[2] = {};

    // 3. Enclosing struct initializer omitting capability field (`ImplicitValueInitExpr`)
    struct user_cap_bundle bundle = { .tag = 7u };

    return sys0_core_set_count(g_forged_global_cores)
         + sys0_core_set_count(c1)
         + (uint32_t)sys0_arena_cap_size(c2)
         + (uint32_t)sys0_map_cap_size(c3)
         + sys0_core_set_count(cap_arr[0])
         + sys0_core_set_count(bundle.hidden_cap);
}
