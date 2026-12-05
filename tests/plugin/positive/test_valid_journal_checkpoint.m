// test_valid_journal_checkpoint.m — Task 7e.3 Positive Plugin Test
#include "veriobjc_runtime.h"
#include <vstd/journal.h>

struct __attribute__((annotate("objc_flat"))) snap_state_t {
    uint64_t seq_applied;
    int64_t  net_lots;
};

vjournal_def(CkptJournal8, 8);

veriobjc_nolatency
vjournal_status_t steady_emit_checkpoint(
    CkptJournal8 *jnl,
    vticks now,
    const struct snap_state_t *st,
    uint8_t *out_vobj,
    size_t out_cap
) {
    return vjournal_mark_checkpoint(
        jnl, now, 1u, st, sizeof(*st), 1u, 0x5101u, out_vobj, out_cap, NULL, NULL);
}
