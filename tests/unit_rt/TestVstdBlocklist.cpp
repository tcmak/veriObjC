#include "CppUTest/TestHarness.h"

extern "C" {
#include "veriobjc_runtime.h"
#include <vstd/span.h>
#include <vstd/blocklist.h>
}

struct price_level_entry {
    uint64_t order_id;
    uint32_t price_ticks;
    uint32_t qty_lots;
};

vblocklist_def(PriceBlocklist, struct price_level_entry, 4, 4);
vspan_def(PriceLevelSpan, struct price_level_entry);

extern "C" __attribute__((noinline)) void blocklist_rewind_asm_probe(
    PriceBlocklist *bl,
    vblocklist_mark_t mark
) {
    (void)vblocklist_rewind(bl, mark);
}

TEST_GROUP(VstdBlocklistTests) {
    uint8_t arena_buf[2048];
    struct veriobjc_stack arena;

    void setup() override {
        for (size_t i = 0u; i < sizeof(arena_buf); ++i) {
            arena_buf[i] = 0u;
        }
        veriobjc_stack_init(&arena, arena_buf, sizeof(arena_buf));
    }
};

TEST(VstdBlocklistTests, GrowAcrossAllBlocksPreservesEveryElementPointer) {
    PriceBlocklist bl;
    CHECK_EQUAL(VBLOCKLIST_OK, vblocklist_init(&bl, &arena));
    CHECK_EQUAL(0u, vblocklist_len(&bl));
    CHECK_EQUAL(16u, vblocklist_cap(&bl));
    CHECK_EQUAL(0u, vblocklist_allocated_blocks(&bl));

    struct price_level_entry *captured_ptrs[16];
    for (uint32_t i = 0u; i < 16u; ++i) {
        struct price_level_entry val = {
            .order_id = 1000ULL + i,
            .price_ticks = 5000u + i * 5u,
            .qty_lots = 10u + i
        };
        CHECK_TRUE(vblocklist_push(&bl, val));
        captured_ptrs[i] = vblocklist_at(&bl, i);
        CHECK_TRUE(captured_ptrs[i] != nullptr);
    }

    CHECK_EQUAL(16u, vblocklist_len(&bl));
    CHECK_EQUAL(4u, vblocklist_allocated_blocks(&bl));

    // Verify zero relocation: every element pointer captured in block 0..3 still
    // equals vblocklist_at(&bl, i) and holds its exact payload after 4 block bumps!
    for (uint32_t i = 0u; i < 16u; ++i) {
        CHECK_EQUAL(captured_ptrs[i], vblocklist_at(&bl, i));
        CHECK_EQUAL(1000ULL + i, captured_ptrs[i]->order_id);
        CHECK_EQUAL(5000u + i * 5u, captured_ptrs[i]->price_ticks);
        CHECK_EQUAL(10u + i, captured_ptrs[i]->qty_lots);
    }

    // 17th push beyond BlockCap * MaxBlocks fails closed
    struct price_level_entry extra = { 9999ULL, 1u, 1u };
    CHECK_FALSE(vblocklist_push(&bl, extra));
    CHECK_TRUE(vblocklist_push_slot(&bl) == nullptr);
    CHECK_EQUAL(16u, vblocklist_len(&bl));
    CHECK_TRUE(vblocklist_at(&bl, 16u) == nullptr);
}

TEST(VstdBlocklistTests, NestedLifoMarkAndRewindRestoresArenaInO1) {
    PriceBlocklist bl;
    CHECK_EQUAL(VBLOCKLIST_OK, vblocklist_init(&bl, &arena));

    // Push 3 items (1 block allocated)
    for (uint32_t i = 0u; i < 3u; ++i) {
        struct price_level_entry *slot = vblocklist_push_slot(&bl);
        CHECK_TRUE(slot != nullptr);
        slot->order_id = i + 1u;
        slot->price_ticks = 100u + i;
        slot->qty_lots = 1u;
    }
    size_t used_at_m1 = veriobjc_stack_used(&arena);
    vblocklist_mark_t m1 = vblocklist_mark(&bl);
    CHECK_EQUAL(3u, m1.count);
    CHECK_EQUAL(1u, m1.allocated_blocks);

    // Push 6 more items (total 9 -> 3 blocks allocated)
    for (uint32_t i = 3u; i < 9u; ++i) {
        struct price_level_entry v = { i + 1u, 200u + i, 2u };
        CHECK_TRUE(vblocklist_push(&bl, v));
    }
    CHECK_EQUAL(9u, vblocklist_len(&bl));
    CHECK_EQUAL(3u, vblocklist_allocated_blocks(&bl));

    // Slice block 1 via vblocklist_block_data + vspan_init
    PriceLevelSpan blk1_span;
    vspan_init(&blk1_span, vblocklist_block_data(&bl, 1u), vblocklist_block_len(&bl, 1u));
    CHECK_EQUAL(4u, blk1_span.len);
    CHECK_EQUAL(5ULL, vspan_at(&blk1_span, 0u)->order_id);

    size_t used_at_m2 = veriobjc_stack_used(&arena);
    vblocklist_mark_t m2 = vblocklist_mark(&bl);

    // Push 3 more items (total 12 -> 3 blocks)
    for (uint32_t i = 9u; i < 12u; ++i) {
        struct price_level_entry v = { i + 1u, 300u + i, 3u };
        CHECK_TRUE(vblocklist_push(&bl, v));
    }
    CHECK_EQUAL(12u, vblocklist_len(&bl));

    // Rewind inner mark m2 first (LIFO)
    blocklist_rewind_asm_probe(&bl, m2);
    CHECK_EQUAL(9u, vblocklist_len(&bl));
    CHECK_EQUAL(3u, vblocklist_allocated_blocks(&bl));
    CHECK_EQUAL(used_at_m2, veriobjc_stack_used(&arena));

    // Rewind outer mark m1 next -> reclaims blocks 1 & 2 from arena in 1 store
    CHECK_EQUAL(VBLOCKLIST_OK, vblocklist_rewind(&bl, m1));
    CHECK_EQUAL(3u, vblocklist_len(&bl));
    CHECK_EQUAL(1u, vblocklist_allocated_blocks(&bl));
    CHECK_EQUAL(used_at_m1, veriobjc_stack_used(&arena));
    CHECK_TRUE(vblocklist_at(&bl, 3u) == nullptr);
    CHECK_EQUAL(3ULL, vblocklist_at(&bl, 2u)->order_id);
}

TEST(VstdBlocklistTests, NullArgsArenaOomAndCorruptedMarksFailClosed) {
    PriceBlocklist bl;
    PriceBlocklist *null_bl = nullptr;
    CHECK_EQUAL(VBLOCKLIST_ERR_INVALID_ARG, vblocklist_init(null_bl, &arena));
    CHECK_EQUAL(VBLOCKLIST_ERR_INVALID_ARG, vblocklist_init(&bl, nullptr));

    CHECK_EQUAL(0u, vblocklist_len(null_bl));
    CHECK_EQUAL(0u, vblocklist_cap(null_bl));
    CHECK_EQUAL(0u, vblocklist_allocated_blocks(null_bl));
    CHECK_TRUE(vblocklist_push_slot(null_bl) == nullptr);
    struct price_level_entry sample = { 1ULL, 10u, 1u };
    CHECK_FALSE(vblocklist_push(null_bl, sample));
    CHECK_TRUE(vblocklist_at(null_bl, 0u) == nullptr);
    CHECK_TRUE(vblocklist_block_data(null_bl, 0u) == nullptr);
    CHECK_EQUAL(0u, vblocklist_block_len(null_bl, 0u));

    vblocklist_mark_t null_mark = vblocklist_mark(null_bl);
    CHECK_EQUAL(0u, null_mark.valid);
    CHECK_EQUAL(VBLOCKLIST_ERR_INVALID_ARG, vblocklist_rewind(null_bl, null_mark));

    // Tiny arena that cannot fit even 1 block (4 * 16 = 64 bytes)
    uint8_t tiny_buf[32];
    struct veriobjc_stack tiny_arena;
    veriobjc_stack_init(&tiny_arena, tiny_buf, sizeof(tiny_buf));
    CHECK_EQUAL(VBLOCKLIST_OK, vblocklist_init(&bl, &tiny_arena));
    CHECK_FALSE(vblocklist_push(&bl, sample));
    CHECK_EQUAL(0u, vblocklist_len(&bl));
    CHECK_EQUAL(0u, vblocklist_allocated_blocks(&bl));

    // Valid init on normal arena, test block_data/block_len edge cases and bad marks
    CHECK_EQUAL(VBLOCKLIST_OK, vblocklist_init(&bl, &arena));
    CHECK_TRUE(vblocklist_block_data(&bl, 0u) == nullptr);
    CHECK_EQUAL(0u, vblocklist_block_len(&bl, 0u));

    // Push 5 items -> block 0 full (len 4), block 1 partial (len 1), block 2 unallocated
    for (uint32_t i = 0u; i < 5u; ++i) {
        CHECK_TRUE(vblocklist_push(&bl, sample));
    }
    CHECK_EQUAL(4u, vblocklist_block_len(&bl, 0u));
    CHECK_EQUAL(1u, vblocklist_block_len(&bl, 1u));
    CHECK_EQUAL(0u, vblocklist_block_len(&bl, 2u));

    // Forged / out-of-range marks fail closed
    CHECK_EQUAL(VBLOCKLIST_ERR_BAD_MARK, vblocklist_rewind(&bl, null_mark));

    vblocklist_mark_t count_too_big = vblocklist_mark(&bl);
    count_too_big.count = 99u;
    CHECK_EQUAL(VBLOCKLIST_ERR_BAD_MARK, vblocklist_rewind(&bl, count_too_big));

    vblocklist_mark_t blocks_too_big = vblocklist_mark(&bl);
    blocks_too_big.allocated_blocks = 99u;
    CHECK_EQUAL(VBLOCKLIST_ERR_BAD_MARK, vblocklist_rewind(&bl, blocks_too_big));

    vblocklist_mark_t bad_ptr_low = vblocklist_mark(&bl);
    bad_ptr_low.arena_mark = arena.base - 1;
    CHECK_EQUAL(VBLOCKLIST_ERR_BAD_MARK, vblocklist_rewind(&bl, bad_ptr_low));

    vblocklist_mark_t bad_ptr_high = vblocklist_mark(&bl);
    bad_ptr_high.arena_mark = arena.top + 8;
    CHECK_EQUAL(VBLOCKLIST_ERR_BAD_MARK, vblocklist_rewind(&bl, bad_ptr_high));

    // Detaching bl.core.arena -> rewind fails closed with INVALID_ARG
    vblocklist_mark_t valid_m = vblocklist_mark(&bl);
    bl.core.arena = nullptr;
    CHECK_EQUAL(VBLOCKLIST_ERR_INVALID_ARG, vblocklist_rewind(&bl, valid_m));
}
