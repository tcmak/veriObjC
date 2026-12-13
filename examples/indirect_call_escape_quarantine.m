// indirect_call_escape_quarantine.m — Task 7f.5 (`VOBJC-MEM-034`, Indirect-Call
//                                      Stack-Reference Escape Quarantine)
//
// Demonstrates safe lifetime discipline across `veriObjC(fn_effect(nolatency))`
// function-pointer callbacks:
//   - Scratch buffers allocated on `VERIOBJC_SCOPED_STACK` stay strictly inside
//     their lexical frame (passing `scratch` directly to an indirect callback
//     is rejected at compile time with `VOBJC-MEM-034`; see
//     `examples/banned/valid_objc_escape_via_indirect_call.m`).
//   - Copying reduced results into a `veriObjC(flat)` value struct or writing
//     into caller/static (`Depth = 0`) context passes across indirect callbacks
//     with zero heap allocations and one-store scope reset.

#include "veriobjc_runtime.h"

struct veriObjC(flat) reduced_frame_digest {
    uint32_t frame_count;
    uint32_t total_qty;
};

typedef uint32_t (*frame_digest_hook_fn_t)(
    struct reduced_frame_digest digest,
    uint32_t *outer_accumulator
) veriObjC(fn_effect(nolatency));

veriObjC(nolatency)
static uint32_t record_reduced_digest(
    struct reduced_frame_digest digest,
    uint32_t *outer_accumulator
) {
    if (outer_accumulator) {
        *outer_accumulator += digest.total_qty;
    }
    return digest.frame_count * 100u + digest.total_qty;
}

veriObjC(steady_begin);

static uint32_t reduce_scratch_and_notify(
    frame_digest_hook_fn_t hook,
    uint8_t *arena_mem,
    size_t arena_len,
    uint32_t *outer_accumulator
) {
    struct veriobjc_stack scratch;
    veriobjc_stack_init(&scratch, arena_mem, arena_len);
    VERIOBJC_SCOPED_STACK(&scratch);

    uint32_t *lanes = (uint32_t *)veriobjc_stack_alloc(&scratch, 4u * sizeof(uint32_t));
    if (!lanes || !hook) {
        return 0u;
    }
    lanes[0] = 12u;
    lanes[1] = 18u;
    lanes[2] = 20u;
    lanes[3] = 30u;

    struct reduced_frame_digest digest = {
        .frame_count = 4u,
        .total_qty   = lanes[0] + lanes[1] + lanes[2] + lanes[3]
    };
    return hook(digest, outer_accumulator);
}

veriObjC(steady_end);

veriObjC(cold)
int run_indirect_call_escape_quarantine_demo(void) {
    static uint8_t scratch_backing[256] veriObjC(aligned(64));
    uint32_t outer_acc = 5u;
    uint32_t score = reduce_scratch_and_notify(
        record_reduced_digest, scratch_backing, sizeof(scratch_backing), &outer_acc);
    // total_qty = 80 -> outer_acc = 85, score = 4 * 100 + 80 = 480
    return (outer_acc == 85u && score == 480u) ? 0 : 1;
}

#ifdef VERIOBJC_EXAMPLE_MAIN
veriObjC(cold)
int main(void) {
    return run_indirect_call_escape_quarantine_demo();
}
#endif
