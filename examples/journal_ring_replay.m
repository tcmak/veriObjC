// journal_ring_replay.m — Task 7a.5 Positive Example (<vstd/journal.h>)
// Demonstrates content-addressed SPSC-channel + DMA-ring traffic journaling
// in steady @nolatency code and VOBJ v1 snapshot serialization + validation.
//
// Build:
//   clang-23 -std=gnu23 -O2 -Werror -fblocks \
//            -Xclang -load -Xclang build/libVeriObjCPlugin.so \
//            -Xclang -add-plugin -Xclang veriobjc-check \
//            -I./rt/include -I./vstd/include \
//            -c examples/journal_ring_replay.m \
//            -o build/journal_ring_replay.o

#include "veriobjc_runtime.h"
#include <vstd/channel.h>
#include <vstd/io.h>
#include <vstd/journal.h>

struct __attribute__((annotate("objc_flat"))) trade_cmd_t {
    uint32_t instrument_id;
    int32_t  signed_lots;
};

vspsc_channel_def(TradeCmdChan, struct trade_cmd_t, 8);
vdma_ring_def(OutboundWireRing, 16, 8);
vjournal_def(TrafficJournal16, 16);

veriobjc_nolatency
static vjournal_status_t steady_record_and_emit(
    TrafficJournal16 *jnl,
    TradeCmdChan *chan,
    OutboundWireRing *ring,
    vticks now,
    struct trade_cmd_t cmd)
{
    vjournal_status_t rc = vjournal_send_spsc(jnl, now, 1u, chan, cmd);
    if (rc != VJOURNAL_OK) {
        return rc;
    }
    const uint8_t wire_frame[4] = { 0x54u, 0x52u, 0x44u, 0x01u };
    return vjournal_submit_dma(jnl, now, 2u, ring, wire_frame, 4u);
}

vjournal_status_t run_journal_example_demo(void) {
    TradeCmdChan chan;
    OutboundWireRing ring;
    TrafficJournal16 jnl;

    vspsc_channel_init(&chan);
    vdma_ring_init(&ring);
    vjournal_init(&jnl, (vticks){ .raw = 0ULL });

    struct trade_cmd_t c1 = { .instrument_id = 101u, .signed_lots = 50 };
    vjournal_status_t rc = steady_record_and_emit(
        &jnl, &chan, &ring, (vticks){ .raw = 10ULL }, c1);
    if (rc != VJOURNAL_OK) {
        return rc;
    }

    uint8_t wire_snapshot[1280];
    size_t written = 0u;
    rc = vjournal_to_bytes(&jnl, wire_snapshot, sizeof(wire_snapshot), &written);
    if (rc != VJOURNAL_OK) {
        return rc;
    }

    uint32_t verified_records = 0u;
    uint32_t verified_hash = 0u;
    rc = vjournal_validate_bytes(wire_snapshot, written, &verified_records, &verified_hash);
    if (rc != VJOURNAL_OK || verified_records != 2u || verified_hash != jnl.core.head_hash) {
        return VJOURNAL_ERR_CHAIN_HASH;
    }
    return VJOURNAL_OK;
}

#ifdef VERIOBJC_EXAMPLE_MAIN
int main(void) {
    return (run_journal_example_demo() == VJOURNAL_OK) ? 0 : 1;
}
#endif
