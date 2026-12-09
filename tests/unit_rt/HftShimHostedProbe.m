// Hosted-shim probe compiling examples/lowlatency/pipeline_batch_drain.m
// WITHOUT VERIOBJC_BAREMETAL_BUILD so TestRtFreestandingMem asserts byte-identical journals.

#define run_pipeline_batch_drain_to_journal hft_probe_batch_drain_hosted_journal
#define run_pipeline_batch_drain_belief     hft_probe_batch_drain_hosted_belief_
#include "../../examples/lowlatency/pipeline_batch_drain.m"
#undef run_pipeline_batch_drain_to_journal
#undef run_pipeline_batch_drain_belief
