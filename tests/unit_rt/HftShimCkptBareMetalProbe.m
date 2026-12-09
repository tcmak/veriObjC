// Bare-metal-shim probe compiling OO examples/lowlatency/pipeline_checkpoint_replay.m
// WITH -DVERIOBJC_BAREMETAL_BUILD=1 so TestRtFreestandingMem asserts byte-identical journals.

#define VERIOBJC_BAREMETAL_BUILD 1

#define run_pipeline_checkpoint_replay_to_journal hft_probe_ckpt_replay_baremetal_journal
#define run_pipeline_checkpoint_replay_belief     hft_probe_ckpt_replay_baremetal_belief_
#include "../../examples/lowlatency/pipeline_checkpoint_replay.m"
#undef run_pipeline_checkpoint_replay_to_journal
#undef run_pipeline_checkpoint_replay_belief

static bool hft_noop_replay_step_bm_(const struct veriobjc_journal_record_v1 *rec, void *ctx) {
    (void)rec;
    (void)ctx;
    return true;
}

veriObjC(cold, effect_io)
void hft_probe_baremetal_full_replay_summary_on_dirty_out(
    const uint8_t *jnl_buf,
    size_t jnl_len,
    uint32_t *out_status,
    uint32_t *out_records_replayed,
    uint32_t *out_final_hash
) {
    uint8_t dummy_payload[4] = { 1u, 2u, 3u, 4u };
    uint8_t dummy_vobj[sizeof(struct veriobjc_tape_header) + 4u];
    (void)veriobjc_to_bytes(dummy_payload, sizeof(dummy_payload), 1u, 0x7777u, dummy_vobj, sizeof(dummy_vobj));
    struct hft_shim_replay_summary sum;
    __builtin_memset(&sum, 0xA5, sizeof(sum));
    (void)hft_shim_verify_full_replay(
        jnl_buf, jnl_len, hft_noop_replay_step_bm_, NULL,
        dummy_payload, sizeof(dummy_payload), 1u, 0x7777u,
        dummy_vobj, sizeof(dummy_vobj), &sum);
    *out_status           = (uint32_t)sum.status;
    *out_records_replayed = sum.records_replayed;
    *out_final_hash       = sum.final_chain_hash;
}
