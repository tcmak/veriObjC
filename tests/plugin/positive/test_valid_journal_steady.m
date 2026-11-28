// Valid VeriObjC (Task 7a.5): content-addressed ring traffic journal in steady
// @nolatency code + VOBJ v1 snapshot serialization.

#include "veriobjc_runtime.h"
#include <vstd/channel.h>
#include <vstd/io.h>
#include <vstd/journal.h>

struct __attribute__((annotate("objc_flat"))) steady_fill_evt {
    uint32_t order_id;
    uint32_t fill_qty;
};

vspsc_channel_def(FillChan, struct steady_fill_evt, 8);
vdma_ring_def(OutWireRing, 16, 8);
vjournal_def(SteadyJournal, 16);

veriobjc_nolatency
vjournal_status_t steady_publish_and_journal(
    SteadyJournal *jnl,
    FillChan *chan,
    OutWireRing *ring,
    vticks now,
    struct steady_fill_evt evt)
{
    vjournal_status_t rc = vjournal_send_spsc(jnl, now, 1u, chan, evt);
    if (rc != VJOURNAL_OK) {
        return rc;
    }
    const uint8_t ack[4] = { 0x4Fu, 0x4Bu, 0x00u, 0x01u };
    return vjournal_submit_dma(jnl, now, 2u, ring, ack, 4u);
}

vjournal_status_t boot_init_journal_and_snapshot(
    SteadyJournal *jnl,
    FillChan *chan,
    OutWireRing *ring,
    uint8_t *out_wire,
    size_t out_cap,
    size_t *out_len)
{
    vspsc_channel_init(chan);
    vdma_ring_init(ring);
    vjournal_init(jnl, (vticks){ .raw = 0ULL });

    struct steady_fill_evt e = { .order_id = 42u, .fill_qty = 10u };
    vjournal_status_t rc = steady_publish_and_journal(
        jnl, chan, ring, (vticks){ .raw = 100ULL }, e);
    if (rc != VJOURNAL_OK) {
        return rc;
    }
    return vjournal_to_bytes(jnl, out_wire, out_cap, out_len);
}
