// valid_objc_capability_direct_access.m — Task 7a.2 Valid-ObjC Rejection Corpus
//
// Valid stock Objective-C (-Werror clean under clang-23), rejected by VeriObjC:
// reading `.payload_DoNotAccessDirectly` directly on an opaque boot capability
// (`vcore_set` / `varena_cap` / `vmap_cap`) bypasses the opaque seal contract.
//
// Expected: Stock Clang 23 PASS
//           VeriObjC Plugin FAIL (Direct vatomic payload access without linear acquire guard)

#include "veriobjc_runtime.h"
#include <sys0/mem.h>
#include <sys0/mmu.h>

__attribute__((annotate("objc_cold")))
static uint64_t illegal_inspect_cap_field(void) {
    vcore_set cs = sys0_boot_reserve_cores(0x01ULL, 0u);
    static uint8_t buf[64];
    varena_cap arena = sys0_boot_reserve_arena(buf, sizeof(buf), SYS0_ARENA_FLAG_NONE);
    vmap_cap mc = sys0_boot_map_from_arena(arena, SYS0_MAP_FLAG_READ);
    return cs.payload_DoNotAccessDirectly.mask + (uint64_t)mc.payload_DoNotAccessDirectly.size;
}

int main(void) {
    (void)illegal_inspect_cap_field;
    return 0;
}
