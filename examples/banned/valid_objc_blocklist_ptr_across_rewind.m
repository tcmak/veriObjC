// valid_objc_blocklist_ptr_across_rewind.m — Dual-Direction Ban Corpus (Task 7e.1)
// Valid Objective-C under stock Clang 23 (-Werror clean); rejected by VeriObjCPlugin
// because an element pointer derived from vblocklist is dereferenced after rewind.

#include "veriobjc_runtime.h"
#include <vstd/blocklist.h>

struct corpus_quote {
    uint32_t bid_ticks;
};

vblocklist_def(CorpusQuoteBlocks, struct corpus_quote, 4, 2);

uint32_t corpus_dangling_ptr_after_rewind(struct veriobjc_stack *arena) {
    CorpusQuoteBlocks bl;
    if (vblocklist_init(&bl, arena) != VBLOCKLIST_OK) {
        return 0u;
    }
    vblocklist_mark_t mark = vblocklist_mark(&bl);
    struct corpus_quote q = { 77u };
    if (!vblocklist_push(&bl, q)) {
        return 0u;
    }
    struct corpus_quote *dangling = vblocklist_at(&bl, 0u);
    (void)vblocklist_rewind(&bl, mark);
    return dangling ? dangling->bid_ticks : 0u;
}
