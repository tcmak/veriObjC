// test_banned_blocklist_rewind_past_newer_mark.m — Task 7e.1 Negative Plugin Test
// Marks on vblocklist obey strict nested LIFO discipline: rewinding an outer mark
// while a newer inner mark is still active fails closed at compile time.
#include "veriobjc_runtime.h"
#include <vstd/blocklist.h>

struct op_node {
    uint32_t code;
};

vblocklist_def(OpTapeBlocks, struct op_node, 4, 4);

void illegal_non_lifo_rewind(struct veriobjc_stack *arena) {
    OpTapeBlocks tape;
    (void)vblocklist_init(&tape, arena);

    vblocklist_mark_t m_outer = vblocklist_mark(&tape);
    struct op_node a = { 1u };
    (void)vblocklist_push(&tape, a);

    vblocklist_mark_t m_inner = vblocklist_mark(&tape);
    struct op_node b = { 2u };
    (void)vblocklist_push(&tape, b);
    (void)m_inner;

    // ERROR: rewinds m_outer past newer un-rewound mark m_inner!
    (void)vblocklist_rewind(&tape, m_outer);
}
