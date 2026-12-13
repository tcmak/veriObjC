#pragma once
#include "HftOrderBook.h"

__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface HftReplayer {
@private
    HftOrderBook                  *book;
    struct veriobjc_stack         *replay_arena;
    uint8_t                       *arena_mark;
    struct hft_oo_persisted_state *working_state;
    uint64_t                       last_tick;
    uint64_t                       final_seq;
    uint32_t                       state_build_count;
    uint16_t                       acked_batches;
    bool                           hydrate_from_working_state;
    bool                           has_final_seq;
}
- (bool)initWithBook:(HftOrderBook *)book_obj
               arena:(struct veriobjc_stack *)arena
        initialTicks:(uint64_t)initial_ticks veriObjC(cold);
- (bool)resetAtTick:(uint64_t)initial_ticks veriObjC(cold);
- (bool)prepareFullJournal:(const void *)journal_buf
                       len:(size_t)journal_len
              initialTicks:(uint64_t)initial_ticks
                  outState:(struct hft_oo_persisted_state *)out_state veriObjC(cold);
- (bool)prepareCheckpointJournal:(const void *)journal_buf
                             len:(size_t)journal_len
                    workingState:(struct hft_oo_persisted_state *)io_working_state veriObjC(cold);
- (bool)stepJournalRecord:(const struct veriobjc_journal_record_v1 *)rec veriObjC(cold);
- (bool)applyRecord:(const struct veriobjc_journal_record_v1 *)rec veriObjC(cold);
- (bool)buildFinalState:(struct hft_oo_persisted_state *)out_state veriObjC(cold);
- (uint64_t)lastTick veriObjC(pure, nolatency);
- (uint16_t)ackedBatches veriObjC(pure, nolatency);
- (uint32_t)stateBuildCount veriObjC(pure, nolatency);
@end

// Single thin C adapter required by Stable `<host/journal_replay.h>` (`rt_journal_replay_step_fn`).
// Typed 1-field box avoids casting `void *` directly to `@final` `HftReplayer *` (`VOBJC-DYN-018`).
struct hft_oo_replayer_cb_box {
    HftReplayer *replayer;
};

veriObjC(cold)
static inline bool hft_oo_replayer_step_adapter(
    const struct veriobjc_journal_record_v1 *rec,
    void *ctx
) {
    const struct hft_oo_replayer_cb_box *box = (const struct hft_oo_replayer_cb_box *)ctx;
    return (box && box->replayer) ? [box->replayer applyRecord:rec] : false;
}
