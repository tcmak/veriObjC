# Journal v1 Checkpoint Replay Golden Corpus & Trust Model (`Task 7e.3`)

## Trust Model (`O(events since mark)`)

`rt_journal_replay_from_checkpoint_vobj` (`<host/journal_replay.h>`) deliberately does **not** re-scan or re-hash journal records `0 .. checkpoint_seq - 1`—that is the computational reason checkpointed replay runs in $O(\text{events since mark})$ rather than $O(\text{full history})$ (Savine Ch. 13 check-pointing discipline).

Instead, safety at the checkpoint boundary is enforced fail-closed by verifying:
1. The outer `VOBJ v1` integrity header and FNV-1a-32 checksum on both the journal image and the checkpoint state snapshot image.
2. The checkpoint record at `recs[checkpoint_seq]` (`source_kind == VERIOBJC_JOURNAL_SRC_CHECKPOINT`, `seq == checkpoint_seq`, `payload_len == 32`, and self-consistent `veriobjc_journal_record_hash`).
3. Cryptographic/hash binding between `struct veriobjc_journal_checkpoint_v1` inside `recs[checkpoint_seq].payload` and the checkpoint `VOBJ v1` snapshot (`journal_seq`, `tick_raw`, `chain_hash_at_mark`, `state_type_tag`, `state_payload_bytes`, and `state_vobj_checksum == ckpt_hdr.checksum`).
4. Contiguous `prev_chain_hash -> chain_hash`, sequence monotonicity, and non-decreasing `tick_raw` across every post-checkpoint record `checkpoint_seq + 1 .. N - 1`, followed by bit-exact byte comparison against the expected final `VOBJ v1` state image.

## Corpus Files

- `accept/ckpt_6event_journal.{bin,json}` — 6-record `Journal v1` frame (2 pre-mark events, checkpoint marker at `seq=2`, 3 post-mark events).
- `accept/ckpt_at_seq2_state.{bin,json}` — Mid-run `VOBJ v1` book state snapshot captured at `seq=2`, `tick=25`.
- `accept/ckpt_final_state.{bin,json}` — Expected final `VOBJ v1` book state after replaying `seq=3..5`.
- `reject/mismatched_ckpt_checksum.{bin,json}` — Valid `VOBJ v1` state frame whose payload/checksum does not match `recs[2]`'s `state_vobj_checksum` (`RT_JOURNAL_REPLAY_ERR_CHECKPOINT_MISMATCH`).
- `reject/tampered_post_ckpt_chain.{bin,json}` — Journal with valid outer `VOBJ v1` checksum but broken post-checkpoint FNV-1a chain link at `seq=4` (`RT_JOURNAL_REPLAY_ERR_CHAIN_HASH`).
- `reject/post_ckpt_divergent_state.{bin,json}` — Altered final `VOBJ v1` state image triggering byte-exact divergence (`RT_JOURNAL_REPLAY_ERR_STATE_DIVERGENCE`).
