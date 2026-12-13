#include "HftOoPipelineProbe.h"
#include "../../examples/lowlatency/feed_book_pipeline_oo.h"
#include <host/journal_replay.h>

// --- Shared Replay Verification Helpers (Eliminating 11-Site Probe Duplication)

veriObjC(cold, effect_io, effect_blocking)
static bool probe_verify_oo_full_replay_(
    const uint8_t *jnl_vobj,
    size_t jnl_len,
    const uint8_t *final_vobj,
    size_t final_len,
    uint64_t initial_ticks,
    struct hft_oo_persisted_state *out_state,
    uint32_t *out_records_replayed,
    uint32_t *out_state_builds
) {
    static uint8_t mem_rb[8192] veriObjC(aligned(64));
    struct veriobjc_stack arena_rb;
    veriobjc_stack_init(&arena_rb, mem_rb, sizeof(mem_rb));
    HftOrderBook *rb       = veriobjc_alloc_sealed(HftOrderBook, &arena_rb);
    HftReplayer  *replayer = veriobjc_alloc_sealed(HftReplayer, &arena_rb);
    static struct hft_oo_persisted_state local_st;
    struct hft_oo_persisted_state *st_ptr = out_state ? out_state : &local_st;
    if (!replayer ||
        ![replayer initWithBook:rb arena:&arena_rb initialTicks:initial_ticks] ||
        ![replayer prepareFullJournal:jnl_vobj len:jnl_len initialTicks:initial_ticks outState:st_ptr]) {
        return false;
    }
    struct hft_oo_replayer_cb_box box = { .replayer = replayer };
    struct rt_journal_replay_report rep;
    if (rt_journal_replay_and_verify_vobj(
            jnl_vobj, jnl_len, hft_oo_replayer_step_adapter, &box,
            st_ptr, sizeof(*st_ptr), HFT_OO_SCHEMA_VERSION, HFT_OO_BOOK_SNAPSHOT_TAG,
            final_vobj, final_len, &rep) != RT_JOURNAL_REPLAY_OK) {
        return false;
    }
    if (out_records_replayed) {
        *out_records_replayed = rep.records_replayed;
    }
    if (out_state_builds) {
        *out_state_builds = [replayer stateBuildCount];
    }
    return true;
}

veriObjC(cold, effect_io, effect_blocking)
static bool probe_verify_oo_checkpoint_replay_(
    const uint8_t *jnl_vobj,
    size_t jnl_len,
    uint32_t ckpt_seq,
    const uint8_t *ckpt_vobj,
    size_t ckpt_len,
    const uint8_t *final_vobj,
    size_t final_len,
    uint32_t *out_records_replayed,
    uint32_t *out_state_builds
) {
    static uint8_t mem_rb[8192] veriObjC(aligned(64));
    struct veriobjc_stack arena_rb;
    veriobjc_stack_init(&arena_rb, mem_rb, sizeof(mem_rb));
    HftOrderBook *rb       = veriobjc_alloc_sealed(HftOrderBook, &arena_rb);
    HftReplayer  *replayer = veriobjc_alloc_sealed(HftReplayer, &arena_rb);
    static struct hft_oo_persisted_state st_ckpt;
    if (!replayer ||
        ![replayer initWithBook:rb arena:&arena_rb initialTicks:0ULL] ||
        ![replayer prepareCheckpointJournal:jnl_vobj len:jnl_len workingState:&st_ckpt]) {
        return false;
    }
    struct hft_oo_replayer_cb_box box_ckpt = { .replayer = replayer };
    struct rt_journal_replay_report rep;
    if (rt_journal_replay_from_checkpoint_vobj(
            jnl_vobj, jnl_len, ckpt_seq, ckpt_vobj, ckpt_len,
            hft_oo_replayer_step_adapter, &box_ckpt,
            &st_ckpt, sizeof(st_ckpt), HFT_OO_SCHEMA_VERSION, HFT_OO_BOOK_SNAPSHOT_TAG,
            final_vobj, final_len, &rep) != RT_JOURNAL_REPLAY_OK) {
        return false;
    }
    if (out_records_replayed) {
        *out_records_replayed = rep.records_replayed;
    }
    if (out_state_builds) {
        *out_state_builds = [replayer stateBuildCount];
    }
    return true;
}

veriObjC(cold, effect_io, effect_blocking)
static bool probe_export_state_and_journal_(
    HftFeedPipeline *pipeline,
    uint8_t *out_final,
    size_t final_cap,
    size_t *out_final_len,
    uint8_t *out_jnl,
    size_t jnl_cap,
    size_t *out_jnl_len
) {
    return [pipeline serializeStateVobj:out_final cap:final_cap written:out_final_len] &&
           [pipeline exportJournalVobj:out_jnl cap:jnl_cap written:out_jnl_len];
}

// --- Probe Entry Points ----------------------------------------------------

veriObjC(cold, effect_io, effect_blocking)
bool hft_oo_probe_unoverridden_pollable_fails_closed(
    bool *out_poll_returned_err,
    uint32_t *out_poll_err_code,
    bool *out_runloop_step_rejected
) {
    if (!out_poll_returned_err || !out_poll_err_code || !out_runloop_step_rejected) {
        return false;
    }
    static uint8_t arena_mem[HFT_OO_BOOT_ARENA_BYTES] veriObjC(aligned(64));
    struct veriobjc_stack arena;
    veriobjc_stack_init(&arena, arena_mem, sizeof(arena_mem));

    HftOrderBook *book = veriobjc_alloc_sealed(HftOrderBook, &arena);
    HftLedger *ledger = veriobjc_alloc_sealed(HftLedger, &arena);
    HftQuoteTimerPollable *timer_poll =
        veriobjc_alloc_sealed(HftQuoteTimerPollable, &arena);
    HftPollableRunloop *rl =
        veriobjc_alloc_sealed(HftPollableRunloop, &arena);
    if (!book || !ledger || !timer_poll || !rl) {
        return false;
    }
    if (![book initWithArena:&arena startTick:(vticks){ .raw = 100ULL }] ||
        ![ledger initAtTick:(vticks){ .raw = 100ULL }] ||
        ![timer_poll initWithBook:book ledger:ledger]) {
        return false;
    }
    // `HftPollable` is abstract (`VOBJC-DYN-021`, cannot be instantiated directly);
    // corrupt the 16-bit prefix tag to exercise synthesized fail-closed `DefaultBB` dispatch.
    (((struct veriobjc_sealed_header *)timer_poll) - 1)->type_tag = 0x7FFFu;
    HftPollable *sub = timer_poll;
    if (![rl initAtTick:(vticks){ .raw = 100ULL }] ||
        ![rl registerPollable:sub budget:4u]) {
        return false;
    }

    HftPollable *base_ptr = sub;
    HftPollResult poll_res = [base_ptr poll:(vticks){ .raw = 105ULL } budget:4u];
    *out_poll_returned_err = !vresult_is_ok(poll_res);
    *out_poll_err_code     = poll_res.err;

    struct vrunloop_step_result tr;
    HftStepResult step_res = [rl stepAt:(vticks){ .raw = 105ULL } trace:&tr];
    *out_runloop_step_rejected = !vresult_is_ok(step_res);
    return true;
}

veriObjC(cold, effect_io, effect_blocking)
bool hft_oo_probe_run_reference_feed(
    uint8_t *out_jnl,
    size_t jnl_cap,
    size_t *out_jnl_len,
    uint8_t *out_ckpt,
    size_t ckpt_cap,
    size_t *out_ckpt_len,
    uint8_t *out_final,
    size_t final_cap,
    size_t *out_final_len,
    uint64_t *out_ckpt_seq
) {
    if (!out_jnl || !out_jnl_len || !out_ckpt || !out_ckpt_len ||
        !out_final || !out_final_len || !out_ckpt_seq) {
        return false;
    }
    static uint8_t arena_backing[HFT_OO_BOOT_ARENA_BYTES] veriObjC(aligned(64));
    varena_cap boot_cap;
    struct veriobjc_stack boot_arena;
    if (!hft_oo_bind_pinned_arena(arena_backing, sizeof(arena_backing), &boot_cap, &boot_arena)) {
        return false;
    }
    VVirtualClock *vclk = veriobjc_alloc_sealed(VVirtualClock, &boot_arena);
    if (!vclk) {
        return false;
    }
    [vclk initAtTicks:1000ULL];
    HftFeedPipeline *pipeline =
        hft_oo_create_pipeline(&boot_arena, boot_cap, vclk, 1000ULL);
    if (!pipeline) {
        return false;
    }

    [vclk advanceBy:10ULL];
    if (!hft_step_ok([pipeline enqueueWireFrame:(struct hft_wire_frame){
            .order_id      = 101ULL,
            .ttl_ticks     = 40ULL,
            .price_ticks   = 10000u,
            .qty_lots      = 50u,
            .msg_kind      = HFT_MSG_ADD_BID,
            .instrument_id = 1u,
            .wire_seq      = 1u }]) ||
        !hft_step_ok([pipeline enqueueWireFrame:(struct hft_wire_frame){
            .order_id      = 102ULL,
            .ttl_ticks     = 200ULL,
            .price_ticks   = 10005u,
            .qty_lots      = 40u,
            .msg_kind      = HFT_MSG_ADD_ASK,
            .instrument_id = 1u,
            .wire_seq      = 2u }]) ||
        !hft_step_ok([pipeline stepSteady])) {
        return false;
    }

    [vclk advanceBy:10ULL];
    if (!hft_step_ok([pipeline enqueueWireFrame:(struct hft_wire_frame){
            .order_id      = 103ULL,
            .ttl_ticks     = 200ULL,
            .price_ticks   = 10002u,
            .qty_lots      = 30u,
            .msg_kind      = HFT_MSG_ADD_BID,
            .instrument_id = 1u,
            .wire_seq      = 3u }]) ||
        !hft_step_ok([pipeline enqueueWireFrame:(struct hft_wire_frame){
            .order_id      = 102ULL,
            .ttl_ticks     = 0ULL,
            .price_ticks   = 10005u,
            .qty_lots      = 60u,
            .msg_kind      = HFT_MSG_MODIFY_QTY,
            .instrument_id = 1u,
            .wire_seq      = 4u }]) ||
        !hft_step_ok([pipeline stepSteady])) {
        return false;
    }

    if (![pipeline markCheckpointSteady:out_ckpt
                                    cap:ckpt_cap
                                written:out_ckpt_len
                                    seq:out_ckpt_seq]) {
        return false;
    }

    [vclk advanceBy:10ULL];
    if (!hft_step_ok([pipeline hotStep:(struct hft_wire_frame){
            .order_id      = 103ULL,
            .ttl_ticks     = 0ULL,
            .price_ticks   = 10002u,
            .qty_lots      = 20u,
            .msg_kind      = HFT_MSG_TRADE,
            .instrument_id = 1u,
            .wire_seq      = 5u }])) {
        return false;
    }

    uint32_t cold_done = 0u;
    if (![pipeline drainColdAuditOnce:&cold_done] || cold_done == 0u) {
        return false;
    }

    [vclk advanceBy:30ULL];
    if (!hft_step_ok([pipeline hotStep:(struct hft_wire_frame){
            .order_id      = 103ULL,
            .ttl_ticks     = 0ULL,
            .price_ticks   = 0u,
            .qty_lots      = 0u,
            .msg_kind      = HFT_MSG_CANCEL,
            .instrument_id = 1u,
            .wire_seq      = 6u }])) {
        return false;
    }

    if (!probe_export_state_and_journal_(
            pipeline, out_final, final_cap, out_final_len,
            out_jnl, jnl_cap, out_jnl_len)) {
        return false;
    }

    return probe_verify_oo_full_replay_(
               out_jnl, *out_jnl_len, out_final, *out_final_len, 1000ULL, NULL, NULL, NULL) &&
           probe_verify_oo_checkpoint_replay_(
               out_jnl, *out_jnl_len, (uint32_t)(*out_ckpt_seq), out_ckpt, *out_ckpt_len,
               out_final, *out_final_len, NULL, NULL);
}

veriObjC(cold, effect_io, effect_blocking)
bool hft_oo_probe_run_nine_orders_and_replay(
    struct hft_oo_probe_nine_report *out_rep
) {
    if (!out_rep) {
        return false;
    }
    __builtin_memset(out_rep, 0, sizeof(*out_rep));

    static uint8_t arena_backing[HFT_OO_BOOT_ARENA_BYTES] veriObjC(aligned(64));
    varena_cap boot_cap;
    struct veriobjc_stack boot_arena;
    if (!hft_oo_bind_pinned_arena(arena_backing, sizeof(arena_backing), &boot_cap, &boot_arena)) {
        return false;
    }
    VVirtualClock *vclk = veriobjc_alloc_sealed(VVirtualClock, &boot_arena);
    if (!vclk) {
        return false;
    }
    [vclk initAtTicks:4000ULL];
    HftFeedPipeline *pipeline =
        hft_oo_create_pipeline(&boot_arena, boot_cap, vclk, 4000ULL);
    if (!pipeline) {
        return false;
    }

    [vclk advanceBy:10ULL];
    for (uint32_t i = 0u; i < 5u; ++i) {
        bool is_bid = (i & 1u) == 0u;
        if (!hft_step_ok([pipeline enqueueWireFrame:(struct hft_wire_frame){
                .order_id      = 500ULL + (uint64_t)i,
                .ttl_ticks     = 1000ULL,
                .price_ticks   = is_bid ? (10010u + i) : (10210u + i),
                .qty_lots      = 20u + i,
                .msg_kind      = is_bid ? HFT_MSG_ADD_BID : HFT_MSG_ADD_ASK,
                .instrument_id = 1u,
                .wire_seq      = i + 1u }])) {
            return false;
        }
    }
    if (!hft_step_ok([pipeline stepSteady])) {
        return false;
    }

    static uint8_t mid_vobj[2048] veriObjC(aligned(8));
    size_t mid_len = 0u;
    uint64_t ckpt_seq = 0ULL;
    if (![pipeline markCheckpointSteady:mid_vobj
                                    cap:sizeof(mid_vobj)
                                written:&mid_len
                                    seq:&ckpt_seq]) {
        return false;
    }

    [vclk advanceBy:10ULL];
    for (uint32_t i = 5u; i < 9u; ++i) {
        bool is_bid = (i == 8u) || ((i & 1u) == 0u);
        uint32_t px = (i == 8u) ? 10099u : (is_bid ? (10010u + i) : (10210u + i));
        if (!hft_step_ok([pipeline enqueueWireFrame:(struct hft_wire_frame){
                .order_id      = 500ULL + (uint64_t)i,
                .ttl_ticks     = 1000ULL,
                .price_ticks   = px,
                .qty_lots      = 20u + i,
                .msg_kind      = is_bid ? HFT_MSG_ADD_BID : HFT_MSG_ADD_ASK,
                .instrument_id = 1u,
                .wire_seq      = i + 1u }])) {
            return false;
        }
    }
    if (!hft_step_ok([pipeline stepSteady])) {
        return false;
    }

    struct hft_book_snapshot_v1 live_snap;
    if (![pipeline computeSnapshot:&live_snap]) {
        return false;
    }
    out_rep->live_active_orders  = live_snap.active_order_count;
    out_rep->live_best_bid_ticks = live_snap.best_bid_ticks;

    uint8_t small_buf[256] veriObjC(aligned(8));
    size_t small_len = 0u;
    out_rep->serialize_rejected_undersized_buf =
        ![pipeline serializeStateVobj:small_buf cap:sizeof(small_buf) written:&small_len];

    static uint8_t final_vobj[2048] veriObjC(aligned(8));
    size_t final_len = 0u;
    static uint8_t jnl_vobj[8192] veriObjC(aligned(8));
    size_t jnl_len = 0u;
    if (!probe_export_state_and_journal_(
            pipeline, final_vobj, sizeof(final_vobj), &final_len,
            jnl_vobj, sizeof(jnl_vobj), &jnl_len)) {
        return false;
    }

    static struct hft_oo_persisted_state full_st;
    if (probe_verify_oo_full_replay_(
            jnl_vobj, jnl_len, final_vobj, final_len, 4000ULL,
            &full_st, &out_rep->full_records_replayed, &out_rep->full_state_builds)) {
        out_rep->full_replay_ok          = true;
        out_rep->replayed_active_orders  = full_st.summary.active_order_count;
        out_rep->replayed_best_bid_ticks = full_st.summary.best_bid_ticks;
    }
    out_rep->ckpt_replay_ok = probe_verify_oo_checkpoint_replay_(
        jnl_vobj, jnl_len, (uint32_t)ckpt_seq, mid_vobj, mid_len,
        final_vobj, final_len, &out_rep->ckpt_records_replayed, &out_rep->ckpt_state_builds);
    return true;
}

veriObjC(cold, effect_io, effect_blocking)
bool hft_oo_probe_run_full_book_and_journal_error_checks(
    struct hft_oo_probe_capacity_report *out_rep
) {
    if (!out_rep) {
        return false;
    }
    __builtin_memset(out_rep, 0, sizeof(*out_rep));
    out_rep->max_orders_constant = HFT_OO_MAX_ORDERS;

    static uint8_t arena_backing[HFT_OO_BOOT_ARENA_BYTES] veriObjC(aligned(64));
    varena_cap boot_cap;
    struct veriobjc_stack boot_arena;
    if (!hft_oo_bind_pinned_arena(arena_backing, sizeof(arena_backing), &boot_cap, &boot_arena)) {
        return false;
    }
    VVirtualClock *vclk = veriobjc_alloc_sealed(VVirtualClock, &boot_arena);
    if (!vclk) {
        return false;
    }
    [vclk initAtTicks:8000ULL];
    HftFeedPipeline *pipeline =
        hft_oo_create_pipeline(&boot_arena, boot_cap, vclk, 8000ULL);
    if (!pipeline) {
        return false;
    }

    uint32_t seq = 1u;
    for (uint32_t batch = 0u; batch < 8u; ++batch) {
        [vclk advanceBy:5ULL];
        for (uint32_t j = 0u; j < 8u; ++j) {
            uint32_t idx = batch * 8u + j;
            bool is_bid = (idx & 1u) == 0u;
            if (!hft_step_ok([pipeline enqueueWireFrame:(struct hft_wire_frame){
                    .order_id      = 1000ULL + (uint64_t)idx,
                    .ttl_ticks     = 0ULL,
                    .price_ticks   = is_bid ? (9000u + idx) : (9500u + idx),
                    .qty_lots      = 10u,
                    .msg_kind      = is_bid ? HFT_MSG_ADD_BID : HFT_MSG_ADD_ASK,
                    .instrument_id = 1u,
                    .wire_seq      = seq++ }])) {
                return false;
            }
        }
        if (!hft_step_ok([pipeline stepSteady])) {
            return false;
        }
    }

    [vclk advanceBy:5ULL];
    if (!hft_step_ok([pipeline enqueueWireFrame:(struct hft_wire_frame){
            .order_id      = 9999ULL,
            .ttl_ticks     = 0ULL,
            .price_ticks   = 9100u,
            .qty_lots      = 15u,
            .msg_kind      = HFT_MSG_ADD_BID,
            .instrument_id = 1u,
            .wire_seq      = seq++ }]) ||
        !hft_step_ok([pipeline enqueueWireFrame:(struct hft_wire_frame){
            .order_id      = 9998ULL,
            .ttl_ticks     = 0ULL,
            .price_ticks   = 9101u,
            .qty_lots      = 25u,
            .msg_kind      = HFT_MSG_ADD_BID,
            .instrument_id = 1u,
            .wire_seq      = seq++ }]) ||
        !hft_step_ok([pipeline stepSteady])) {
        return false;
    }

    struct hft_book_snapshot_v1 live_snap;
    if (![pipeline computeSnapshot:&live_snap]) {
        return false;
    }
    out_rep->live_active_orders = live_snap.active_order_count;
    out_rep->rejected_adds      = [pipeline rejectedAddCount];

    static uint8_t final_vobj[2048] veriObjC(aligned(8));
    size_t final_len = 0u;
    static uint8_t jnl_vobj[16384] veriObjC(aligned(8));
    size_t jnl_len = 0u;
    if (!probe_export_state_and_journal_(
            pipeline, final_vobj, sizeof(final_vobj), &final_len,
            jnl_vobj, sizeof(jnl_vobj), &jnl_len)) {
        return false;
    }

    static struct hft_oo_persisted_state replay_st;
    if (probe_verify_oo_full_replay_(
            jnl_vobj, jnl_len, final_vobj, final_len, 8000ULL, &replay_st, NULL, NULL)) {
        out_rep->full_book_replay_ok    = true;
        out_rep->replayed_active_orders = replay_st.summary.active_order_count;
    }

    {
        static uint8_t direct_mem[8192] veriObjC(aligned(64));
        struct veriobjc_stack direct_arena;
        veriobjc_stack_init(&direct_arena, direct_mem, sizeof(direct_mem));
        HftOrderBook *direct_book = veriobjc_alloc_sealed(HftOrderBook, &direct_arena);
        if (!direct_book || ![direct_book initWithArena:&direct_arena startTick:(vticks){ .raw = 8000ULL }]) {
            return false;
        }
        for (uint32_t idx = 0u; idx < HFT_OO_MAX_ORDERS; ++idx) {
            HftBookAddResult ar = [direct_book addOrder:(struct hft_ev_add_payload){
                                                            .order_id    = 1000ULL + (uint64_t)idx,
                                                            .ttl_ticks   = 0ULL,
                                                            .price_ticks = 9000u + idx,
                                                            .qty_lots    = 10u }
                                                   side:HFT_SIDE_BID
                                                     at:(vticks){ .raw = 8010ULL }];
            if (!vresult_is_ok(ar)) {
                return false;
            }
            (void)vresult_unwrap_checked(ar);
        }
        HftBookAddResult direct_res = [direct_book addOrder:(struct hft_ev_add_payload){
                                                                .order_id    = 9997ULL,
                                                                .ttl_ticks   = 0ULL,
                                                                .price_ticks = 9102u,
                                                                .qty_lots    = 15u }
                                                       side:HFT_SIDE_BID
                                                         at:(vticks){ .raw = 8050ULL }];
        out_rep->direct_add_when_full_returned_err =
            (!vresult_is_ok(direct_res) && direct_res.err == HFT_BOOK_ERR_CAPACITY_FULL);
    }

    for (uint32_t step = 0u; step < HFT_OO_JOURNAL_RECORD_CAP + 8u; ++step) {
        [vclk advanceBy:1ULL];
        if (!hft_step_ok([pipeline enqueueWireFrame:(struct hft_wire_frame){
                .order_id      = 1000ULL,
                .ttl_ticks     = 0ULL,
                .price_ticks   = 9000u,
                .qty_lots      = 11u + step,
                .msg_kind      = HFT_MSG_MODIFY_QTY,
                .instrument_id = 1u,
                .wire_seq      = seq++ }])) {
            return false;
        }
        HftStepResult st = [pipeline stepSteady];
        if (!vresult_is_ok(st)) {
            out_rep->step_failed_closed_on_journal_full = (st.err == HFT_POLL_ERR_JOURNAL_FULL);
            break;
        }
    }
    return true;
}

veriObjC(cold, effect_io, effect_blocking)
bool hft_oo_probe_sweep_a2_64bit_order_ids(struct hft_oo_probe_a2_report *out_rep) {
    if (!out_rep) {
        return false;
    }
    __builtin_memset(out_rep, 0, sizeof(*out_rep));

    static uint8_t arena_backing[HFT_OO_BOOT_ARENA_BYTES] veriObjC(aligned(64));
    varena_cap boot_cap;
    struct veriobjc_stack boot_arena;
    if (!hft_oo_bind_pinned_arena(arena_backing, sizeof(arena_backing), &boot_cap, &boot_arena)) {
        return false;
    }
    VVirtualClock *vclk = veriobjc_alloc_sealed(VVirtualClock, &boot_arena);
    if (!vclk) {
        return false;
    }
    [vclk initAtTicks:10000ULL];
    HftFeedPipeline *pipeline =
        hft_oo_create_pipeline(&boot_arena, boot_cap, vclk, 10000ULL);
    if (!pipeline) {
        return false;
    }

    const uint64_t id_a = 0x000000010000002AULL;
    const uint64_t id_b = 0x000000020000002AULL;
    [vclk advanceBy:10ULL];
    if (!hft_step_ok([pipeline enqueueWireFrame:(struct hft_wire_frame){
            .order_id = id_a, .ttl_ticks = 500ULL, .price_ticks = 10010u,
            .qty_lots = 30u, .msg_kind = HFT_MSG_ADD_BID, .instrument_id = 1u, .wire_seq = 1u }]) ||
        !hft_step_ok([pipeline enqueueWireFrame:(struct hft_wire_frame){
            .order_id = id_b, .ttl_ticks = 500ULL, .price_ticks = 10020u,
            .qty_lots = 50u, .msg_kind = HFT_MSG_ADD_BID, .instrument_id = 1u, .wire_seq = 2u }]) ||
        !hft_step_ok([pipeline stepSteady])) {
        return false;
    }

    static uint8_t mid_vobj[4096] veriObjC(aligned(8));
    size_t mid_len = 0u;
    uint64_t ckpt_seq = 0ULL;
    if (![pipeline markCheckpointSteady:mid_vobj
                                    cap:sizeof(mid_vobj)
                                written:&mid_len
                                    seq:&ckpt_seq]) {
        return false;
    }

    [vclk advanceBy:10ULL];
    if (!hft_step_ok([pipeline hotStep:(struct hft_wire_frame){
            .order_id = id_b, .ttl_ticks = 0ULL, .price_ticks = 0u,
            .qty_lots = 0u, .msg_kind = HFT_MSG_CANCEL, .instrument_id = 1u, .wire_seq = 3u }])) {
        return false;
    }

    struct hft_book_snapshot_v1 snap;
    if (![pipeline computeSnapshot:&snap]) {
        return false;
    }
    out_rep->live_active_orders  = snap.active_order_count;
    out_rep->live_best_bid_ticks = snap.best_bid_ticks;

    static uint8_t final_vobj[4096] veriObjC(aligned(8));
    size_t final_len = 0u;
    static uint8_t jnl_vobj[16384] veriObjC(aligned(8));
    size_t jnl_len = 0u;
    if (!probe_export_state_and_journal_(
            pipeline, final_vobj, sizeof(final_vobj), &final_len,
            jnl_vobj, sizeof(jnl_vobj), &jnl_len)) {
        return false;
    }

    out_rep->full_replay_ok = probe_verify_oo_full_replay_(
        jnl_vobj, jnl_len, final_vobj, final_len, 10000ULL, NULL, NULL, NULL);
    out_rep->ckpt_replay_ok = probe_verify_oo_checkpoint_replay_(
        jnl_vobj, jnl_len, (uint32_t)ckpt_seq, mid_vobj, mid_len, final_vobj, final_len, NULL, NULL);
    return true;
}

veriObjC(cold, effect_io, effect_blocking)
bool hft_oo_probe_sweep_a3_journal_first_invariants(struct hft_oo_probe_a3_report *out_rep) {
    if (!out_rep) {
        return false;
    }
    __builtin_memset(out_rep, 0, sizeof(*out_rep));

    // Sub-test 1: Capacity-rejected 65th ADD is journaled so replay re-derives the same count.
    {
        static uint8_t arena_backing[HFT_OO_BOOT_ARENA_BYTES] veriObjC(aligned(64));
        varena_cap boot_cap;
        struct veriobjc_stack boot_arena;
        if (!hft_oo_bind_pinned_arena(arena_backing, sizeof(arena_backing), &boot_cap, &boot_arena)) {
            return false;
        }
        VVirtualClock *vclk = veriobjc_alloc_sealed(VVirtualClock, &boot_arena);
        if (!vclk) {
            return false;
        }
        [vclk initAtTicks:12000ULL];
        HftFeedPipeline *pipeline =
            hft_oo_create_pipeline(&boot_arena, boot_cap, vclk, 12000ULL);
        if (!pipeline) {
            return false;
        }
        uint32_t seq = 1u;
        for (uint32_t batch = 0u; batch < 8u; ++batch) {
            [vclk advanceBy:5ULL];
            for (uint32_t j = 0u; j < 8u; ++j) {
                uint32_t idx = batch * 8u + j;
                if (!hft_step_ok([pipeline enqueueWireFrame:(struct hft_wire_frame){
                        .order_id = 2000ULL + idx, .ttl_ticks = 0ULL, .price_ticks = 9000u + idx,
                        .qty_lots = 10u, .msg_kind = HFT_MSG_ADD_BID, .instrument_id = 1u, .wire_seq = seq++ }])) {
                    return false;
                }
            }
            if (!hft_step_ok([pipeline stepSteady])) {
                return false;
            }
        }
        [vclk advanceBy:5ULL];
        if (!hft_step_ok([pipeline hotStep:(struct hft_wire_frame){
                .order_id = 9999ULL, .ttl_ticks = 0ULL, .price_ticks = 9500u,
                .qty_lots = 10u, .msg_kind = HFT_MSG_ADD_BID, .instrument_id = 1u, .wire_seq = seq++ }])) {
            return false;
        }
        out_rep->live_rejected_adds = [pipeline rejectedAddCount];

        static uint8_t final_vobj[4096] veriObjC(aligned(8));
        size_t final_len = 0u;
        static uint8_t jnl_vobj[32768] veriObjC(aligned(8));
        size_t jnl_len = 0u;
        if (!probe_export_state_and_journal_(
                pipeline, final_vobj, sizeof(final_vobj), &final_len,
                jnl_vobj, sizeof(jnl_vobj), &jnl_len)) {
            return false;
        }

        static struct hft_oo_persisted_state st_rb;
        out_rep->rejected_add_replay_matches = probe_verify_oo_full_replay_(
            jnl_vobj, jnl_len, final_vobj, final_len, 12000ULL, &st_rb, NULL, NULL);
        out_rep->replayed_rejected_adds = st_rb.capacity_rejected_adds + st_rb.timer_refused_adds;
    }

    // Sub-test 2: Failed journal append never leaves unjournaled book mutations.
    {
        static uint8_t arena_backing[HFT_OO_BOOT_ARENA_BYTES] veriObjC(aligned(64));
        varena_cap boot_cap;
        struct veriobjc_stack boot_arena;
        if (!hft_oo_bind_pinned_arena(arena_backing, sizeof(arena_backing), &boot_cap, &boot_arena)) {
            return false;
        }
        VVirtualClock *vclk = veriobjc_alloc_sealed(VVirtualClock, &boot_arena);
        if (!vclk) {
            return false;
        }
        [vclk initAtTicks:15000ULL];
        HftFeedPipeline *pipeline =
            hft_oo_create_pipeline(&boot_arena, boot_cap, vclk, 15000ULL);
        if (!pipeline) {
            return false;
        }
        uint32_t seq = 1u;
        [vclk advanceBy:1ULL];
        if (!hft_step_ok([pipeline hotStep:(struct hft_wire_frame){
                .order_id = 3001ULL, .ttl_ticks = 0ULL, .price_ticks = 9000u,
                .qty_lots = 10u, .msg_kind = HFT_MSG_ADD_BID, .instrument_id = 1u, .wire_seq = seq++ }])) {
            return false;
        }
        bool saw_fail = false;
        for (uint32_t k = 0u; k < HFT_OO_JOURNAL_RECORD_CAP + 8u; ++k) {
            [vclk advanceBy:1ULL];
            if (!hft_step_ok([pipeline enqueueWireFrame:(struct hft_wire_frame){
                    .order_id = 3001ULL, .ttl_ticks = 0ULL, .price_ticks = 9000u,
                    .qty_lots = 11u + (k & 31u), .msg_kind = HFT_MSG_MODIFY_QTY,
                    .instrument_id = 1u, .wire_seq = seq++ }]) ||
                !hft_step_ok([pipeline enqueueWireFrame:(struct hft_wire_frame){
                    .order_id = 4000ULL + k, .ttl_ticks = 0ULL, .price_ticks = 9010u + (k & 31u),
                    .qty_lots = 5u, .msg_kind = HFT_MSG_ADD_ASK,
                    .instrument_id = 1u, .wire_seq = seq++ }])) {
                return false;
            }
            if (!hft_step_ok([pipeline stepSteady])) {
                saw_fail = true;
                break;
            }
        }
        static uint8_t final_vobj[4096] veriObjC(aligned(8));
        size_t final_len = 0u;
        static uint8_t jnl_vobj[HFT_OO_JOURNAL_TAPE_CAP] veriObjC(aligned(8));
        size_t jnl_len = 0u;
        if (!probe_export_state_and_journal_(
                pipeline, final_vobj, sizeof(final_vobj), &final_len,
                jnl_vobj, sizeof(jnl_vobj), &jnl_len)) {
            return false;
        }
        out_rep->failed_append_replay_matches_live =
            saw_fail && probe_verify_oo_full_replay_(
                jnl_vobj, jnl_len, final_vobj, final_len, 15000ULL, NULL, NULL, NULL);
    }
    return true;
}

veriObjC(cold, effect_io, effect_blocking)
bool hft_oo_probe_sweep_a4_timer_refusal_fails_add(struct hft_oo_probe_a4_report *out_rep) {
    if (!out_rep) {
        return false;
    }
    __builtin_memset(out_rep, 0, sizeof(*out_rep));

    static uint8_t arena_backing[HFT_OO_BOOT_ARENA_BYTES] veriObjC(aligned(64));
    varena_cap boot_cap;
    struct veriobjc_stack boot_arena;
    if (!hft_oo_bind_pinned_arena(arena_backing, sizeof(arena_backing), &boot_cap, &boot_arena)) {
        return false;
    }
    VVirtualClock *vclk = veriobjc_alloc_sealed(VVirtualClock, &boot_arena);
    if (!vclk) {
        return false;
    }
    [vclk initAtTicks:20000ULL];
    HftFeedPipeline *pipeline =
        hft_oo_create_pipeline(&boot_arena, boot_cap, vclk, 20000ULL);
    if (!pipeline) {
        return false;
    }

    [vclk advanceBy:5ULL];
    if (!hft_step_ok([pipeline hotStep:(struct hft_wire_frame){
            .order_id = 777ULL, .ttl_ticks = 100000ULL, .price_ticks = 10050u,
            .qty_lots = 20u, .msg_kind = HFT_MSG_ADD_BID, .instrument_id = 1u, .wire_seq = 1u }])) {
        return false;
    }

    struct hft_book_snapshot_v1 snap;
    if (![pipeline computeSnapshot:&snap]) {
        return false;
    }
    out_rep->live_active_orders = snap.active_order_count;
    out_rep->live_rejected_adds = [pipeline rejectedAddCount];

    static uint8_t final_vobj[4096] veriObjC(aligned(8));
    size_t final_len = 0u;
    static uint8_t jnl_vobj[16384] veriObjC(aligned(8));
    size_t jnl_len = 0u;
    if (!probe_export_state_and_journal_(
            pipeline, final_vobj, sizeof(final_vobj), &final_len,
            jnl_vobj, sizeof(jnl_vobj), &jnl_len)) {
        return false;
    }

    out_rep->replay_ok = probe_verify_oo_full_replay_(
        jnl_vobj, jnl_len, final_vobj, final_len, 20000ULL, NULL, NULL, NULL);
    return true;
}

veriObjC(cold, effect_io, effect_blocking)
bool hft_oo_probe_sweep_a6_unknown_modify_and_cancel(struct hft_oo_probe_a6_report *out_rep) {
    if (!out_rep) {
        return false;
    }
    __builtin_memset(out_rep, 0, sizeof(*out_rep));

    static uint8_t arena_backing[HFT_OO_BOOT_ARENA_BYTES] veriObjC(aligned(64));
    varena_cap boot_cap;
    struct veriobjc_stack boot_arena;
    if (!hft_oo_bind_pinned_arena(arena_backing, sizeof(arena_backing), &boot_cap, &boot_arena)) {
        return false;
    }
    VVirtualClock *vclk = veriobjc_alloc_sealed(VVirtualClock, &boot_arena);
    if (!vclk) {
        return false;
    }
    [vclk initAtTicks:25000ULL];
    HftFeedPipeline *pipeline =
        hft_oo_create_pipeline(&boot_arena, boot_cap, vclk, 25000ULL);
    if (!pipeline) {
        return false;
    }

    [vclk advanceBy:5ULL];
    if (!hft_step_ok([pipeline enqueueWireFrame:(struct hft_wire_frame){
            .order_id = 77777ULL, .ttl_ticks = 0ULL, .price_ticks = 10010u,
            .qty_lots = 25u, .msg_kind = HFT_MSG_MODIFY_QTY, .instrument_id = 1u, .wire_seq = 1u }]) ||
        !hft_step_ok([pipeline enqueueWireFrame:(struct hft_wire_frame){
            .order_id = 88888ULL, .ttl_ticks = 0ULL, .price_ticks = 0u,
            .qty_lots = 0u, .msg_kind = HFT_MSG_CANCEL, .instrument_id = 1u, .wire_seq = 2u }]) ||
        !hft_step_ok([pipeline stepSteady])) {
        return false;
    }

    out_rep->live_unknown_modifies = [pipeline unknownModifyCount];
    out_rep->live_unknown_cancels  = [pipeline unknownCancelCount];

    static uint8_t final_vobj[4096] veriObjC(aligned(8));
    size_t final_len = 0u;
    static uint8_t jnl_vobj[16384] veriObjC(aligned(8));
    size_t jnl_len = 0u;
    if (!probe_export_state_and_journal_(
            pipeline, final_vobj, sizeof(final_vobj), &final_len,
            jnl_vobj, sizeof(jnl_vobj), &jnl_len)) {
        return false;
    }

    static struct hft_oo_persisted_state st_rb;
    out_rep->replay_ok = probe_verify_oo_full_replay_(
        jnl_vobj, jnl_len, final_vobj, final_len, 25000ULL, &st_rb, NULL, NULL);
    out_rep->replayed_unknown_modifies = st_rb.unknown_modify_count;
    out_rep->replayed_unknown_cancels  = st_rb.unknown_cancel_count;
    return true;
}

veriObjC(cold, effect_io, effect_blocking)
bool hft_oo_probe_sweep_a1_slot_reclamation_65_cycles(struct hft_oo_probe_a1_report *out_rep) {
    if (!out_rep) {
        return false;
    }
    __builtin_memset(out_rep, 0, sizeof(*out_rep));

    static uint8_t arena_backing[HFT_OO_BOOT_ARENA_BYTES] veriObjC(aligned(64));
    varena_cap boot_cap;
    struct veriobjc_stack boot_arena;
    if (!hft_oo_bind_pinned_arena(arena_backing, sizeof(arena_backing), &boot_cap, &boot_arena)) {
        return false;
    }
    VVirtualClock *vclk = veriobjc_alloc_sealed(VVirtualClock, &boot_arena);
    if (!vclk) {
        return false;
    }
    [vclk initAtTicks:30000ULL];
    HftFeedPipeline *pipeline =
        hft_oo_create_pipeline(&boot_arena, boot_cap, vclk, 30000ULL);
    if (!pipeline) {
        return false;
    }

    static uint8_t mid_vobj[4096] veriObjC(aligned(8));
    size_t mid_len = 0u;
    uint64_t ckpt_seq = 0ULL;

    uint32_t seq = 1u;
    for (uint32_t group = 0u; group < 16u; ++group) {
        [vclk advanceBy:5ULL];
        for (uint32_t k = 0u; k < 4u; ++k) {
            uint64_t oid = 50001ULL + (uint64_t)(group * 4u + k);
            if (!hft_step_ok([pipeline enqueueWireFrame:(struct hft_wire_frame){
                    .order_id = oid, .ttl_ticks = 200ULL, .price_ticks = 10100u + k,
                    .qty_lots = 15u, .msg_kind = HFT_MSG_ADD_BID, .instrument_id = 1u, .wire_seq = seq++ }]) ||
                !hft_step_ok([pipeline enqueueWireFrame:(struct hft_wire_frame){
                    .order_id = oid, .ttl_ticks = 0ULL, .price_ticks = 0u,
                    .qty_lots = 0u, .msg_kind = HFT_MSG_CANCEL, .instrument_id = 1u, .wire_seq = seq++ }])) {
                return false;
            }
        }
        if (!hft_step_ok([pipeline stepSteady])) {
            return false;
        }
        if (group == 7u &&
            ![pipeline markCheckpointSteady:mid_vobj
                                        cap:sizeof(mid_vobj)
                                    written:&mid_len
                                        seq:&ckpt_seq]) {
            return false;
        }
    }

    [vclk advanceBy:5ULL];
    if (!hft_step_ok([pipeline hotStep:(struct hft_wire_frame){
            .order_id = 50065ULL, .ttl_ticks = 200ULL, .price_ticks = 10555u,
            .qty_lots = 42u, .msg_kind = HFT_MSG_ADD_BID, .instrument_id = 1u, .wire_seq = seq++ }])) {
        return false;
    }

    struct hft_book_snapshot_v1 snap;
    if (![pipeline computeSnapshot:&snap]) {
        return false;
    }
    out_rep->live_active_orders  = snap.active_order_count;
    out_rep->live_best_bid_ticks = snap.best_bid_ticks;

    static uint8_t final_vobj[4096] veriObjC(aligned(8));
    size_t final_len = 0u;
    static uint8_t jnl_vobj[32768] veriObjC(aligned(8));
    size_t jnl_len = 0u;
    if (!probe_export_state_and_journal_(
            pipeline, final_vobj, sizeof(final_vobj), &final_len,
            jnl_vobj, sizeof(jnl_vobj), &jnl_len)) {
        return false;
    }

    out_rep->full_replay_ok = probe_verify_oo_full_replay_(
        jnl_vobj, jnl_len, final_vobj, final_len, 30000ULL, NULL, NULL, NULL);
    out_rep->ckpt_replay_ok = probe_verify_oo_checkpoint_replay_(
        jnl_vobj, jnl_len, (uint32_t)ckpt_seq, mid_vobj, mid_len, final_vobj, final_len, NULL, NULL);
    return true;
}

veriObjC(cold, effect_io, effect_blocking)
bool hft_oo_probe_sweep_b8_error_protocol(struct hft_oo_probe_b8_report *out_rep) {
    if (!out_rep) {
        return false;
    }
    __builtin_memset(out_rep, 0, sizeof(*out_rep));

    {
        static uint8_t arena_mem[HFT_OO_BOOT_ARENA_BYTES] veriObjC(aligned(64));
        struct veriobjc_stack arena;
        veriobjc_stack_init(&arena, arena_mem, sizeof(arena_mem));
        HftOrderBook *book = veriobjc_alloc_sealed(HftOrderBook, &arena);
        HftLedger *ledger = veriobjc_alloc_sealed(HftLedger, &arena);
        HftQuoteTimerPollable *timer_poll =
            veriobjc_alloc_sealed(HftQuoteTimerPollable, &arena);
        HftPollableRunloop *rl =
            veriobjc_alloc_sealed(HftPollableRunloop, &arena);
        if (!book || !ledger || !timer_poll || !rl ||
            ![book initWithArena:&arena startTick:(vticks){ .raw = 100ULL }] ||
            ![ledger initAtTick:(vticks){ .raw = 100ULL }] ||
            ![timer_poll initWithBook:book ledger:ledger]) {
            return false;
        }
        (((struct veriobjc_sealed_header *)timer_poll) - 1)->type_tag = 0x7FFFu;
        HftPollable *sub = timer_poll;
        if (![rl initAtTick:(vticks){ .raw = 100ULL }] ||
            ![rl registerPollable:sub budget:4u]) {
            return false;
        }
        struct vrunloop_step_result tr;
        HftStepResult r_inv = [rl stepAt:(vticks){ .raw = 105ULL } trace:&tr];
        HftStepResult r_reg = [rl stepAt:(vticks){ .raw = 90ULL } trace:&tr];
        out_rep->invalid_state_step_err    = !vresult_is_ok(r_inv) ? r_inv.err : 0u;
        out_rep->clock_regression_step_err = !vresult_is_ok(r_reg) ? r_reg.err : 0u;
    }

    {
        static uint8_t book_mem[8192] veriObjC(aligned(64));
        struct veriobjc_stack book_arena;
        veriobjc_stack_init(&book_arena, book_mem, sizeof(book_mem));
        HftOrderBook *book = veriobjc_alloc_sealed(HftOrderBook, &book_arena);
        if (!book || ![book initWithArena:&book_arena startTick:(vticks){ .raw = 1000ULL }]) {
            return false;
        }
        HftBookOpResult unk_tr = [book tradeOrder:(struct hft_ev_trade_payload){
            .order_id = 404ULL, .price_ticks = 10000u, .qty_lots = 10u }];
        out_rep->unknown_trade_err = !vresult_is_ok(unk_tr) ? unk_tr.err : 0u;

        out_rep->null_snapshot_returned_false =
            ![book computeSnapshot:(struct hft_book_snapshot_v1 *)NULL];
        struct hft_book_snapshot_v1 valid_snap;
        out_rep->valid_snapshot_returned_true =
            [book computeSnapshot:&valid_snap];

        HftBookAddResult seed_add = [book addOrder:(struct hft_ev_add_payload){
                                                       .order_id    = 1ULL,
                                                       .ttl_ticks   = 0ULL,
                                                       .price_ticks = 10000u,
                                                       .qty_lots    = 25u }
                                              side:HFT_SIDE_BID
                                                at:(vticks){ .raw = 1005ULL }];
        if (!vresult_is_ok(seed_add)) {
            return false;
        }
        (void)vresult_unwrap_checked(seed_add);

        HftBookOpResult ok_tr = [book tradeOrder:(struct hft_ev_trade_payload){
            .order_id = 1ULL, .price_ticks = 10000u, .qty_lots = 7u }];
        if (vresult_is_ok(ok_tr)) {
            out_rep->matched_trade_lots = vresult_unwrap_checked(ok_tr);
        }
    }

    {
        static uint8_t arena_backing[HFT_OO_BOOT_ARENA_BYTES] veriObjC(aligned(64));
        varena_cap boot_cap;
        struct veriobjc_stack boot_arena;
        if (!hft_oo_bind_pinned_arena(arena_backing, sizeof(arena_backing), &boot_cap, &boot_arena)) {
            return false;
        }
        VVirtualClock *vclk = veriobjc_alloc_sealed(VVirtualClock, &boot_arena);
        if (!vclk) {
            return false;
        }
        [vclk initAtTicks:1000ULL];
        HftFeedPipeline *pipeline =
            hft_oo_create_pipeline(&boot_arena, boot_cap, vclk, 1000ULL);
        if (!pipeline) {
            return false;
        }

        for (uint32_t k = 0u; k < HFT_OO_JOURNAL_RECORD_CAP + 8u; ++k) {
            [vclk advanceBy:1ULL];
            HftStepResult st = [pipeline hotStep:(struct hft_wire_frame){
                .order_id = 1ULL, .ttl_ticks = 0ULL, .price_ticks = 10000u,
                .qty_lots = 15u + (k & 31u),
                .msg_kind = (k == 0u) ? HFT_MSG_ADD_BID : HFT_MSG_MODIFY_QTY,
                .instrument_id = 1u, .wire_seq = k + 1u }];
            if (!vresult_is_ok(st)) {
                out_rep->journal_full_step_err = st.err;
                break;
            }
        }
    }

    out_rep->errors_are_distinct =
        (out_rep->invalid_state_step_err == HFT_POLL_ERR_INVALID_STATE) &&
        (out_rep->journal_full_step_err == HFT_POLL_ERR_JOURNAL_FULL) &&
        (out_rep->clock_regression_step_err == HFT_STEP_ERR_CLOCK_REGRESSION) &&
        (out_rep->unknown_trade_err == HFT_BOOK_ERR_NOT_FOUND) &&
        (out_rep->matched_trade_lots == 7u) &&
        out_rep->null_snapshot_returned_false &&
        out_rep->valid_snapshot_returned_true;
    return true;
}

veriObjC(cold, effect_io, effect_blocking)
static bool probe_saturate_journal_to_zero_room_(HftFeedPipeline *pipeline) {
    static uint8_t scratch_ckpt[4096] veriObjC(aligned(8));
    for (uint32_t k = 0u; k < HFT_OO_JOURNAL_RECORD_CAP + 8u; ++k) {
        size_t ck_len = 0u;
        uint64_t ck_seq = 0ULL;
        if (![pipeline markCheckpointSteady:scratch_ckpt
                                        cap:sizeof(scratch_ckpt)
                                    written:&ck_len
                                        seq:&ck_seq]) {
            return k > 0u;
        }
    }
    return false;
}

veriObjC(cold, effect_io, effect_blocking)
bool hft_oo_probe_step2_journal_first_all_sources(struct hft_oo_probe_step2_report *out_rep) {
    if (!out_rep) {
        return false;
    }
    __builtin_memset(out_rep, 0, sizeof(*out_rep));

    // 1. Timer expiry on a 100%-full journal MUST NOT mutate live book before journaling
    {
        static uint8_t arena_backing[HFT_OO_BOOT_ARENA_BYTES] veriObjC(aligned(64));
        varena_cap boot_cap;
        struct veriobjc_stack boot_arena;
        if (!hft_oo_bind_pinned_arena(arena_backing, sizeof(arena_backing), &boot_cap, &boot_arena)) {
            return false;
        }
        VVirtualClock *vclk = veriobjc_alloc_sealed(VVirtualClock, &boot_arena);
        if (!vclk) {
            return false;
        }
        [vclk initAtTicks:1000ULL];
        HftFeedPipeline *pipeline =
            hft_oo_create_pipeline(&boot_arena, boot_cap, vclk, 1000ULL);
        if (!pipeline) {
            return false;
        }
        uint32_t seq = 1u;
        [vclk advanceBy:1ULL];
        if (!hft_step_ok([pipeline enqueueWireFrame:(struct hft_wire_frame){
                .order_id = 10ULL, .ttl_ticks = 600ULL, .price_ticks = 10010u,
                .qty_lots = 30u, .msg_kind = HFT_MSG_ADD_BID, .instrument_id = 1u, .wire_seq = seq++ }]) ||
            !hft_step_ok([pipeline enqueueWireFrame:(struct hft_wire_frame){
                .order_id = 20ULL, .ttl_ticks = 0ULL, .price_ticks = 10020u,
                .qty_lots = 40u, .msg_kind = HFT_MSG_ADD_ASK, .instrument_id = 1u, .wire_seq = seq++ }]) ||
            !hft_step_ok([pipeline stepSteady])) {
            return false;
        }
        if (!probe_saturate_journal_to_zero_room_(pipeline)) {
            return false;
        }
        // Advance past order #10's TTL (1001 + 600 = 1601) while journal has 0 room
        [vclk advanceBy:800ULL];
        HftStepResult exp_step = [pipeline stepSteady];
        out_rep->timer_step_err = !vresult_is_ok(exp_step) ? exp_step.err : 0u;

        struct hft_book_snapshot_v1 snap;
        if (![pipeline computeSnapshot:&snap]) {
            return false;
        }
        out_rep->live_active_after_failed_expiry = snap.active_order_count;

        static uint8_t final_vobj[4096] veriObjC(aligned(8));
        size_t final_len = 0u;
        static uint8_t jnl_vobj[HFT_OO_JOURNAL_TAPE_CAP] veriObjC(aligned(8));
        size_t jnl_len = 0u;
        if (!probe_export_state_and_journal_(
                pipeline, final_vobj, sizeof(final_vobj), &final_len,
                jnl_vobj, sizeof(jnl_vobj), &jnl_len)) {
            return false;
        }
        out_rep->expiry_replay_matches_live = probe_verify_oo_full_replay_(
            jnl_vobj, jnl_len, final_vobj, final_len, 1000ULL, NULL, NULL, NULL);
    }

    // 2. Batch ack on a 100%-full journal MUST check room before consuming from HftAuditChannel
    {
        static uint8_t arena_mem[HFT_OO_BOOT_ARENA_BYTES] veriObjC(aligned(64));
        struct veriobjc_stack arena;
        veriobjc_stack_init(&arena, arena_mem, sizeof(arena_mem));
        HftLedger           *ledger   = veriobjc_alloc_sealed(HftLedger, &arena);
        HftAuditChannel     *audit    = veriobjc_alloc_sealed(HftAuditChannel, &arena);
        HftBatchAckPollable *ack_poll = veriobjc_alloc_sealed(HftBatchAckPollable, &arena);
        if (!ledger || !audit || !ack_poll || ![audit initChannel]) {
            return false;
        }
        if (![ledger initAtTick:(vticks){ .raw = 1000ULL }] ||
            ![ack_poll initWithAudit:audit ledger:ledger]) {
            return false;
        }
        // Fill ledger completely (256 records)
        for (uint32_t i = 0u; i < HFT_OO_JOURNAL_RECORD_CAP; ++i) {
            if (!vresult_is_ok([ledger recordTimerExpiry:1ULL + i at:(vticks){ .raw = 1001ULL + i }])) {
                return false;
            }
        }
        // Submit 1 trade fill and drain cold side so 1 ack sits in the return SPSC channel
        if (!vresult_is_ok(([audit submitSteadyFill:(struct hft_audit_req){
                .order_id = 1ULL, .price_ticks = 10000u, .fill_lots = 10u }]))) {
            return false;
        }
        uint32_t cold_n = 0u;
        if (![audit drainColdOnce:&cold_n] || cold_n != 1u) {
            return false;
        }
        // Poll when journal is full -> must fail with JOURNAL_FULL AND leave the ack unconsumed!
        HftPollResult pr = [ack_poll poll:(vticks){ .raw = 2000ULL } budget:8u];
        out_rep->ack_step_err = !vresult_is_ok(pr) ? pr.err : 0u;

        struct hft_audit_ack remaining[4];
        uint32_t drained_after = 0u;
        if (![audit pollSteadyCompletions:remaining maxItems:4u outDrained:&drained_after]) {
            return false;
        }
        out_rep->unconsumed_acks_after_failed_poll = drained_after;
        out_rep->ack_replay_matches_live =
            (out_rep->ack_step_err == HFT_POLL_ERR_JOURNAL_FULL && drained_after == 1u);
    }

    return true;
}

veriObjC(cold)
static uint32_t probe_count_tob_journal_records_(const uint8_t *jnl_vobj, size_t jnl_len) {
    uint32_t rec_count = 0u;
    const struct veriobjc_journal_record_v1 *recs =
        (const struct veriobjc_journal_record_v1 *)veriobjc_from_bytes(
            jnl_vobj, jnl_len, VERIOBJC_JOURNAL_V1_TAG,
            (uint32_t)sizeof(struct veriobjc_journal_record_v1), &rec_count);
    if (!recs) {
        return 0u;
    }
    uint32_t tob_n = 0u;
    for (uint32_t i = 0u; i < rec_count; ++i) {
        if (recs[i].source_id == HFT_JSRC_TOB_DMA_TX) {
            tob_n++;
        }
    }
    return tob_n;
}

veriObjC(cold, effect_io, effect_blocking)
bool hft_oo_probe_step7_slice_fixes(struct hft_oo_probe_step7_report *out_rep) {
    if (!out_rep) {
        return false;
    }
    __builtin_memset(out_rep, 0, sizeof(*out_rep));

    static uint8_t arena_backing[HFT_OO_BOOT_ARENA_BYTES] veriObjC(aligned(64));
    varena_cap boot_cap;
    struct veriobjc_stack boot_arena;
    if (!hft_oo_bind_pinned_arena(arena_backing, sizeof(arena_backing), &boot_cap, &boot_arena)) {
        return false;
    }
    VVirtualClock *vclk = veriobjc_alloc_sealed(VVirtualClock, &boot_arena);
    if (!vclk) {
        return false;
    }
    [vclk initAtTicks:1000ULL];
    HftFeedPipeline *pipeline =
        hft_oo_create_pipeline(&boot_arena, boot_cap, vclk, 1000ULL);
    if (!pipeline) {
        return false;
    }

    uint32_t seq = 1u;
    [vclk advanceBy:1ULL];
    if (!hft_step_ok([pipeline hotStep:(struct hft_wire_frame){
            .order_id = 9991ULL, .ttl_ticks = 0ULL, .price_ticks = 10010u,
            .qty_lots = 20u, .msg_kind = HFT_MSG_MODIFY_QTY, .instrument_id = 1u, .wire_seq = seq++ }])) {
        return false;
    }
    [vclk advanceBy:1ULL];
    if (!hft_step_ok([pipeline hotStep:(struct hft_wire_frame){
            .order_id = 9992ULL, .ttl_ticks = 0ULL, .price_ticks = 0u,
            .qty_lots = 0u, .msg_kind = HFT_MSG_CANCEL, .instrument_id = 1u, .wire_seq = seq++ }])) {
        return false;
    }
    [vclk advanceBy:1ULL];
    if (!hft_step_ok([pipeline hotStep:(struct hft_wire_frame){
            .order_id = 9993ULL, .ttl_ticks = 0ULL, .price_ticks = 10010u,
            .qty_lots = 5u, .msg_kind = HFT_MSG_TRADE, .instrument_id = 1u, .wire_seq = seq++ }])) {
        return false;
    }

    static uint8_t jnl_vobj[32768] veriObjC(aligned(8));
    size_t jnl_len = 0u;
    if (![pipeline exportJournalVobj:jnl_vobj cap:sizeof(jnl_vobj) written:&jnl_len]) {
        return false;
    }
    out_rep->tob_records_after_unknown_events = probe_count_tob_journal_records_(jnl_vobj, jnl_len);

    // Real add + 19 modifies (20 real mutations > HFT_OO_DMA_RING_CAP = 16 -> 4 dropped TOB frames)
    for (uint32_t i = 0u; i < 20u; ++i) {
        [vclk advanceBy:1ULL];
        if (!hft_step_ok([pipeline hotStep:(struct hft_wire_frame){
                .order_id = 500ULL, .ttl_ticks = 0ULL, .price_ticks = 10050u,
                .qty_lots = 10u + i,
                .msg_kind = (i == 0u) ? HFT_MSG_ADD_BID : HFT_MSG_MODIFY_QTY,
                .instrument_id = 1u, .wire_seq = seq++ }])) {
            return false;
        }
        if (i == 0u) {
            if (![pipeline exportJournalVobj:jnl_vobj cap:sizeof(jnl_vobj) written:&jnl_len]) {
                return false;
            }
            out_rep->tob_records_after_real_add = probe_count_tob_journal_records_(jnl_vobj, jnl_len);
        }
    }

    out_rep->dropped_tob_ticks_after_burst = [pipeline droppedTobTickCount];

    static uint8_t final_vobj[4096] veriObjC(aligned(8));
    size_t final_len = 0u;
    if (!probe_export_state_and_journal_(
            pipeline, final_vobj, sizeof(final_vobj), &final_len,
            jnl_vobj, sizeof(jnl_vobj), &jnl_len)) {
        return false;
    }
    out_rep->replay_ok = probe_verify_oo_full_replay_(
        jnl_vobj, jnl_len, final_vobj, final_len, 1000ULL, NULL, NULL, NULL);
    return true;
}

veriObjC(cold, effect_io, effect_blocking)
bool hft_oo_probe_fable1_honest_outcomes_and_backpressure(
    struct hft_oo_probe_fable1_report *out_rep
) {
    if (!out_rep) {
        return false;
    }
    __builtin_memset(out_rep, 0, sizeof(*out_rep));

    // 1. Corrupt journal bytes passed to `prepareFullJournal:` / `prepareCheckpointJournal:` must fail
    {
        static uint8_t mem[8192] veriObjC(aligned(64));
        struct veriobjc_stack arena;
        veriobjc_stack_init(&arena, mem, sizeof(mem));
        HftOrderBook *book     = veriobjc_alloc_sealed(HftOrderBook, &arena);
        HftReplayer  *replayer = veriobjc_alloc_sealed(HftReplayer, &arena);
        static struct hft_oo_persisted_state st;
        uint8_t garbage[64] = { 0xDEu, 0xADu, 0xBEu, 0xEFu };
        if (!book || !replayer || ![replayer initWithBook:book arena:&arena initialTicks:100ULL]) {
            return false;
        }
        bool full_ok = [replayer prepareFullJournal:garbage len:sizeof(garbage) initialTicks:100ULL outState:&st];
        bool ckpt_ok = [replayer prepareCheckpointJournal:garbage len:sizeof(garbage) workingState:&st];
        out_rep->corrupt_journal_prepare_rejected = (!full_ok && !ckpt_ok);
    }

    // 2. Forged `HFT_JSRC_TIMER_EXPIRE` for an inactive order must abort replay
    {
        static HftOoTrafficJournal forged_jnl;
        vjournal_init(&forged_jnl, (vticks){ .raw = 500ULL });
        struct hft_timer_expire_jrec bogus_exp = { .order_id = 404404ULL };
        if (vjournal_append_raw(
                &forged_jnl, (vticks){ .raw = 510ULL },
                VJOURNAL_SRC_SPSC, HFT_JSRC_TIMER_EXPIRE,
                &bogus_exp, (uint32_t)sizeof(bogus_exp)) != VJOURNAL_OK) {
            return false;
        }
        static uint8_t jnl_bytes[8192] veriObjC(aligned(8));
        size_t jnl_len = 0u;
        if (vjournal_to_bytes(&forged_jnl, jnl_bytes, sizeof(jnl_bytes), &jnl_len) != VJOURNAL_OK) {
            return false;
        }

        static uint8_t mem[8192] veriObjC(aligned(64));
        struct veriobjc_stack arena;
        veriobjc_stack_init(&arena, mem, sizeof(mem));
        HftOrderBook *book     = veriobjc_alloc_sealed(HftOrderBook, &arena);
        HftReplayer  *replayer = veriobjc_alloc_sealed(HftReplayer, &arena);
        static struct hft_oo_persisted_state st;
        static uint8_t empty_final[4096] veriObjC(aligned(8));
        if (!book || !replayer || ![replayer initWithBook:book arena:&arena initialTicks:500ULL]) {
            return false;
        }
        if (![replayer buildFinalState:&st]) {
            return false;
        }
        st.summary.last_tick = 510ULL;
        size_t empty_final_len = veriobjc_to_bytes(
            &st, (uint32_t)sizeof(st), HFT_OO_SCHEMA_VERSION,
            HFT_OO_BOOK_SNAPSHOT_TAG, empty_final, sizeof(empty_final));
        if (![replayer prepareFullJournal:jnl_bytes len:jnl_len initialTicks:500ULL outState:&st]) {
            return false;
        }
        struct hft_oo_replayer_cb_box box = { .replayer = replayer };
        struct rt_journal_replay_report rep = {};
        enum rt_journal_replay_status rc = rt_journal_replay_and_verify_vobj(
            jnl_bytes, jnl_len, hft_oo_replayer_step_adapter, &box,
            &st, sizeof(st), HFT_OO_SCHEMA_VERSION, HFT_OO_BOOK_SNAPSHOT_TAG,
            empty_final, empty_final_len, &rep);
        out_rep->forged_timer_expire_aborted_replay = (rc == RT_JOURNAL_REPLAY_ERR_CALLBACK_ABORT);
    }

    // 3. `modifyOrder:` with `qty_lots == 0` must refuse and never leave an active 0-qty order
    {
        static uint8_t mem[8192] veriObjC(aligned(64));
        struct veriobjc_stack arena;
        veriobjc_stack_init(&arena, mem, sizeof(mem));
        HftOrderBook *book = veriobjc_alloc_sealed(HftOrderBook, &arena);
        if (!book || ![book initWithArena:&arena startTick:(vticks){ .raw = 100ULL }]) {
            return false;
        }
        HftBookAddResult add_r = [book addOrder:(struct hft_ev_add_payload){
                                                    .order_id = 77ULL, .ttl_ticks = 0ULL,
                                                    .price_ticks = 5000u, .qty_lots = 35u }
                                           side:HFT_SIDE_BID
                                             at:(vticks){ .raw = 105ULL }];
        if (!vresult_is_ok(add_r)) {
            return false;
        }
        (void)vresult_unwrap_checked(add_r);
        HftBookOpResult mod_zero = [book modifyOrder:(struct hft_ev_mod_payload){
            .order_id = 77ULL, .price_ticks = 5000u, .qty_lots = 0u }];
        out_rep->zero_qty_modify_rejected = !vresult_is_ok(mod_zero);
        struct hft_book_snapshot_v1 snap = {};
        if (![book computeSnapshot:&snap]) {
            return false;
        }
        out_rep->active_order_qty_after_zero_modify = snap.best_bid_lots;
    }

    // 4. Replayed journal with unknown cancel passes with matching counters
    {
        static uint8_t arena_backing[HFT_OO_BOOT_ARENA_BYTES] veriObjC(aligned(64));
        varena_cap boot_cap;
        struct veriobjc_stack boot_arena;
        if (!hft_oo_bind_pinned_arena(arena_backing, sizeof(arena_backing), &boot_cap, &boot_arena)) {
            return false;
        }
        VVirtualClock *vclk = veriobjc_alloc_sealed(VVirtualClock, &boot_arena);
        if (!vclk) {
            return false;
        }
        [vclk initAtTicks:1000ULL];
        HftFeedPipeline *pipeline = hft_oo_create_pipeline(&boot_arena, boot_cap, vclk, 1000ULL);
        if (!pipeline) {
            return false;
        }
        [vclk advanceBy:5ULL];
        if (!hft_step_ok([pipeline enqueueWireFrame:(struct hft_wire_frame){
                .order_id = 90909ULL, .ttl_ticks = 0ULL, .price_ticks = 0u,
                .qty_lots = 0u, .msg_kind = HFT_MSG_CANCEL, .instrument_id = 1u, .wire_seq = 1u }]) ||
            !hft_step_ok([pipeline enqueueWireFrame:(struct hft_wire_frame){
                .order_id = 90910ULL, .ttl_ticks = 0ULL, .price_ticks = 10000u,
                .qty_lots = 10u, .msg_kind = HFT_MSG_TRADE, .instrument_id = 1u, .wire_seq = 2u }]) ||
            !hft_step_ok([pipeline enqueueWireFrame:(struct hft_wire_frame){
                .order_id = 90911ULL, .ttl_ticks = 999999ULL, .price_ticks = 10000u,
                .qty_lots = 10u, .msg_kind = HFT_MSG_ADD_BID, .instrument_id = 1u, .wire_seq = 3u }]) ||
            !hft_step_ok([pipeline stepSteady])) {
            return false;
        }
        out_rep->live_unknown_cancels    = [pipeline unknownCancelCount];
        out_rep->live_unknown_trades     = [pipeline unknownTradeCount];
        out_rep->live_timer_refused_adds = [pipeline timerRefusedAddCount];
        static uint8_t final_vobj[4096] veriObjC(aligned(8));
        size_t final_len = 0u;
        static uint8_t jnl_vobj[8192] veriObjC(aligned(8));
        size_t jnl_len = 0u;
        if (!probe_export_state_and_journal_(
                pipeline, final_vobj, sizeof(final_vobj), &final_len,
                jnl_vobj, sizeof(jnl_vobj), &jnl_len)) {
            return false;
        }
        static struct hft_oo_persisted_state st_rb;
        out_rep->unknown_cancel_replay_ok = probe_verify_oo_full_replay_(
            jnl_vobj, jnl_len, final_vobj, final_len, 1000ULL, &st_rb, NULL, NULL);
        out_rep->replayed_unknown_cancels    = st_rb.unknown_cancel_count;
        out_rep->replayed_unknown_trades     = st_rb.unknown_trade_count;
        out_rep->replayed_timer_refused_adds = st_rb.timer_refused_adds;
    }

    // 5. Audit channel full before RX batch: trade frame stays in rx_ring, journal & book unchanged;
    //    draining cold audit and stepping again applies the trade cleanly!
    {
        static uint8_t arena_backing[HFT_OO_BOOT_ARENA_BYTES] veriObjC(aligned(64));
        varena_cap boot_cap;
        struct veriobjc_stack boot_arena;
        if (!hft_oo_bind_pinned_arena(arena_backing, sizeof(arena_backing), &boot_cap, &boot_arena)) {
            return false;
        }
        VVirtualClock *vclk = veriobjc_alloc_sealed(VVirtualClock, &boot_arena);
        if (!vclk) {
            return false;
        }
        [vclk initAtTicks:2000ULL];
        HftFeedPipeline *pipeline = hft_oo_create_pipeline(&boot_arena, boot_cap, vclk, 2000ULL);
        if (!pipeline) {
            return false;
        }
        uint32_t seq = 1u;
        [vclk advanceBy:5ULL];
        // Resting bid of 200 lots at 9900
        if (!hft_step_ok([pipeline hotStep:(struct hft_wire_frame){
                .order_id = 800ULL, .ttl_ticks = 0ULL, .price_ticks = 9900u,
                .qty_lots = 200u, .msg_kind = HFT_MSG_ADD_BID, .instrument_id = 1u, .wire_seq = seq++ }])) {
            return false;
        }
        // Fill all 16 slots of the cold audit request channel via 16 trades of 5 lots each (80 lots filled -> 120 remaining)
        for (uint32_t i = 0u; i < HFT_OO_AUDIT_CHANNEL_CAP; ++i) {
            [vclk advanceBy:1ULL];
            if (!hft_step_ok([pipeline hotStep:(struct hft_wire_frame){
                    .order_id = 800ULL, .ttl_ticks = 0ULL, .price_ticks = 9900u,
                    .qty_lots = 5u, .msg_kind = HFT_MSG_TRADE, .instrument_id = 1u, .wire_seq = seq++ }])) {
                return false;
            }
        }
        static uint8_t jnl_before[16384] veriObjC(aligned(8));
        size_t jnl_len_before = 0u;
        if (![pipeline exportJournalVobj:jnl_before cap:sizeof(jnl_before) written:&jnl_len_before]) {
            return false;
        }

        // 17th trade while audit channel has 0 room -> must back-pressure without popping rx_ring!
        [vclk advanceBy:1ULL];
        HftStepResult stalled = [pipeline hotStep:(struct hft_wire_frame){
            .order_id = 800ULL, .ttl_ticks = 0ULL, .price_ticks = 9900u,
            .qty_lots = 20u, .msg_kind = HFT_MSG_TRADE, .instrument_id = 1u, .wire_seq = seq++ }];
        out_rep->audit_full_step_returned_err = !vresult_is_ok(stalled);
        out_rep->audit_full_step_err_code     = !vresult_is_ok(stalled) ? stalled.err : 0u;

        static uint8_t jnl_during[16384] veriObjC(aligned(8));
        size_t jnl_len_during = 0u;
        if (![pipeline exportJournalVobj:jnl_during cap:sizeof(jnl_during) written:&jnl_len_during]) {
            return false;
        }
        out_rep->audit_full_journal_bytes_delta = (uint32_t)(jnl_len_during - jnl_len_before);

        struct hft_book_snapshot_v1 snap_during = {};
        if (![pipeline computeSnapshot:&snap_during]) {
            return false;
        }
        out_rep->audit_full_book_lots_during_stall = snap_during.best_bid_lots;

        // Drain cold audit channel, then step again WITHOUT re-enqueuing -> buffered frame applies (120 - 20 = 100 lots)!
        uint32_t cold_n = 0u;
        if (![pipeline drainColdAuditOnce:&cold_n] || cold_n != HFT_OO_AUDIT_CHANNEL_CAP) {
            return false;
        }
        [vclk advanceBy:1ULL];
        if (hft_step_ok([pipeline stepSteady])) {
            struct hft_book_snapshot_v1 snap_after = {};
            if ([pipeline computeSnapshot:&snap_after]) {
                out_rep->audit_full_book_lots_after_drain_retry = snap_after.best_bid_lots;
            }
        }
    }

    // 6. Journal full before RX batch: frame must stay in `rx_ring` (not silently dropped!)
    {
        static uint8_t arena_mem[HFT_OO_BOOT_ARENA_BYTES] veriObjC(aligned(64));
        struct veriobjc_stack arena;
        veriobjc_stack_init(&arena, arena_mem, sizeof(arena_mem));
        HftOrderBook            *book    = veriobjc_alloc_sealed(HftOrderBook, &arena);
        HftLedger               *ledger  = veriobjc_alloc_sealed(HftLedger, &arena);
        HftAuditChannel         *audit   = veriobjc_alloc_sealed(HftAuditChannel, &arena);
        HftMarketDataRxPollable *rx_poll = veriobjc_alloc_sealed(HftMarketDataRxPollable, &arena);
        if (!book || !ledger || !audit || !rx_poll ||
            ![book initWithArena:&arena startTick:(vticks){ .raw = 100ULL }] ||
            ![audit initChannel]) {
            return false;
        }
        if (![ledger initAtTick:(vticks){ .raw = 100ULL }] ||
            ![rx_poll initWithBook:book ledger:ledger audit:audit]) {
            return false;
        }
        for (uint32_t i = 0u; i < HFT_OO_JOURNAL_RECORD_CAP; ++i) {
            if (!vresult_is_ok([ledger recordTimerExpiry:1ULL + i at:(vticks){ .raw = 101ULL + i }])) {
                return false;
            }
        }
        if (!hft_step_ok([rx_poll enqueueWireFrame:(struct hft_wire_frame){
                .order_id = 55ULL, .ttl_ticks = 0ULL, .price_ticks = 9000u,
                .qty_lots = 10u, .msg_kind = HFT_MSG_ADD_BID, .instrument_id = 1u, .wire_seq = 1u }])) {
            return false;
        }
        HftPollResult pr = [rx_poll poll:(vticks){ .raw = 500ULL } budget:8u];
        if (!vresult_is_ok(pr)) {
            // Re-init ledger with fresh room and poll again WITHOUT re-enqueuing: if the frame was preserved in rx_ring, drained == 1!
            if (![ledger initAtTick:(vticks){ .raw = 500ULL }]) {
                return false;
            }
            HftPollResult retry = [rx_poll poll:(vticks){ .raw = 501ULL } budget:8u];
            if (vresult_is_ok(retry)) {
                out_rep->journal_full_rx_frames_preserved = vresult_unwrap_checked(retry);
            }
        }
    }

    return true;
}


veriObjC(cold, effect_io, effect_blocking)
bool hft_oo_probe_fable2_checkpoint_preserves_tick_and_acks(
    struct hft_oo_probe_fable2_report *out_rep
) {
    if (!out_rep) {
        return false;
    }
    __builtin_memset(out_rep, 0, sizeof(*out_rep));

    static uint8_t arena_backing[HFT_OO_BOOT_ARENA_BYTES] veriObjC(aligned(64));
    varena_cap boot_cap;
    struct veriobjc_stack boot_arena;
    if (!hft_oo_bind_pinned_arena(arena_backing, sizeof(arena_backing), &boot_cap, &boot_arena)) {
        return false;
    }
    VVirtualClock *vclk = veriobjc_alloc_sealed(VVirtualClock, &boot_arena);
    if (!vclk) {
        return false;
    }
    [vclk initAtTicks:3000ULL];
    HftFeedPipeline *pipeline = hft_oo_create_pipeline(&boot_arena, boot_cap, vclk, 3000ULL);
    if (!pipeline) {
        return false;
    }

    // 1. Add Bid #1 at t = 3010, Trade 20 lots at t = 3020, drain cold audit, and step at t = 3030
    //    so `acked_batches == 1` and `last_tick == 3030` BEFORE marking the checkpoint!
    [vclk advanceBy:10ULL];
    if (!hft_step_ok([pipeline hotStep:(struct hft_wire_frame){
            .order_id = 1ULL, .ttl_ticks = 0ULL, .price_ticks = 10000u,
            .qty_lots = 50u, .msg_kind = HFT_MSG_ADD_BID, .instrument_id = 1u, .wire_seq = 1u }])) {
        return false;
    }
    [vclk advanceBy:10ULL];
    if (!hft_step_ok([pipeline hotStep:(struct hft_wire_frame){
            .order_id = 1ULL, .ttl_ticks = 0ULL, .price_ticks = 10000u,
            .qty_lots = 20u, .msg_kind = HFT_MSG_TRADE, .instrument_id = 1u, .wire_seq = 2u }])) {
        return false;
    }
    uint32_t cold_n = 0u;
    if (![pipeline drainColdAuditOnce:&cold_n] || cold_n != 1u) {
        return false;
    }
    [vclk advanceBy:10ULL];
    if (!hft_step_ok([pipeline stepSteady])) {
        return false;
    }

    struct hft_book_snapshot_v1 snap_at_ckpt = {};
    if (![pipeline computeSnapshot:&snap_at_ckpt]) {
        return false;
    }
    out_rep->ckpt_tick          = snap_at_ckpt.last_tick;
    out_rep->ckpt_acked_batches = snap_at_ckpt.acked_batches;

    static uint8_t ckpt_vobj[4096] veriObjC(aligned(8));
    size_t ckpt_len = 0u;
    uint64_t ckpt_seq = 0ULL;
    if (![pipeline markCheckpointSteady:ckpt_vobj cap:sizeof(ckpt_vobj) written:&ckpt_len seq:&ckpt_seq]) {
        return false;
    }

    // 2. Post-checkpoint event at the SAME tick (t = 3030) with NO further batch acks:
    //    both `last_tick == 3030` and `acked_batches == 1` from the checkpoint must survive!
    if (!hft_step_ok([pipeline hotStep:(struct hft_wire_frame){
            .order_id = 2ULL, .ttl_ticks = 0ULL, .price_ticks = 10010u,
            .qty_lots = 40u, .msg_kind = HFT_MSG_ADD_ASK, .instrument_id = 1u, .wire_seq = 3u }])) {
        return false;
    }

    static uint8_t final_vobj[4096] veriObjC(aligned(8));
    size_t final_len = 0u;
    static uint8_t jnl_vobj[16384] veriObjC(aligned(8));
    size_t jnl_len = 0u;
    if (!probe_export_state_and_journal_(
            pipeline, final_vobj, sizeof(final_vobj), &final_len,
            jnl_vobj, sizeof(jnl_vobj), &jnl_len)) {
        return false;
    }

    // A. Shim-driven checkpoint replay
    {
        static uint8_t mem_rb[8192] veriObjC(aligned(64));
        struct veriobjc_stack arena_rb;
        veriobjc_stack_init(&arena_rb, mem_rb, sizeof(mem_rb));
        HftOrderBook *rb       = veriobjc_alloc_sealed(HftOrderBook, &arena_rb);
        HftReplayer  *replayer = veriobjc_alloc_sealed(HftReplayer, &arena_rb);
        static struct hft_oo_persisted_state st_ckpt;
        if (!rb || !replayer ||
            ![replayer initWithBook:rb arena:&arena_rb initialTicks:0ULL] ||
            ![replayer prepareCheckpointJournal:jnl_vobj len:jnl_len workingState:&st_ckpt]) {
            return false;
        }
        struct hft_oo_replayer_cb_box box = { .replayer = replayer };
        struct rt_journal_replay_report rep = {};
        if (rt_journal_replay_from_checkpoint_vobj(
                jnl_vobj, jnl_len, (uint32_t)ckpt_seq, ckpt_vobj, ckpt_len,
                hft_oo_replayer_step_adapter, &box,
                &st_ckpt, sizeof(st_ckpt), HFT_OO_SCHEMA_VERSION, HFT_OO_BOOK_SNAPSHOT_TAG,
                final_vobj, final_len, &rep) == RT_JOURNAL_REPLAY_OK) {
            out_rep->shim_ckpt_replay_ok         = true;
            out_rep->shim_replayed_last_tick     = st_ckpt.summary.last_tick;
            out_rep->shim_replayed_acked_batches = st_ckpt.summary.acked_batches;
        }
    }

    // B. Direct OO `HftReplayer` caller: caller unpacks `ckpt_vobj` into `working_st` FIRST,
    //    then calls `prepareCheckpointJournal:len:workingState:` and steps post-checkpoint records.
    //    If `prepareCheckpointJournal:` zeroes `working_st`, `acked_batches == 1` and active Bid #1 are lost!
    {
        static uint8_t mem_rb[8192] veriObjC(aligned(64));
        struct veriobjc_stack arena_rb;
        veriobjc_stack_init(&arena_rb, mem_rb, sizeof(mem_rb));
        HftOrderBook *rb       = veriobjc_alloc_sealed(HftOrderBook, &arena_rb);
        HftReplayer  *replayer = veriobjc_alloc_sealed(HftReplayer, &arena_rb);
        static struct hft_oo_persisted_state working_st;
        uint32_t elem_cnt = 0u;
        const struct hft_oo_persisted_state *unpacked =
            (const struct hft_oo_persisted_state *)veriobjc_from_bytes(
                ckpt_vobj, ckpt_len, HFT_OO_BOOK_SNAPSHOT_TAG,
                (uint32_t)sizeof(struct hft_oo_persisted_state), &elem_cnt);
        if (!rb || !replayer || !unpacked || elem_cnt != 1u) {
            return false;
        }
        working_st = *unpacked;
        if (![replayer initWithBook:rb arena:&arena_rb initialTicks:0ULL] ||
            ![replayer prepareCheckpointJournal:jnl_vobj len:jnl_len workingState:&working_st]) {
            return false;
        }
        uint32_t rec_cnt = 0u;
        const struct veriobjc_journal_record_v1 *recs =
            (const struct veriobjc_journal_record_v1 *)veriobjc_from_bytes(
                jnl_vobj, jnl_len, VERIOBJC_JOURNAL_V1_TAG,
                (uint32_t)sizeof(struct veriobjc_journal_record_v1), &rec_cnt);
        if (!recs) {
            return false;
        }
        bool ok = true;
        for (uint32_t i = (uint32_t)ckpt_seq + 1u; i < rec_cnt; ++i) {
            if (![replayer applyRecord:&recs[i]]) {
                ok = false;
                break;
            }
        }
        out_rep->direct_replayer_ok            = ok && (working_st.summary.active_order_count == 2u);
        out_rep->direct_replayed_last_tick     = working_st.summary.last_tick;
        out_rep->direct_replayed_acked_batches = working_st.summary.acked_batches;
    }

    return true;
}

veriObjC(cold)
bool hft_oo_probe_sealed_clocks_full_coverage(void) {
    static uint8_t mem_clk[512] veriObjC(aligned(64));
    struct veriobjc_stack arena;
    veriobjc_stack_init(&arena, mem_clk, sizeof(mem_clk));

    VClock         *base_clk = veriobjc_alloc_sealed(VClock, &arena);
    VVirtualClock  *virt_clk = veriobjc_alloc_sealed(VVirtualClock, &arena);
    VHardwareClock *hw_clk   = veriobjc_alloc_sealed(VHardwareClock, &arena);
    VStepClock     *step_clk = veriobjc_alloc_sealed(VStepClock, &arena);
    if (!base_clk || !virt_clk || !hw_clk || !step_clk) {
        return false;
    }

    if ([base_clk now].raw != 0ULL) {
        return false;
    }
    [virt_clk initAtTicks:50ULL];
    [virt_clk advanceBy:15ULL];
    VClock *poly_virt = virt_clk;
    if ([poly_virt now].raw != 65ULL) {
        return false;
    }

    VClock *poly_hw = hw_clk;
    vticks hw1 = [poly_hw now];
    vticks hw2 = [poly_hw now];
    if (hw2.raw < hw1.raw) {
        return false;
    }

    [step_clk initAtTicks:100ULL];
    if ([step_clk now].raw != 101ULL) {
        return false;
    }
    [step_clk initAtTicks:200ULL stepBy:5ULL];
    VClock *poly_step = step_clk;
    if ([poly_step now].raw != 205ULL) {
        return false;
    }

    vdeadline dl_near = vdeadline_after((vticks){ .raw = 205ULL }, (vticks){ .raw = 10ULL });
    vdeadline dl_far  = vdeadline_after((vticks){ .raw = 205ULL }, (vticks){ .raw = 500ULL });
    if (vtimer_spin_until_clock(dl_near, 4u, (VClock *)NULL) != VTIMER_ERR_INVALID_ARG) {
        return false;
    }
    if (vtimer_spin_until_clock(dl_near, 0u, poly_step) != VTIMER_ERR_INVALID_ARG) {
        return false;
    }
    if (vtimer_spin_until_clock(dl_near, 4u, poly_step) != VTIMER_OK) {
        return false;
    }
    if (vtimer_spin_until_clock(dl_far, 2u, poly_step) != VTIMER_ERR_SPIN_BUDGET_EXHAUSTED) {
        return false;
    }
    return true;
}

veriObjC(cold, effect_io, effect_blocking)
bool hft_oo_probe_7f8_wire_byte_parser_and_negatives(
    struct hft_oo_probe_7f8_wire_report *out_rep
) {
    if (!out_rep) {
        return false;
    }
    __builtin_memset(out_rep, 0, sizeof(*out_rep));

    // 1. Roundtrip all 5 wire message kinds (`16B` CANCEL, `24B` MODIFY/TRADE, `32B` ADD)
    {
        struct hft_wire_packet p_bid, p_ask, p_mod, p_can, p_trd;
        struct hft_wire_frame f_bid = hft_frame_bid(0x1122334455667788ULL, 10010u, 55u, 400ULL, 1u);
        struct hft_wire_frame f_ask = hft_frame_ask(0x8877665544332211ULL, 10025u, 42u, 250ULL, 2u);
        struct hft_wire_frame f_mod = hft_frame_modify(0x1122334455667788ULL, 10012u, 80u, 3u);
        struct hft_wire_frame f_can = hft_frame_cancel(0x8877665544332211ULL, 4u);
        struct hft_wire_frame f_trd = hft_frame_trade(0x1122334455667788ULL, 10012u, 20u, 5u);

        bool enc_ok =
            hft_oo_encode_wire_frame(&f_bid, &p_bid) && p_bid.byte_len == HFT_WIRE_ADD_BYTES &&
            hft_oo_encode_wire_frame(&f_ask, &p_ask) && p_ask.byte_len == HFT_WIRE_ADD_BYTES &&
            hft_oo_encode_wire_frame(&f_mod, &p_mod) && p_mod.byte_len == HFT_WIRE_MOD_TRADE_BYTES &&
            hft_oo_encode_wire_frame(&f_can, &p_can) && p_can.byte_len == HFT_WIRE_CANCEL_BYTES &&
            hft_oo_encode_wire_frame(&f_trd, &p_trd) && p_trd.byte_len == HFT_WIRE_MOD_TRADE_BYTES;

        HftDecodeResult d_bid = hft_oo_parse_wire_bytes(p_bid.bytes, p_bid.byte_len);
        HftDecodeResult d_ask = hft_oo_parse_wire_bytes(p_ask.bytes, p_ask.byte_len);
        HftDecodeResult d_mod = hft_oo_parse_wire_bytes(p_mod.bytes, p_mod.byte_len);
        HftDecodeResult d_can = hft_oo_parse_wire_bytes(p_can.bytes, p_can.byte_len);
        HftDecodeResult d_trd = hft_oo_parse_wire_bytes(p_trd.bytes, p_trd.byte_len);

        out_rep->all_valid_kinds_roundtrip_ok =
            enc_ok &&
            vresult_is_ok(d_bid) && d_bid.value.tag == HFT_EV_ADD_BID &&
            d_bid.value.payload.add.order_id == 0x1122334455667788ULL &&
            d_bid.value.payload.add.price_ticks == 10010u &&
            d_bid.value.payload.add.qty_lots == 55u &&
            d_bid.value.payload.add.ttl_ticks == 400ULL &&
            vresult_is_ok(d_ask) && d_ask.value.tag == HFT_EV_ADD_ASK &&
            d_ask.value.payload.add.order_id == 0x8877665544332211ULL &&
            vresult_is_ok(d_mod) && d_mod.value.tag == HFT_EV_MODIFY_QTY &&
            d_mod.value.payload.mod.qty_lots == 80u &&
            vresult_is_ok(d_can) && d_can.value.tag == HFT_EV_CANCEL &&
            d_can.value.payload.cancel.order_id == 0x8877665544332211ULL &&
            vresult_is_ok(d_trd) && d_trd.value.tag == HFT_EV_TRADE &&
            d_trd.value.payload.trade.qty_lots == 20u;
    }

    // 2. NULL buffer, <16B truncated header, frame_len < 16, and avail_len < frame_len
    {
        uint8_t short_hdr[15] = { 16u, (uint8_t)HFT_MSG_CANCEL };
        uint8_t small_len[16] = { 12u, (uint8_t)HFT_MSG_CANCEL };
        struct hft_wire_packet p_add;
        struct hft_wire_frame f_add = hft_frame_bid(101ULL, 10000u, 10u, 0ULL, 1u);
        (void)hft_oo_encode_wire_frame(&f_add, &p_add);

        HftDecodeResult r_null  = hft_oo_parse_wire_bytes(NULL, 16u);
        HftDecodeResult r_zero  = hft_oo_parse_wire_bytes(short_hdr, 0u);
        HftDecodeResult r_hdr   = hft_oo_parse_wire_bytes(short_hdr, sizeof(short_hdr));
        HftDecodeResult r_small = hft_oo_parse_wire_bytes(small_len, sizeof(small_len));
        HftDecodeResult r_avail = hft_oo_parse_wire_bytes(p_add.bytes, 20u);
        out_rep->null_and_header_trunc_rejected =
            (!vresult_is_ok(r_null) && r_null.err == HFT_DECODE_ERR_TRUNCATED) &&
            (!vresult_is_ok(r_zero) && r_zero.err == HFT_DECODE_ERR_TRUNCATED) &&
            (!vresult_is_ok(r_hdr)  && r_hdr.err  == HFT_DECODE_ERR_TRUNCATED) &&
            (!vresult_is_ok(r_small) && r_small.err == HFT_DECODE_ERR_TRUNCATED) &&
            (!vresult_is_ok(r_avail) && r_avail.err == HFT_DECODE_ERR_TRUNCATED);
    }

    // 3. Message-specific length underflow (`ADD` claiming 24B, `MODIFY`/`TRADE` claiming 16B)
    {
        uint8_t add24[24] = { 24u, (uint8_t)HFT_MSG_ADD_BID };
        uint8_t mod16[16] = { 16u, (uint8_t)HFT_MSG_MODIFY_QTY };
        uint8_t trd16[16] = { 16u, (uint8_t)HFT_MSG_TRADE };
        hft_wire_write_le64_(&add24[8], 55ULL);
        hft_wire_write_le64_(&mod16[8], 55ULL);
        hft_wire_write_le64_(&trd16[8], 55ULL);

        HftDecodeResult r_a = hft_oo_parse_wire_bytes(add24, sizeof(add24));
        HftDecodeResult r_m = hft_oo_parse_wire_bytes(mod16, sizeof(mod16));
        HftDecodeResult r_t = hft_oo_parse_wire_bytes(trd16, sizeof(trd16));
        out_rep->add_and_mod_trunc_rejected =
            (!vresult_is_ok(r_a) && r_a.err == HFT_DECODE_ERR_TRUNCATED) &&
            (!vresult_is_ok(r_m) && r_m.err == HFT_DECODE_ERR_TRUNCATED) &&
            (!vresult_is_ok(r_t) && r_t.err == HFT_DECODE_ERR_TRUNCATED);
    }

    // 4. Oversized (>32B), message-specific length overflow (`CANCEL` claiming 24B), and trailing bytes
    {
        uint8_t over33[33]   = { 33u, (uint8_t)HFT_MSG_ADD_BID };
        uint8_t claim40[32]  = { 40u, (uint8_t)HFT_MSG_ADD_BID };
        uint8_t can24[24]    = { 24u, (uint8_t)HFT_MSG_CANCEL };
        struct hft_wire_packet p_can;
        struct hft_wire_frame f_can = hft_frame_cancel(77ULL, 1u);
        (void)hft_oo_encode_wire_frame(&f_can, &p_can);

        HftDecodeResult r_33    = hft_oo_parse_wire_bytes(over33, sizeof(over33));
        HftDecodeResult r_40    = hft_oo_parse_wire_bytes(claim40, sizeof(claim40));
        HftDecodeResult r_can24 = hft_oo_parse_wire_bytes(can24, sizeof(can24));
        HftDecodeResult r_trail = hft_oo_parse_wire_bytes(p_can.bytes, 20u);
        out_rep->oversized_and_trailing_rejected =
            (!vresult_is_ok(r_33)    && r_33.err    == HFT_DECODE_ERR_OVERSIZED) &&
            (!vresult_is_ok(r_40)    && r_40.err    == HFT_DECODE_ERR_OVERSIZED) &&
            (!vresult_is_ok(r_can24) && r_can24.err == HFT_DECODE_ERR_OVERSIZED) &&
            (!vresult_is_ok(r_trail) && r_trail.err == HFT_DECODE_ERR_OVERSIZED);
    }

    // 5. Unknown message type (`0`, `6`, `255`)
    {
        uint8_t k0[16]   = { 16u, 0u };
        uint8_t k6[24]   = { 24u, 6u };
        uint8_t k255[32] = { 32u, 255u };
        HftDecodeResult r0   = hft_oo_parse_wire_bytes(k0, sizeof(k0));
        HftDecodeResult r6   = hft_oo_parse_wire_bytes(k6, sizeof(k6));
        HftDecodeResult r255 = hft_oo_parse_wire_bytes(k255, sizeof(k255));
        out_rep->unknown_kind_rejected =
            (!vresult_is_ok(r0)   && r0.err   == HFT_DECODE_ERR_UNKNOWN_KIND) &&
            (!vresult_is_ok(r6)   && r6.err   == HFT_DECODE_ERR_UNKNOWN_KIND) &&
            (!vresult_is_ok(r255) && r255.err == HFT_DECODE_ERR_UNKNOWN_KIND);
    }

    // 6. Live `HftFeedPipeline` rejects malformed ingress byte packets with zero mutation
    {
        static uint8_t arena_backing[HFT_OO_BOOT_ARENA_BYTES] veriObjC(aligned(64));
        varena_cap boot_cap;
        struct veriobjc_stack boot_arena;
        if (!hft_oo_bind_pinned_arena(arena_backing, sizeof(arena_backing), &boot_cap, &boot_arena)) {
            return false;
        }
        VVirtualClock *vclk = veriobjc_alloc_sealed(VVirtualClock, &boot_arena);
        if (!vclk) {
            return false;
        }
        [vclk initAtTicks:1000ULL];
        HftFeedPipeline *pipeline = hft_oo_create_pipeline(&boot_arena, boot_cap, vclk, 1000ULL);
        if (!pipeline) {
            return false;
        }
        uint8_t trunc[15]   = { 16u, (uint8_t)HFT_MSG_CANCEL };
        uint8_t over[33]    = { 33u, (uint8_t)HFT_MSG_ADD_BID };
        uint8_t bad_k[16]   = { 16u, 77u };
        HftStepResult s1 = [pipeline enqueueWireBytes:trunc len:(uint32_t)sizeof(trunc)];
        HftStepResult s2 = [pipeline enqueueWireBytes:over  len:(uint32_t)sizeof(over)];
        HftStepResult s3 = [pipeline hotStepBytes:bad_k len:(uint32_t)sizeof(bad_k)];
        struct hft_book_snapshot_v1 snap = {};
        out_rep->pipeline_bad_ingress_rejected =
            (!vresult_is_ok(s1) && s1.err == HFT_STEP_ERR_WIRE_FRAME_INVALID) &&
            (!vresult_is_ok(s2) && s2.err == HFT_STEP_ERR_WIRE_FRAME_INVALID) &&
            (!vresult_is_ok(s3) && s3.err == HFT_STEP_ERR_WIRE_FRAME_INVALID) &&
            [pipeline computeSnapshot:&snap] && snap.active_order_count == 0u;
    }

    // 7. `HftReplayer` rejects a forged `HFT_JSRC_WIRE_RX` record carrying malformed wire bytes
    {
        static HftOoTrafficJournal bad_jnl;
        vjournal_init(&bad_jnl, (vticks){ .raw = 500ULL });
        uint8_t corrupt_wire[24] = { 24u, (uint8_t)HFT_MSG_ADD_BID };
        hft_wire_write_le64_(&corrupt_wire[8], 101ULL);
        if (vjournal_append_raw(
                &bad_jnl, (vticks){ .raw = 505ULL },
                VJOURNAL_SRC_DMA_RING, HFT_JSRC_WIRE_RX,
                corrupt_wire, (uint32_t)sizeof(corrupt_wire)) != VJOURNAL_OK) {
            return false;
        }
        static uint8_t jnl_bytes[8192] veriObjC(aligned(8));
        size_t jnl_len = 0u;
        if (vjournal_to_bytes(&bad_jnl, jnl_bytes, sizeof(jnl_bytes), &jnl_len) != VJOURNAL_OK) {
            return false;
        }
        static uint8_t mem[8192] veriObjC(aligned(64));
        struct veriobjc_stack arena;
        veriobjc_stack_init(&arena, mem, sizeof(mem));
        HftOrderBook *book     = veriobjc_alloc_sealed(HftOrderBook, &arena);
        HftReplayer  *replayer = veriobjc_alloc_sealed(HftReplayer, &arena);
        static struct hft_oo_persisted_state st;
        static uint8_t empty_final[4096] veriObjC(aligned(8));
        if (!book || !replayer || ![replayer initWithBook:book arena:&arena initialTicks:500ULL] ||
            ![replayer buildFinalState:&st]) {
            return false;
        }
        size_t empty_len = veriobjc_to_bytes(
            &st, (uint32_t)sizeof(st), HFT_OO_SCHEMA_VERSION,
            HFT_OO_BOOK_SNAPSHOT_TAG, empty_final, sizeof(empty_final));
        if (![replayer prepareFullJournal:jnl_bytes len:jnl_len initialTicks:500ULL outState:&st]) {
            return false;
        }
        struct hft_oo_replayer_cb_box box = { .replayer = replayer };
        struct rt_journal_replay_report rep = {};
        enum rt_journal_replay_status rc = rt_journal_replay_and_verify_vobj(
            jnl_bytes, jnl_len, hft_oo_replayer_step_adapter, &box,
            &st, sizeof(st), HFT_OO_SCHEMA_VERSION, HFT_OO_BOOK_SNAPSHOT_TAG,
            empty_final, empty_len, &rep);
        out_rep->replayer_corrupt_wire_rejected = (rc == RT_JOURNAL_REPLAY_ERR_CALLBACK_ABORT);
    }

    return true;
}

veriObjC(cold, effect_io, effect_blocking)
bool hft_oo_probe_7f8_run_thousand_msg_feed(
    struct hft_oo_probe_7f8_feed_report *out_rep,
    uint8_t *out_jnl,
    size_t jnl_cap,
    size_t *out_jnl_len,
    uint8_t *out_ckpt,
    size_t ckpt_cap,
    size_t *out_ckpt_len,
    uint8_t *out_final,
    size_t final_cap,
    size_t *out_final_len
) {
    if (!out_rep || !out_jnl || !out_jnl_len || !out_ckpt || !out_ckpt_len ||
        !out_final || !out_final_len) {
        return false;
    }
    __builtin_memset(out_rep, 0, sizeof(*out_rep));

    static uint8_t arena_backing[HFT_OO_BOOT_ARENA_BYTES] veriObjC(aligned(64));
    varena_cap boot_cap;
    struct veriobjc_stack boot_arena;
    if (!hft_oo_bind_pinned_arena(arena_backing, sizeof(arena_backing), &boot_cap, &boot_arena)) {
        return false;
    }
    VVirtualClock *vclk = veriobjc_alloc_sealed(VVirtualClock, &boot_arena);
    if (!vclk) {
        return false;
    }
    [vclk initAtTicks:1000ULL];
    HftFeedPipeline *pipeline = hft_oo_create_pipeline(&boot_arena, boot_cap, vclk, 1000ULL);
    if (!pipeline) {
        return false;
    }

    struct hft_book_snapshot_v1 ckpt_snap = {};
    uint64_t ckpt_seq = 0ULL;
    if (!hft_oo_run_seeded_v15_feed(
            pipeline, vclk,
            out_ckpt, ckpt_cap, out_ckpt_len, &ckpt_seq, &ckpt_snap,
            out_final, final_cap, out_final_len,
            out_jnl, jnl_cap, out_jnl_len)) {
        return false;
    }

    struct hft_book_snapshot_v1 final_snap = {};
    if (![pipeline computeSnapshot:&final_snap]) {
        return false;
    }

    out_rep->total_wire_messages    = HFT_OO_SEEDED_FEED_MSG_COUNT;
    out_rep->ckpt_active_orders     = ckpt_snap.active_order_count;
    out_rep->final_active_orders    = final_snap.active_order_count;
    out_rep->duplicate_id_adds      = [pipeline duplicateIdAddCount];
    out_rep->capacity_rejected_adds = [pipeline rejectedAddCount] - [pipeline timerRefusedAddCount];
    out_rep->unknown_cancels        = [pipeline unknownCancelCount];
    out_rep->unknown_modifies       = [pipeline unknownModifyCount];
    out_rep->unknown_trades         = [pipeline unknownTradeCount];
    out_rep->expired_orders         = final_snap.expired_count;
    out_rep->acked_batches          = final_snap.acked_batches;
    out_rep->checkpoint_seq         = ckpt_seq;

    out_rep->full_replay_ok = probe_verify_oo_full_replay_(
        out_jnl, *out_jnl_len, out_final, *out_final_len, 1000ULL,
        NULL, &out_rep->full_records_replayed, NULL);
    out_rep->ckpt_replay_ok = probe_verify_oo_checkpoint_replay_(
        out_jnl, *out_jnl_len, (uint32_t)ckpt_seq, out_ckpt, *out_ckpt_len,
        out_final, *out_final_len, &out_rep->ckpt_records_replayed, NULL);

    // Verify 1-bit corruption of `v1.5` journal, checkpoint, and final state all fail closed
    out_jnl[*out_jnl_len - 1u] ^= 0x01u;
    out_rep->corrupt_jnl_rejected = !probe_verify_oo_full_replay_(
        out_jnl, *out_jnl_len, out_final, *out_final_len, 1000ULL, NULL, NULL, NULL);
    out_jnl[*out_jnl_len - 1u] ^= 0x01u;

    out_ckpt[*out_ckpt_len - 1u] ^= 0x01u;
    out_rep->corrupt_ckpt_rejected = !probe_verify_oo_checkpoint_replay_(
        out_jnl, *out_jnl_len, (uint32_t)ckpt_seq, out_ckpt, *out_ckpt_len,
        out_final, *out_final_len, NULL, NULL);
    out_ckpt[*out_ckpt_len - 1u] ^= 0x01u;

    out_final[*out_final_len - 1u] ^= 0x01u;
    out_rep->corrupt_state_rejected = !probe_verify_oo_full_replay_(
        out_jnl, *out_jnl_len, out_final, *out_final_len, 1000ULL, NULL, NULL, NULL);
    out_final[*out_final_len - 1u] ^= 0x01u;
    return true;
}
