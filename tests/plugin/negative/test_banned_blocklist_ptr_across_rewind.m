// test_banned_blocklist_ptr_across_rewind.m — Task 7e.1 Negative Plugin Test
// Verifies BOTH raw element pointers AND vspan views sliced off a vblocklist
// are invalidated across vblocklist_rewind!
#include "veriobjc_runtime.h"
#include <vstd/span.h>
#include <vstd/blocklist.h>

struct quote_node {
    uint32_t bid;
    uint32_t ask;
};

vblocklist_def(QuoteBlocks, struct quote_node, 4, 2);
vspan_def(QuoteSpan, struct quote_node);

uint32_t illegal_use_elem_ptr_after_rewind(struct veriobjc_stack *arena) {
    QuoteBlocks bl;
    (void)vblocklist_init(&bl, arena);
    vblocklist_mark_t m = vblocklist_mark(&bl);

    struct quote_node q = { 100u, 101u };
    (void)vblocklist_push(&bl, q);
    struct quote_node *held_ptr = vblocklist_at(&bl, 0u);

    (void)vblocklist_rewind(&bl, m);
    return held_ptr->bid; // ERROR: Dangling vblocklist pointer used after vblocklist_rewind
}

uint32_t illegal_use_vspan_view_after_rewind(struct veriobjc_stack *arena) {
    QuoteBlocks bl;
    (void)vblocklist_init(&bl, arena);
    vblocklist_mark_t m = vblocklist_mark(&bl);

    struct quote_node q = { 200u, 201u };
    (void)vblocklist_push(&bl, q);
    QuoteSpan held_span;
    vspan_init(&held_span, vblocklist_block_data(&bl, 0u), vblocklist_block_len(&bl, 0u));

    (void)vblocklist_rewind(&bl, m);
    struct quote_node *from_span = vspan_at(&held_span, 0u); // ERROR: view invalidated across rewind
    return from_span ? from_span->ask : 0u;
}
