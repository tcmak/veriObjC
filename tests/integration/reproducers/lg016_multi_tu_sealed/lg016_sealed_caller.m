#include "lg016_sealed_node.h"

static uint32_t run_cross_tu_steady(Lg016LeafNode *leaf, Lg016BaseNode *base) veriObjC(nolatency) {
    return [leaf evalDirect:10u] + [base evalPoly:5u];
}

int main(void) veriObjC(cold) {
    alignas(64) uint8_t backing[512];
    struct veriobjc_stack arena;
    veriobjc_stack_init(&arena, backing, sizeof(backing));

    Lg016LeafNode *leaf = veriobjc_alloc_sealed(Lg016LeafNode, &arena);
    if (!leaf) return 1;
    [leaf initWithBias:3u scale:2u];

    uint32_t sum = run_cross_tu_steady(leaf, leaf);
    return (sum == 31u) ? 0 : 2;
}
