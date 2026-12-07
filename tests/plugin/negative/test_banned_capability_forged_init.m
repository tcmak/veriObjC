// EXPECTED_DIAGNOSTIC: VeriObjC Violation: @cold function 'sys0_boot_reserve_arena' cannot be called from non-@cold function
#include "veriobjc_runtime.h"
#include <sys0/mem.h>

static uint8_t g_steady_buf[256];

veriObjC(nolatency)
varena_cap illegal_forge_cap_in_steady(void) {
    // ERROR: Capability constructors are @cold @io boot-only; steady paths cannot produce capabilities
    return sys0_boot_reserve_arena(g_steady_buf, sizeof(g_steady_buf), SYS0_ARENA_FLAG_NONE);
}
