// Valid stock Objective-C corpus file (Task 7f.6 #2 — VOBJC-MEM-005):
// Compiles cleanly under plain Clang 23 (-Werror), rejected by VeriObjC when a linear
// pointer is aliased into an array slot `slots[0]` and read after moving the original.
#include "veriobjc_runtime.h"

struct CorpusLinearItem {
    int32_t payload;
};

int32_t corpus_use_array_slot_after_move(struct veriobjc_stack *stack) {
    if (!stack) return 0;
    VERIOBJC_SCOPED_STACK(stack);
    struct CorpusLinearItem *item =
        (struct CorpusLinearItem *)veriobjc_stack_alloc(stack, sizeof(struct CorpusLinearItem));
    if (!item) return 0;
    item->payload = 99;

    struct CorpusLinearItem *slots[2];
    slots[0] = item;
    slots[1] = (struct CorpusLinearItem *)0;

    struct CorpusLinearItem *moved = veriobjc_move(item);
    return slots[0]->payload + (moved ? moved->payload : 0);
}
