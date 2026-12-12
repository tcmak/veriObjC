// Bare-metal-shim probe compiling OO examples/lowlatency/pipeline_checkpoint_replay.m
// WITH -DVERIOBJC_BAREMETAL_BUILD=1 so TestRtFreestandingMem asserts byte-identical journals.

#define VERIOBJC_BAREMETAL_BUILD 1

#define run_pipeline_checkpoint_replay_to_journal hft_probe_ckpt_replay_baremetal_journal
#define run_pipeline_checkpoint_replay_belief     hft_probe_ckpt_replay_baremetal_belief_
#include "../../examples/lowlatency/pipeline_checkpoint_replay.m"
#undef run_pipeline_checkpoint_replay_to_journal
#undef run_pipeline_checkpoint_replay_belief

veriObjC(cold)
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

veriObjC(cold)
static bool hft_ckpt_step_set_second_bm_(const struct veriobjc_journal_record_v1 *rec, void *ctx) {
    (void)rec;
    ((uint8_t *)ctx)[1] = 2u;
    return true;
}

veriObjC(cold, effect_io)
void hft_probe_baremetal_ckpt_replay_summary_on_dirty_out(
    uint32_t *out_status,
    uint32_t *out_records_replayed,
    uint32_t *out_final_hash
) {
    static HftOoTrafficJournal jnl;
    vjournal_init(&jnl, (vticks){ .raw = 100ULL });
    uint8_t state_before[4] = { 1u, 0u, 0u, 0u };
    uint8_t state_after[4]  = { 1u, 2u, 0u, 0u };
    uint8_t ckpt_vobj[sizeof(struct veriobjc_tape_header) + 4u];
    uint8_t final_vobj[sizeof(struct veriobjc_tape_header) + 4u];
    size_t ckpt_len = 0u;
    size_t final_len = veriobjc_to_bytes(state_after, 4u, 1u, 0x7777u, final_vobj, sizeof(final_vobj));
    (void)vjournal_append_raw(&jnl, (vticks){ .raw = 100ULL }, VJOURNAL_SRC_DMA_RING, 1u, state_before, 4u);
    struct veriobjc_journal_checkpoint_v1 desc;
    (void)vjournal_mark_checkpoint(
        &jnl, (vticks){ .raw = 110ULL }, HFT_JSRC_CHECKPOINT,
        state_before, 4u, 1u, 0x7777u,
        ckpt_vobj, sizeof(ckpt_vobj), &ckpt_len, &desc);
    (void)vjournal_append_raw(&jnl, (vticks){ .raw = 120ULL }, VJOURNAL_SRC_DMA_RING, 1u, state_after, 4u);
    static uint8_t jnl_bytes[8192] veriObjC(aligned(8));
    size_t jnl_len = 0u;
    (void)vjournal_to_bytes(&jnl, jnl_bytes, sizeof(jnl_bytes), &jnl_len);

    uint8_t working[4] = {};
    struct hft_shim_replay_summary sum;
    __builtin_memset(&sum, 0xA5, sizeof(sum));
    (void)hft_shim_verify_checkpoint_replay(
        jnl_bytes, jnl_len, (uint32_t)desc.journal_seq, ckpt_vobj, ckpt_len,
        hft_ckpt_step_set_second_bm_, working,
        working, 4u, 1u, 0x7777u,
        final_vobj, final_len, &sum);
    *out_status           = (uint32_t)sum.status;
    *out_records_replayed = sum.records_replayed;
    *out_final_hash       = sum.final_chain_hash;
}
