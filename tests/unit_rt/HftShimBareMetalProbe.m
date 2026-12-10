// Bare-metal-shim probe compiling OO examples/lowlatency/pipeline_batch_drain.m
// WITH -DVERIOBJC_BAREMETAL_BUILD=1 so TestRtFreestandingMem asserts byte-identical journals & metrics.

#define VERIOBJC_BAREMETAL_BUILD 1

#define run_pipeline_batch_drain_with_metrics hft_probe_batch_drain_baremetal_metrics
#define run_pipeline_batch_drain_to_journal   hft_probe_batch_drain_baremetal_journal
#define run_pipeline_batch_drain_belief       hft_probe_batch_drain_baremetal_belief_
#include "../../examples/lowlatency/pipeline_batch_drain.m"
#undef run_pipeline_batch_drain_with_metrics
#undef run_pipeline_batch_drain_to_journal
#undef run_pipeline_batch_drain_belief
