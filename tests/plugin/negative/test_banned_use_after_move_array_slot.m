// Negative test (Task 7f.6 #2 — VOBJC-MEM-005):
// Array-element (`arr[i]`) linear move and pool-free aliasing.
#include "veriobjc_runtime.h"

struct SlotPacket {
    int32_t seq;
};

// 1. Assign pointer into `slots[0]`, move original `pkt`, then read through `slots[0]`.
int32_t illegal_read_array_slot_after_move_original(struct veriobjc_stack *stack) {
    if (!stack) return 0;
    VERIOBJC_SCOPED_STACK(stack);
    struct SlotPacket *pkt = (struct SlotPacket *)veriobjc_stack_alloc(stack, sizeof(struct SlotPacket));
    if (!pkt) return 0;
    pkt->seq = 17;

    struct SlotPacket *slots[2];
    slots[0] = pkt;
    slots[1] = (struct SlotPacket *)0;

    struct SlotPacket *moved_pkt = veriobjc_move(pkt);
    return slots[0]->seq + (moved_pkt ? moved_pkt->seq : 0);
}

// 2. Initialize array via InitListExpr `{ init_pkt, 0 }`, move `init_pkt`, read `init_slots[0]`.
int32_t illegal_read_initlist_array_slot_after_move(struct veriobjc_stack *stack) {
    if (!stack) return 0;
    VERIOBJC_SCOPED_STACK(stack);
    struct SlotPacket *init_pkt = (struct SlotPacket *)veriobjc_stack_alloc(stack, sizeof(struct SlotPacket));
    if (!init_pkt) return 0;
    init_pkt->seq = 23;

    struct SlotPacket *init_slots[2] = { init_pkt, (struct SlotPacket *)0 };
    struct SlotPacket *taken = veriobjc_move(init_pkt);
    return init_slots[0]->seq + (taken ? taken->seq : 0);
}

// 3. Move array element `veriobjc_move(rev_slots[0])`, then read original `rev_pkt`.
int32_t illegal_read_original_after_move_array_slot(struct veriobjc_stack *stack) {
    if (!stack) return 0;
    VERIOBJC_SCOPED_STACK(stack);
    struct SlotPacket *rev_pkt = (struct SlotPacket *)veriobjc_stack_alloc(stack, sizeof(struct SlotPacket));
    if (!rev_pkt) return 0;
    rev_pkt->seq = 31;

    struct SlotPacket *rev_slots[2] = { rev_pkt, (struct SlotPacket *)0 };
    struct SlotPacket *moved_from_slot = veriobjc_move(rev_slots[0]);
    return rev_pkt->seq + (moved_from_slot ? moved_from_slot->seq : 0);
}

// 4. Pool-free original `pool_slot`, then read through `pool_slots[0]`.
int32_t illegal_read_array_slot_after_pool_free(struct veriobjc_pool *pool) {
    if (!pool) return 0;
    uint32_t pool_slot = veriobjc_pool_alloc(pool);
    if (pool_slot == UINT32_MAX) return 0;

    uint32_t pool_slots[2];
    pool_slots[0] = pool_slot;
    pool_slots[1] = 0u;
    veriobjc_pool_free(pool, pool_slot);
    struct SlotPacket *dangling = (struct SlotPacket *)veriobjc_pool_at(pool, pool_slots[0]);
    return dangling ? dangling->seq : 0;
}
