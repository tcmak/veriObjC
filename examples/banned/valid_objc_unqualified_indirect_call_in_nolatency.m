// valid_objc_unqualified_indirect_call_in_nolatency.m — Task 7c.1 (VOBJC-META-014, LG-002)
// Valid stock Objective-C (-Werror clean); rejected by VeriObjCPlugin because
// calling through an unqualified function-pointer typedef inside a
// `veriObjC(nolatency)` path hides unproven callee effects.
#include "veriobjc_runtime.h"

typedef uint32_t (*corpus_unqualified_price_hook_fn)(uint32_t raw_px);

veriObjC(nolatency)
uint32_t corpus_steady_price_via_unqualified_ptr(
    corpus_unqualified_price_hook_fn hook,
    uint32_t raw_px
) {
    return hook ? hook(raw_px) : raw_px;
}
