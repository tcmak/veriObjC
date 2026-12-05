// valid_objc_blocklist_rewind_past_newer_mark.m — Dual-Direction Ban Corpus (Task 7e.1)
// Valid Objective-C under stock Clang 23 (-Werror clean); rejected by VeriObjCPlugin
// because outer mark m_outer is rewound while newer inner mark m_inner is still active.

#include "veriobjc_runtime.h"
#include <vstd/blocklist.h>

struct corpus_op {
    uint32_t tag;
};

vblocklist_def(CorpusOpBlocks, struct corpus_op, 4, 2);

vblocklist_status_t corpus_rewind_past_newer_mark(struct veriobjc_stack *arena) {
    CorpusOpBlocks bl;
    if (vblocklist_init(&bl, arena) != VBLOCKLIST_OK) {
        return VBLOCKLIST_ERR_INVALID_ARG;
    }
    vblocklist_mark_t m_outer = vblocklist_mark(&bl);
    struct corpus_op a = { 1u };
    (void)vblocklist_push(&bl, a);

    vblocklist_mark_t m_inner = vblocklist_mark(&bl);
    struct corpus_op b = { 2u };
    (void)vblocklist_push(&bl, b);
    if (m_inner.count == 0u) {
        return VBLOCKLIST_ERR_BAD_MARK;
    }
    return vblocklist_rewind(&bl, m_outer);
}
