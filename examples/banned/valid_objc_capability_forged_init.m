// valid_objc_capability_forged_init.m — Task 7a.2 Valid-ObjC Rejection Corpus
//
// Valid stock Objective-C (-Werror clean under clang-23), rejected by VeriObjC:
// calling `@cold @io` capability constructor `sys0_boot_reserve_arena` from a
// steady `@nolatency` context instead of boot quarantine.
//
// Expected: Stock Clang 23 PASS
//           VeriObjC Plugin FAIL (@cold function 'sys0_boot_reserve_arena' cannot be called from non-@cold function)

#include "veriobjc_runtime.h"
#include <sys0/mem.h>

static uint8_t g_steady_buf[128];

__attribute__((annotate("objc_nolatency")))
static size_t steady_illegal_reserve(void) {
    varena_cap cap = sys0_boot_reserve_arena(g_steady_buf, sizeof(g_steady_buf), SYS0_ARENA_FLAG_NONE);
    return sys0_arena_cap_size(cap);
}

int main(void) {
    return (int)steady_illegal_reserve();
}
