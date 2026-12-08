#include "HftOoPipelineProbe.h"
#include "veriobjc_runtime.h"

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
    (void)out_jnl;
    (void)jnl_cap;
    (void)out_jnl_len;
    (void)out_ckpt;
    (void)ckpt_cap;
    (void)out_ckpt_len;
    (void)out_final;
    (void)final_cap;
    (void)out_final_len;
    (void)out_ckpt_seq;
    return false;
}

veriObjC(cold, effect_io, effect_blocking)
bool hft_oo_probe_run_nine_orders_and_replay(
    struct hft_oo_probe_nine_report *out_rep
) {
    (void)out_rep;
    return false;
}

veriObjC(cold, effect_io, effect_blocking)
bool hft_oo_probe_run_full_book_and_journal_error_checks(
    struct hft_oo_probe_capacity_report *out_rep
) {
    (void)out_rep;
    return false;
}
