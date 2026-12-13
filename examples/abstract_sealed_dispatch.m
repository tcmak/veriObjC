// Task 7u.8.2 (LG-014 / VOBJC-DYN-021 + VOBJC-META-017 + VOBJC-MEM-031):
// Multi-TU Compile-Time veriObjC(abstract) @sealed Base Dispatch Without Dummy Base Stubs
//
// Linked against separately compiled `examples/multi_tu/abstract_sealed_leaves.m`:
//   - AbstractPacketPolicy has NO @implementation anywhere (zero dummy base stub)
//   - Both .o TUs synthesize ODR-identical LinkOnceODRLinkage
//     `__veriobjc_dispatch_AbstractPacketPolicy__scorePayload_len_` tag-switches
//   - Zero undefined `_i_AbstractPacketPolicy__*` symbols, zero `objc_msgSend`, zero heap

#include "abstract_sealed_family.h"
#include "vstd/span.h"
#include <stdalign.h>
#include <stddef.h>
#include <stdint.h>

vspan_def(PolicySpan, AbstractPacketPolicy *);

veriObjC(steady_begin);

veriObjC(pure, nolatency)
static uint32_t run_policy_batch_steady(PolicySpan policies, const uint8_t *pkt, uint32_t pkt_len) {
    uint32_t total = 0u;
    for (size_t i = 0u; i < policies.len && i < 4u; ++i) {
        AbstractPacketPolicy * const *slot = vspan_at(&policies, i);
        if (slot && *slot) {
            total += [*slot scorePayload:pkt len:pkt_len];
        }
    }
    return total;
}

veriObjC(steady_end);

veriObjC(cold)
int main(void) {
    alignas(64) uint8_t backing[512];
    struct veriobjc_stack arena;
    veriobjc_stack_init(&arena, backing, sizeof(backing));
    VERIOBJC_SCOPED_STACK(&arena);

    SumThresholdPolicy *sum_pol = veriobjc_alloc_sealed(SumThresholdPolicy, &arena);
    XorFoldPolicy *xor_pol = veriobjc_alloc_sealed(XorFoldPolicy, &arena);
    if (!sum_pol || !xor_pol) {
        return 1;
    }

    [sum_pol initWithBias:10u];
    [xor_pol initWithSeed:0x05u];

    AbstractPacketPolicy *items[2] = { sum_pol, xor_pol };
    PolicySpan span = vspan_from_array(PolicySpan, items);

    static const uint8_t pkt[4] = { 12u, 250u, 8u, 4u };
    // SumThresholdPolicy: 10 + 12 + 200 (clamped) + 8 + 4 = 234
    // XorFoldPolicy:
    //   i=0: rotl(5,1)^12  = 10 ^ 12 = 6
    //   i=1: rotl(6,1)^250 = 12 ^ 250 = 246
    //   i=2: rotl(246,1)^8 = 492 ^ 8 = 484
    //   i=3: rotl(484,1)^4 = 968 ^ 4 = 972
    // Total = 234 + 972 = 1206
    uint32_t score = run_policy_batch_steady(span, pkt, 4u);
    return (score == 1206u) ? 0 : 2;
}
