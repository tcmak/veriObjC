// Hosted-shim probe compiling OO examples/lowlatency/pipeline_batch_drain.m
// WITHOUT VERIOBJC_BAREMETAL_BUILD so TestRtFreestandingMem asserts byte-identical journals & metrics.

#define run_pipeline_batch_drain_with_metrics hft_probe_batch_drain_hosted_metrics
#define run_pipeline_batch_drain_to_journal   hft_probe_batch_drain_hosted_journal
#define run_pipeline_batch_drain_belief       hft_probe_batch_drain_hosted_belief_
#include "../../examples/lowlatency/pipeline_batch_drain.m"
#undef run_pipeline_batch_drain_with_metrics
#undef run_pipeline_batch_drain_to_journal
#undef run_pipeline_batch_drain_belief
