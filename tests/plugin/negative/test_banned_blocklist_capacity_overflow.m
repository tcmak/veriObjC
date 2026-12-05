// test_banned_blocklist_capacity_overflow.m — Task 7e.1 Negative Plugin Test
#include "veriobjc_runtime.h"
#include <vstd/blocklist.h>

struct tick_slot {
    uint32_t px;
};

// Total static capacity = BlockCap (2) * MaxBlocks (2) = 4 elements
vblocklist_def(TinyBlocks4, struct tick_slot, 2, 2);

void illegal_overflow_blocklist(struct veriobjc_stack *arena) {
    TinyBlocks4 bl;
    (void)vblocklist_init(&bl, arena);
    struct tick_slot s = { 42u };
    (void)vblocklist_push(&bl, s);
    (void)vblocklist_push(&bl, s);
    (void)vblocklist_push(&bl, s);
    (void)vblocklist_push(&bl, s);
    (void)vblocklist_push(&bl, s); // 5th push exceeds 2 * 2 = 4!
}
