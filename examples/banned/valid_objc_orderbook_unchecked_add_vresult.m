// valid_objc_orderbook_unchecked_add_vresult.m — Task 7f.4 Step 2 Dual-Direction Ban Corpus
// Valid stock Objective-C: calling a @final OrderBook `-addOrderId:...` method
// returning a `vresult` struct and reading `.value` without checking `vresult_is_ok`.
// Rejected by VeriObjC (`VOBJC-MEM-014`): full-book capacity rejection is carried
// in `vresult` and `.value` cannot be accessed without a branch-proven `.is_ok` guard.

#include "veriobjc_runtime.h"
#include <vstd/result.h>

vresult_def(CorpusBookAddResult, uint32_t, uint32_t);

__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface CorpusOrderBook {
@private
    uint32_t used_slots;
}
- (CorpusBookAddResult)addOrderId:(uint64_t)order_id
                       priceTicks:(uint32_t)px
                          qtyLots:(uint32_t)qty veriObjC(nolatency);
@end

@implementation CorpusOrderBook
- (CorpusBookAddResult)addOrderId:(uint64_t)order_id
                       priceTicks:(uint32_t)px
                          qtyLots:(uint32_t)qty veriObjC(nolatency) {
    if (order_id == 0ULL || px == 0u || qty == 0u || self->used_slots >= 64u) {
        return (CorpusBookAddResult){ .is_ok = false, .value = 0u, .err = 2u };
    }
    uint32_t idx = self->used_slots++;
    return (CorpusBookAddResult){ .is_ok = true, .value = idx, .err = 0u };
}
@end

veriObjC(nolatency)
uint32_t corpus_unchecked_orderbook_add(CorpusOrderBook *book) {
    if (!book) {
        return 0u;
    }
    CorpusBookAddResult res = [book addOrderId:101ULL priceTicks:10000u qtyLots:50u];
    // Illegal: ignores full-book error by reading `res.value` without `vresult_is_ok(res)`
    return res.value;
}
