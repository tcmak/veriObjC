// EXPECTED_DIAGNOSTIC: VeriObjC Violation: Direct vatomic payload access without linear acquire guard
#include "veriobjc_runtime.h"
#include <sys0/mem.h>
#include <sys0/mmu.h>

uint64_t read_core_mask_directly(vcore_set cs) {
    return cs.payload_DoNotAccessDirectly.mask;
}

void *read_arena_base_directly(const varena_cap *cap) {
    return cap->payload_DoNotAccessDirectly.base;
}

size_t read_map_size_directly(vmap_cap mc) {
    return mc.payload_DoNotAccessDirectly.size;
}
