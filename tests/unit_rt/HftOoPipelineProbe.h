#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct hft_oo_probe_nine_report {
    uint32_t live_active_orders;
    uint32_t live_best_bid_ticks;
    uint32_t replayed_active_orders;
    uint32_t replayed_best_bid_ticks;
    uint32_t full_records_replayed;
    uint32_t ckpt_records_replayed;
    uint32_t full_state_builds;
    uint32_t ckpt_state_builds;
    bool     serialize_rejected_undersized_buf;
    bool     full_replay_ok;
    bool     ckpt_replay_ok;
};

struct hft_oo_probe_capacity_report {
    uint32_t max_orders_constant;
    uint32_t live_active_orders;
    uint32_t replayed_active_orders;
    uint32_t rejected_adds;
    bool     direct_add_when_full_returned_err;
    bool     full_book_replay_ok;
    bool     step_failed_closed_on_journal_full;
};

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
);

bool hft_oo_probe_run_nine_orders_and_replay(
    struct hft_oo_probe_nine_report *out_rep
);

bool hft_oo_probe_run_full_book_and_journal_error_checks(
    struct hft_oo_probe_capacity_report *out_rep
);

bool hft_oo_probe_unoverridden_pollable_fails_closed(
    bool *out_poll_returned_err,
    uint32_t *out_poll_err_code,
    bool *out_runloop_step_rejected
);

struct hft_oo_probe_a2_report {
    uint32_t live_active_orders;
    uint32_t live_best_bid_ticks;
    bool     full_replay_ok;
    bool     ckpt_replay_ok;
};

struct hft_oo_probe_a3_report {
    uint32_t live_rejected_adds;
    uint32_t replayed_rejected_adds;
    bool     rejected_add_replay_matches;
    bool     failed_append_replay_matches_live;
};

struct hft_oo_probe_a4_report {
    uint32_t live_active_orders;
    uint32_t live_rejected_adds;
    bool     replay_ok;
};

struct hft_oo_probe_a6_report {
    uint32_t live_unknown_modifies;
    uint32_t live_unknown_cancels;
    uint32_t replayed_unknown_modifies;
    uint32_t replayed_unknown_cancels;
    bool     replay_ok;
};

struct hft_oo_probe_a1_report {
    uint32_t live_active_orders;
    uint32_t live_best_bid_ticks;
    bool     full_replay_ok;
    bool     ckpt_replay_ok;
};

struct hft_oo_probe_b8_report {
    uint32_t invalid_state_step_err;
    uint32_t journal_full_step_err;
    uint32_t clock_regression_step_err;
    uint32_t unknown_trade_err;
    uint32_t matched_trade_lots;
    bool     null_snapshot_returned_false;
    bool     valid_snapshot_returned_true;
    bool     errors_are_distinct;
};

struct hft_oo_probe_step2_report {
    uint32_t timer_step_err;
    uint32_t ack_step_err;
    uint32_t live_active_after_failed_expiry;
    uint32_t unconsumed_acks_after_failed_poll;
    bool     expiry_replay_matches_live;
    bool     ack_replay_matches_live;
};

bool hft_oo_probe_sweep_a2_64bit_order_ids(struct hft_oo_probe_a2_report *out_rep);
bool hft_oo_probe_sweep_a3_journal_first_invariants(struct hft_oo_probe_a3_report *out_rep);
bool hft_oo_probe_sweep_a4_timer_refusal_fails_add(struct hft_oo_probe_a4_report *out_rep);
bool hft_oo_probe_sweep_a6_unknown_modify_and_cancel(struct hft_oo_probe_a6_report *out_rep);
bool hft_oo_probe_sweep_a1_slot_reclamation_65_cycles(struct hft_oo_probe_a1_report *out_rep);
bool hft_oo_probe_sweep_b8_error_protocol(struct hft_oo_probe_b8_report *out_rep);
struct hft_oo_probe_step7_report {
    uint32_t tob_records_after_unknown_events;
    uint32_t tob_records_after_real_add;
    uint32_t dropped_tob_ticks_after_burst;
    bool     replay_ok;
};

struct hft_oo_probe_fable1_report {
    bool     corrupt_journal_prepare_rejected;
    bool     forged_timer_expire_aborted_replay;
    bool     zero_qty_modify_rejected;
    uint32_t active_order_qty_after_zero_modify;
    bool     audit_full_step_returned_err;
    uint32_t audit_full_step_err_code;
    uint32_t audit_full_journal_bytes_delta;
    uint32_t audit_full_book_lots_during_stall;
    uint32_t audit_full_book_lots_after_drain_retry;
    uint32_t journal_full_rx_frames_preserved;
    uint32_t live_unknown_cancels;
    uint32_t replayed_unknown_cancels;
    uint32_t live_unknown_trades;
    uint32_t replayed_unknown_trades;
    uint32_t live_timer_refused_adds;
    uint32_t replayed_timer_refused_adds;
    bool     unknown_cancel_replay_ok;
};

struct hft_oo_probe_fable2_report {
    uint64_t ckpt_tick;
    uint16_t ckpt_acked_batches;
    bool     shim_ckpt_replay_ok;
    uint64_t shim_replayed_last_tick;
    uint16_t shim_replayed_acked_batches;
    bool     direct_replayer_ok;
    uint64_t direct_replayed_last_tick;
    uint16_t direct_replayed_acked_batches;
};

bool hft_oo_probe_step2_journal_first_all_sources(struct hft_oo_probe_step2_report *out_rep);
bool hft_oo_probe_step7_slice_fixes(struct hft_oo_probe_step7_report *out_rep);
struct hft_oo_probe_7f8_wire_report {
    bool     all_valid_kinds_roundtrip_ok;
    bool     null_and_header_trunc_rejected;
    bool     add_and_mod_trunc_rejected;
    bool     oversized_and_trailing_rejected;
    bool     unknown_kind_rejected;
    bool     pipeline_bad_ingress_rejected;
    bool     replayer_corrupt_wire_rejected;
};

struct hft_oo_probe_7f8_feed_report {
    uint32_t total_wire_messages;
    uint32_t ckpt_active_orders;
    uint32_t final_active_orders;
    uint32_t duplicate_id_adds;
    uint32_t capacity_rejected_adds;
    uint32_t unknown_cancels;
    uint32_t unknown_modifies;
    uint32_t unknown_trades;
    uint16_t expired_orders;
    uint16_t acked_batches;
    uint32_t full_records_replayed;
    uint32_t ckpt_records_replayed;
    uint64_t checkpoint_seq;
    bool     full_replay_ok;
    bool     ckpt_replay_ok;
    bool     corrupt_jnl_rejected;
    bool     corrupt_ckpt_rejected;
    bool     corrupt_state_rejected;
};

bool hft_oo_probe_fable1_honest_outcomes_and_backpressure(struct hft_oo_probe_fable1_report *out_rep);
bool hft_oo_probe_fable2_checkpoint_preserves_tick_and_acks(struct hft_oo_probe_fable2_report *out_rep);
bool hft_oo_probe_sealed_clocks_full_coverage(void);
bool hft_oo_probe_7f8_wire_byte_parser_and_negatives(struct hft_oo_probe_7f8_wire_report *out_rep);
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
);

#ifdef __cplusplus
}
#endif
