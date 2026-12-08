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
    bool     compat_v1_rejected_truncation;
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

#ifdef __cplusplus
}
#endif
