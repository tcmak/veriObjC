// Bare-metal-shim probe compiling OO examples/lowlatency/pipeline_checkpoint_replay.m
// WITH -DVERIOBJC_BAREMETAL_BUILD=1 so TestRtFreestandingMem asserts byte-identical journals.

#define VERIOBJC_BAREMETAL_BUILD 1

#define run_pipeline_checkpoint_replay_to_journal hft_probe_ckpt_replay_baremetal_journal
#define run_pipeline_checkpoint_replay_belief     hft_probe_ckpt_replay_baremetal_belief_
#include "../../examples/lowlatency/pipeline_checkpoint_replay.m"
#undef run_pipeline_checkpoint_replay_to_journal
#undef run_pipeline_checkpoint_replay_belief
