// ---------------------------------------------------------------------------
// TestSys0HwTickProbe.cpp — Task 7a.7 Dedicated Host-Side Hardware Tick Probe
//
// RULE 10 EXCEPTION (THIS FILE ONLY):
//   Phase 7a Rule 10 forbids hardware `sys0_rdtsc` / `sys0_read_ticks()` reads
//   inside deterministic unit tests (`TestSys0Time.cpp`, `TestSys0Caps.cpp`,
//   `TestVstdTimer.cpp`, `TestVstdRunloop.cpp`, `TestVstdJournal.cpp`), which
//   must run exclusively on injected virtual tick sources.
//
//   Following the Task 4.1 `TestBenchHarness.cpp` precedent (host-side tests
//   are the sanctioned consumers of hardware cycle counters), this single file
//   is granted an explicit narrow Rule 10 exception solely to execute
//   `sys0_read_ticks()` (`<sys0/time.h>` lines 70-73) and verify basic
//   non-decreasing monotonicity via the branchless `vticks` helpers.
//
// RULE 6 DISCIPLINE (COLLECT, CLAIM NOTHING):
//   Asserts only `vticks_ge(t1, t0)` (`!vticks_lt(t1, t0)`). Makes zero
//   wall-clock, cycle-delta, latency, frequency, or drift claims.
// ---------------------------------------------------------------------------

#include "CppUTest/TestHarness.h"

extern "C" {
#include "veriobjc_runtime.h"
#include <sys0/time.h>
}

TEST_GROUP(Sys0HwTickProbeGroup) {};

TEST(Sys0HwTickProbeGroup, HardwareReadTicksExecutesAndIsNonDecreasing) {
    vticks t0 = sys0_read_ticks();
    vticks t1 = sys0_read_ticks();

    CHECK_TRUE(vticks_ge(t1, t0));
    CHECK_FALSE(vticks_lt(t1, t0));
}
