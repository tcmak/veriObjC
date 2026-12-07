// blocklist_mark_rewind.m — Task 7e.1 Positive Example (<vstd/blocklist.h>)
// Demonstrates segmented, relocation-free growable storage over veriobjc_stack
// with pointer survival across block growth and O(1) nested LIFO mark/rewind.

#include "veriobjc_runtime.h"
#include <vstd/span.h>
#include <vstd/blocklist.h>

struct book_quote {
    uint64_t order_id;
    uint32_t price_ticks;
    uint32_t qty_lots;
};

vblocklist_def(QuoteBlocklist16, struct book_quote, 4, 4);
vspan_def(BookQuoteSpan, struct book_quote);

veriObjC(nolatency)
vblocklist_status_t run_blocklist_example_demo(void) {
    uint8_t backing[1024] __attribute__((aligned(16)));
    struct veriobjc_stack arena;
    veriobjc_stack_init(&arena, backing, sizeof(backing));

    QuoteBlocklist16 book;
    if (vblocklist_init(&book, &arena) != VBLOCKLIST_OK) {
        return VBLOCKLIST_ERR_INVALID_ARG;
    }

    // Push first quote in block 0 and capture its stable pointer
    struct book_quote q0 = { 1001ULL, 5000u, 10u };
    if (!vblocklist_push(&book, q0)) {
        return VBLOCKLIST_ERR_CAPACITY_FULL;
    }
    struct book_quote *anchor = vblocklist_at(&book, 0u);

    vblocklist_mark_t intraday_mark = vblocklist_mark(&book);

    // Grow past block 0 into blocks 1 and 2 (total 9 quotes)
    for (uint32_t i = 1u; i < 9u; ++i) {
        struct book_quote qi = { 1000ULL + i, 5000u + i, 10u + i };
        if (!vblocklist_push(&book, qi)) {
            return VBLOCKLIST_ERR_CAPACITY_FULL;
        }
    }

    // Anchor pointer in block 0 never relocated across 2 additional block bumps
    if (!anchor || anchor != vblocklist_at(&book, 0u) || anchor->order_id != 1001ULL) {
        return VBLOCKLIST_ERR_INVALID_ARG;
    }

    // Rewind back to intraday_mark in O(1) (1 store on arena.top)
    vblocklist_status_t rc = vblocklist_rewind(&book, intraday_mark);
    if (rc != VBLOCKLIST_OK || vblocklist_len(&book) != 1u) {
        return VBLOCKLIST_ERR_BAD_MARK;
    }
    return VBLOCKLIST_OK;
}

#ifdef VERIOBJC_EXAMPLE_MAIN
int main(void) {
    return (run_blocklist_example_demo() == VBLOCKLIST_OK) ? 0 : 1;
}
#endif
