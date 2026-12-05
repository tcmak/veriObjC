// valid_objc_blocklist_capacity_overflow.m — Dual-Direction Ban Corpus (Task 7e.1)
// Valid Objective-C under stock Clang 23 (-Werror clean); rejected by VeriObjCPlugin
// because constant-unrolled pushes exceed BlockCap * MaxBlocks (4).

#include "veriobjc_runtime.h"
#include <vstd/blocklist.h>

struct corpus_lvl {
    uint32_t px;
};

vblocklist_def(CorpusBlocklist4, struct corpus_lvl, 2, 2);

bool corpus_overflow_blocklist(struct veriobjc_stack *arena) {
    CorpusBlocklist4 bl;
    if (vblocklist_init(&bl, arena) != VBLOCKLIST_OK) {
        return false;
    }
    struct corpus_lvl x = { 10u };
    bool ok = true;
    ok = ok && vblocklist_push(&bl, x);
    ok = ok && vblocklist_push(&bl, x);
    ok = ok && vblocklist_push(&bl, x);
    ok = ok && vblocklist_push(&bl, x);
    ok = ok && vblocklist_push(&bl, x);
    return ok;
}
