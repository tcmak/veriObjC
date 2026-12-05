// journal_checkpoint_replay.m — Task 7e.3 Positive Example (<vstd/journal.h>)
// Demonstrates emitting an inline `VOBJ v1` checkpoint marker (`vjournal_mark_checkpoint`)
// on a steady `@nolatency` path and validating the chained journal image.

#include "veriobjc_runtime.h"
#include <vstd/channel.h>
#include <vstd/journal.h>

struct __attribute__((annotate("objc_flat"))) ckpt_order_evt {
    uint32_t instrument;
    int32_t  delta_lots;
};

struct __attribute__((annotate("objc_flat"))) ckpt_book_snap {
    uint64_t tick_raw;
    int64_t  position_lots;
};

vspsc_channel_def(CkptEvtChan, struct ckpt_order_evt, 8);
vjournal_def(CkptDemoJournal, 8);

veriobjc_nolatency
vjournal_status_t run_journal_checkpoint_demo(void) {
    CkptEvtChan chan;
    CkptDemoJournal jnl;
    vspsc_channel_init(&chan);
    vjournal_init(&jnl, (vticks){ .raw = 0ULL });

    struct ckpt_book_snap snap = { 10ULL, 25 };
    struct ckpt_order_evt e0 = { 1u, 25 };
    if (vjournal_send_spsc(&jnl, (vticks){ .raw = 10ULL }, 1u, &chan, e0) != VJOURNAL_OK) {
        return VJOURNAL_ERR_SINK_FULL;
    }

    uint8_t ckpt_vobj[128] __attribute__((aligned(8)));
    size_t ckpt_written = 0u;
    struct veriobjc_journal_checkpoint_v1 desc;
    vjournal_status_t rc = vjournal_mark_checkpoint(
        &jnl, (vticks){ .raw = 15ULL }, 2u,
        &snap, sizeof(snap), 1u, 0x424Bu,
        ckpt_vobj, sizeof(ckpt_vobj), &ckpt_written, &desc);
    if (rc != VJOURNAL_OK || ckpt_written == 0u || desc.journal_seq != 1ULL) {
        return VJOURNAL_ERR_TAPE_FRAME;
    }

    uint8_t jnl_wire[768] __attribute__((aligned(8)));
    size_t jnl_written = 0u;
    if (vjournal_to_bytes(&jnl, jnl_wire, sizeof(jnl_wire), &jnl_written) != VJOURNAL_OK) {
        return VJOURNAL_ERR_BUFFER_TOO_SMALL;
    }
    uint32_t count = 0u;
    return vjournal_validate_bytes(jnl_wire, jnl_written, &count, NULL);
}

#ifdef VERIOBJC_EXAMPLE_MAIN
int main(void) {
    return (run_journal_checkpoint_demo() == VJOURNAL_OK) ? 0 : 1;
}
#endif
