// Task 9.1.2b (Red -> Green): Valid intra-TU forward-prototype helper receiving
// data-stack and @sealed arena pointers when the helper body is defined below
// the caller. Must NOT be misclassified as an external FFI call (VOBJC-MEM-008).
#include "veriobjc_runtime.h"
#include "rt/dispatch.h"

__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface ForwardProtoNode {
@public
    int32_t bias;
}
- (int32_t)applyTo:(int32_t)x veriObjC(pure, nolatency);
@end

@implementation ForwardProtoNode
- (int32_t)applyTo:(int32_t)x veriObjC(pure, nolatency) {
    return x + self->bias;
}
@end

static int32_t read_scoped_slot_below(const int32_t *slot);
static int32_t eval_sealed_node_below(ForwardProtoNode *node, int32_t v);

int32_t caller_before_helper_defs(void) {
    alignas(64) uint8_t backing[256];
    struct veriobjc_stack arena;
    veriobjc_stack_init(&arena, backing, sizeof(backing));
    VERIOBJC_SCOPED_STACK(&arena);

    int32_t *slot = (int32_t *)veriobjc_stack_alloc(&arena, sizeof(int32_t));
    ForwardProtoNode *node = veriobjc_alloc_sealed(ForwardProtoNode, &arena);
    if (!slot || !node) {
        return -1;
    }
    *slot = 19;
    node->bias = 23;
    return eval_sealed_node_below(node, read_scoped_slot_below(slot));
}

veriObjC(pure, nolatency)
static int32_t read_scoped_slot_below(const int32_t *slot) {
    return slot ? *slot : 0;
}

veriObjC(pure, nolatency)
static int32_t eval_sealed_node_below(ForwardProtoNode *node, int32_t v) {
    return node ? [node applyTo:v] : 0;
}
