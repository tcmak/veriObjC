// blocklist_orderbook.m — Block 7b Belief-Test Example #1 (exercises Task 7e.1)
// Provenance: Task 5.2 `order_book_snapshot` lineage + Savine, *Modern Computational
//   Finance* (Wiley 2019) Ch. 10 pointer-stable segmented tape & mark/rewind discipline
//   (100% VeriObjC-native implementation; zero external code).

#include "veriobjc_runtime.h"
#include <vstd/blocklist.h>
#include <vstd/span.h>

#define OB_SNAP_TAG 0x4F42u

struct __attribute__((annotate("objc_flat"))) ob_price_level {
    uint32_t price_ticks;
    uint32_t resting_lots;
    uint32_t order_count;
    uint32_t level_seq;
};

_Static_assert(sizeof(struct ob_price_level) == 16u,
               "ob_price_level must have zero implicit padding");

vblocklist_def(PriceLevelBlocklist, struct ob_price_level, 4, 8);
vspan_def(PriceLevelSpan, struct ob_price_level);

veriobjc_nolatency
int run_blocklist_orderbook_belief(void) {
    uint8_t arena_mem[4096] __attribute__((aligned(64)));
    struct veriobjc_stack arena;
    veriobjc_stack_init(&arena, arena_mem, sizeof(arena_mem));

    PriceLevelBlocklist book;
    if (vblocklist_init(&book, &arena) != VBLOCKLIST_OK) {
        return 1;
    }

    // 1. Push first 4 price levels (fills Block 0) and capture pointer to element 0
    for (uint32_t i = 0u; i < 4u; ++i) {
        struct ob_price_level lv = { 10000u + i * 5u, 100u + i * 10u, 2u, i + 1u };
        if (!vblocklist_push(&book, lv)) {
            return 2;
        }
    }
    struct ob_price_level *first_ptr_before = vblocklist_at(&book, 0u);
    if (!first_ptr_before || first_ptr_before->price_ticks != 10000u) {
        return 3;
    }

    // 2. Mark intraday checkpoint at 4 levels (1 allocated block), then grow to 14 levels (4 blocks)
    vblocklist_mark_t open_mark = vblocklist_mark(&book);
    size_t arena_used_at_mark = veriobjc_stack_used(&arena);

    for (uint32_t i = 4u; i < 14u; ++i) {
        struct ob_price_level lv = { 10000u + i * 5u, 100u + i * 10u, 3u, i + 1u };
        if (!vblocklist_push(&book, lv)) {
            return 4;
        }
    }

    // Belief 1: Pointer stability across multi-block growth without relocation
    struct ob_price_level *first_ptr_after = vblocklist_at(&book, 0u);
    if (first_ptr_after != first_ptr_before ||
        first_ptr_before->price_ticks != 10000u ||
        first_ptr_before->resting_lots != 100u ||
        vblocklist_allocated_blocks(&book) != 4u) {
        return 5;
    }

    // Slice Block 0 as a zero-copy vspan and sum resting lots
    PriceLevelSpan blk0_span;
    vspan_init(&blk0_span, vblocklist_block_data(&book, 0u), vblocklist_block_len(&book, 0u));
    uint32_t blk0_lots = 0u;
    for (size_t k = 0u; k < blk0_span.len; ++k) {
        const struct ob_price_level *elem = vspan_at(&blk0_span, k);
        if (elem) {
            blk0_lots += elem->resting_lots;
        }
    }
    if (blk0_lots != (100u + 110u + 120u + 130u)) {
        return 6;
    }

    // 3. Belief 2: O(1) intraday rewind restores logical count, block directory, and arena top
    if (vblocklist_rewind(&book, open_mark) != VBLOCKLIST_OK ||
        vblocklist_len(&book) != 4u ||
        vblocklist_allocated_blocks(&book) != 1u ||
        veriobjc_stack_used(&arena) != arena_used_at_mark) {
        return 7;
    }

    // 4. Belief 3: VOBJ v1 snapshot round-trip + exhaustive byte-mutation rejection
    struct ob_price_level dense[4];
    for (uint32_t i = 0u; i < 4u; ++i) {
        dense[i] = *vblocklist_at(&book, i);
    }
    uint8_t snap_bytes[256] __attribute__((aligned(8)));
    size_t snap_len = veriobjc_to_bytes(
        dense, sizeof(struct ob_price_level), 4u, OB_SNAP_TAG, snap_bytes, sizeof(snap_bytes));
    if (snap_len != sizeof(struct veriobjc_tape_header) + sizeof(dense)) {
        return 8;
    }

    uint32_t loaded_count = 0u;
    const struct ob_price_level *loaded = (const struct ob_price_level *)veriobjc_from_bytes(
        snap_bytes, snap_len, OB_SNAP_TAG, sizeof(struct ob_price_level), &loaded_count);
    if (!loaded || loaded_count != 4u || loaded[3].price_ticks != 10015u) {
        return 9;
    }

    uint8_t mutated[256] __attribute__((aligned(8)));
    for (size_t b = 0u; b < snap_len; ++b) {
        __builtin_memcpy(mutated, snap_bytes, snap_len);
        mutated[b] ^= 0x01u;
        uint32_t bad_count = 0u;
        if (veriobjc_from_bytes(
                mutated, snap_len, OB_SNAP_TAG, sizeof(struct ob_price_level), &bad_count) != NULL) {
            return 10;
        }
    }

    return 0;
}

#ifdef VERIOBJC_EXAMPLE_MAIN
int main(void) {
    return run_blocklist_orderbook_belief();
}
#endif
