// valid_objc_checkpoint_replay_in_nolatency.m — Dual-Direction Ban Corpus (Task 7e.3)
// Valid Objective-C under stock Clang 23 (-Werror clean); rejected by VeriObjCPlugin
// because `@cold` host checkpoint replay is called from a `@nolatency` function.

#include "veriobjc_runtime.h"
#include <host/journal_replay.h>

static bool corpus_ckpt_step(const struct veriobjc_journal_record_v1 *rec, void *ctx) {
    (void)rec;
    (void)ctx;
    return true;
}

__attribute__((annotate("objc_nolatency")))
enum rt_journal_replay_status corpus_bad_ckpt_replay_in_steady(
    const void *jnl, size_t jnl_len,
    const void *ckpt, size_t ckpt_len,
    uint64_t *st,
    const void *exp, size_t exp_len
) {
    return rt_journal_replay_from_checkpoint_vobj(
        jnl, jnl_len, 0u, ckpt, ckpt_len,
        corpus_ckpt_step, st, st, sizeof(*st), 1u, 0x2222u, exp, exp_len, NULL);
}
