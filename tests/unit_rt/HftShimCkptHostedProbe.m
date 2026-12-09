// Hosted-shim probe compiling OO examples/lowlatency/pipeline_checkpoint_replay.m
// WITHOUT VERIOBJC_BAREMETAL_BUILD so TestRtFreestandingMem asserts byte-identical journals.

#define run_pipeline_checkpoint_replay_to_journal hft_probe_ckpt_replay_hosted_journal
#define run_pipeline_checkpoint_replay_belief     hft_probe_ckpt_replay_hosted_belief_
#include "../../examples/lowlatency/pipeline_checkpoint_replay.m"
#undef run_pipeline_checkpoint_replay_to_journal
#undef run_pipeline_checkpoint_replay_belief
