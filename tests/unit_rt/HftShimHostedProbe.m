// Hosted-shim probe compiling examples/lowlatency/pipeline_{batch_drain,checkpoint_replay}.m
// WITHOUT VERIOBJC_BAREMETAL_BUILD so TestRtFreestandingMem asserts byte-identical journals.

#define run_pipeline_batch_drain_to_journal hft_probe_batch_drain_hosted_journal
#define run_pipeline_batch_drain_belief     hft_probe_batch_drain_hosted_belief_
#include "../../examples/lowlatency/pipeline_batch_drain.m"
#undef run_pipeline_batch_drain_to_journal
#undef run_pipeline_batch_drain_belief

#define run_pipeline_checkpoint_replay_to_journal hft_probe_ckpt_replay_hosted_journal
#define run_pipeline_checkpoint_replay_belief     hft_probe_ckpt_replay_hosted_belief_
#include "../../examples/lowlatency/pipeline_checkpoint_replay.m"
#undef run_pipeline_checkpoint_replay_to_journal
#undef run_pipeline_checkpoint_replay_belief
