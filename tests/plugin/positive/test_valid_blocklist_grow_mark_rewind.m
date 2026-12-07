// test_valid_blocklist_grow_mark_rewind.m — Task 7e.1 Positive Plugin Test
#include "veriobjc_runtime.h"
#include <vstd/span.h>
#include <vstd/blocklist.h>

struct order_lvl {
    uint32_t price;
    uint32_t qty;
};

vblocklist_def(BookLevels8, struct order_lvl, 4, 2);
vspan_def(OrderLvlSpan, struct order_lvl);

veriObjC(nolatency)
uint32_t valid_blocklist_workflow(struct veriobjc_stack *arena) {
    BookLevels8 levels;
    if (vblocklist_init(&levels, arena) != VBLOCKLIST_OK) {
        return 0u;
    }

    struct order_lvl l0 = { 100u, 10u };
    struct order_lvl l1 = { 101u, 20u };
    (void)vblocklist_push(&levels, l0);
    (void)vblocklist_push(&levels, l1);

    vblocklist_mark_t m_outer = vblocklist_mark(&levels);

    struct order_lvl l2 = { 102u, 30u };
    struct order_lvl l3 = { 103u, 40u };
    struct order_lvl l4 = { 104u, 50u };
    (void)vblocklist_push(&levels, l2);
    (void)vblocklist_push(&levels, l3);
    (void)vblocklist_push(&levels, l4);

    // Valid element pointer & vspan view used BEFORE rewind
    struct order_lvl *first = vblocklist_at(&levels, 0u);
    OrderLvlSpan blk0;
    vspan_init(&blk0, vblocklist_block_data(&levels, 0u), vblocklist_block_len(&levels, 0u));
    uint32_t sum_before = (first ? first->qty : 0u) + (uint32_t)blk0.len;

    vblocklist_mark_t m_inner = vblocklist_mark(&levels);
    struct order_lvl l5 = { 105u, 60u };
    (void)vblocklist_push(&levels, l5);

    // Strict LIFO rewind: inner first, then outer
    (void)vblocklist_rewind(&levels, m_inner);
    (void)vblocklist_rewind(&levels, m_outer);

    // Re-acquiring a fresh pointer AFTER rewind is completely legal
    struct order_lvl *fresh = vblocklist_at(&levels, 1u);
    return sum_before + (fresh ? fresh->qty : 0u);
}
