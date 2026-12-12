// test_banned_checkpoint_replay_in_nolatency.m — Task 7e.3 Negative Plugin Test
// Host checkpoint replay (`rt_journal_replay_from_checkpoint_vobj`) uses `@cold`
// hosted verification and cannot be invoked inside a `@nolatency` hot path.
#include "veriobjc_runtime.h"
#include <host/journal_replay.h>

veriObjC(cold)
static bool dummy_step(const struct veriobjc_journal_record_v1 *rec, void *ctx) {
    (void)rec;
    (void)ctx;
    return true;
}

veriObjC(nolatency)
int illegal_replay_in_nolatency(
    const void *jnl_buf, size_t jnl_len,
    const void *ckpt_buf, size_t ckpt_len,
    uint64_t *state,
    const void *exp_buf, size_t exp_len
) {
    return (int)rt_journal_replay_from_checkpoint_vobj(
        jnl_buf, jnl_len, 0u, ckpt_buf, ckpt_len,
        dummy_step, state, state, sizeof(*state), 1u, 0x1111u, exp_buf, exp_len, NULL);
}
