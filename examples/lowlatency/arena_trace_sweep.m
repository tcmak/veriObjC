// arena_trace_sweep.m — Block 7b Belief-Test Example #2 (exercises Task 7e.1 + Task 2.8)
// Provenance: Savine, *Modern Computational Finance* (Wiley 2019) Ch. 10 write-once AAD
//   tape forward evaluation & reverse adjoint sweep on arena memory
//   (100% VeriObjC-native fixed-point design; zero external code).

#include "veriobjc_runtime.h"
#include <vstd/blocklist.h>

#define TRACE_OP_INPUT   0u
#define TRACE_OP_LINEAR  1u

// Fixed-point Q16 scale: 256 == 1.0
#define FP_ONE_Q8        256

struct __attribute__((annotate("objc_flat"))) trace_node_q8 {
    int32_t  value_q8;
    int32_t  w0_q8;
    int32_t  w1_q8;
    uint16_t arg0;
    uint16_t arg1;
    uint32_t op_kind;
};

_Static_assert(sizeof(struct trace_node_q8) == 20u,
               "trace_node_q8 must have zero implicit padding");

vblocklist_def(OpTraceTape, struct trace_node_q8, 4, 8);

// Forward pass + reverse adjoint sweep for:
//   x0 (spot_q8), x1 (rate_q8)
//   n2 = 2.0 * x0 + 0.5 * x1
//   n3 = 1.5 * n2 + 1.0 * x0  => d(n3)/d(x0) = 1.5*2.0 + 1.0 = 4.0 (1024 in Q8)
//                             => d(n3)/d(x1) = 1.5*0.5       = 0.75 (192 in Q8)
veriobjc_pure veriobjc_nolatency
int run_arena_trace_reverse_sweep(int32_t x0_q8, int32_t x1_q8, int32_t *out_dx0_q8, int32_t *out_dx1_q8) {
    uint8_t stack_buf[2048] __attribute__((aligned(64)));
    struct veriobjc_stack arena;
    veriobjc_stack_init(&arena, stack_buf, sizeof(stack_buf));

    OpTraceTape tape;
    if (vblocklist_init(&tape, &arena) != VBLOCKLIST_OK) {
        return 1;
    }

    vblocklist_mark_t base_mark = vblocklist_mark(&tape);

    // Forward evaluation into segmented write-once arena tape
    struct trace_node_q8 n0 = { x0_q8, 0, 0, 0u, 0u, TRACE_OP_INPUT };
    struct trace_node_q8 n1 = { x1_q8, 0, 0, 0u, 0u, TRACE_OP_INPUT };
    int32_t v2 = ((512 * x0_q8) >> 8) + ((128 * x1_q8) >> 8);
    struct trace_node_q8 n2 = { v2, 512, 128, 0u, 1u, TRACE_OP_LINEAR };
    int32_t v3 = ((384 * v2) >> 8) + ((256 * x0_q8) >> 8);
    struct trace_node_q8 n3 = { v3, 384, 256, 2u, 0u, TRACE_OP_LINEAR };

    if (!vblocklist_push(&tape, n0) || !vblocklist_push(&tape, n1) ||
        !vblocklist_push(&tape, n2) || !vblocklist_push(&tape, n3)) {
        return 2;
    }

    // Reverse sensitivity sweep using scoped scratch on the same data stack
    {
        VERIOBJC_SCOPED_STACK(&arena);
        int32_t *adj = (int32_t *)veriobjc_stack_alloc(&arena, 4u * sizeof(int32_t));
        if (!adj) {
            return 3;
        }
        adj[0] = 0;
        adj[1] = 0;
        adj[2] = 0;
        adj[3] = FP_ONE_Q8; // seed d(out)/d(n3) = 1.0

        for (uint32_t rev = vblocklist_len(&tape); rev > 0u; --rev) {
            uint32_t idx = rev - 1u;
            const struct trace_node_q8 *nd = vblocklist_at(&tape, idx);
            if (nd && nd->op_kind == TRACE_OP_LINEAR) {
                int32_t bar = adj[idx];
                adj[nd->arg0] += (bar * nd->w0_q8) >> 8;
                adj[nd->arg1] += (bar * nd->w1_q8) >> 8;
            }
        }
        *out_dx0_q8 = adj[0];
        *out_dx1_q8 = adj[1];
    }

    // Rewind tape to base mark in one store
    if (vblocklist_rewind(&tape, base_mark) != VBLOCKLIST_OK ||
        vblocklist_len(&tape) != 0u ||
        veriobjc_stack_used(&arena) != 0u) {
        return 4;
    }
    return 0;
}

#ifdef VERIOBJC_EXAMPLE_MAIN
int main(void) {
    int32_t dx0 = 0;
    int32_t dx1 = 0;
    int rc = run_arena_trace_reverse_sweep(10 * FP_ONE_Q8, 4 * FP_ONE_Q8, &dx0, &dx1);
    if (rc != 0 || dx0 != 1024 || dx1 != 192) {
        return 1;
    }
    return 0;
}
#endif
