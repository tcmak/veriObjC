#include "CppUTest/TestHarness.h"

extern "C" {
#include "veriobjc_runtime.h"
#include <vstd/timer.h>
}

// ---------------------------------------------------------------------------
// Virtual tick source for deterministic testing (Rule 10: no wall-clock reads)
// ---------------------------------------------------------------------------

struct timer_vtick_state {
    uint64_t current_tick;
};

static vticks timer_vtick_reader(void *ctx) {
    struct timer_vtick_state *state = (struct timer_vtick_state *)ctx;
    return (vticks){ .raw = state->current_tick };
}

// ---------------------------------------------------------------------------
// Define test wheel types
// ---------------------------------------------------------------------------

// Small wheel: 3 bits/level, 2 levels, 16 max timers
// Level 0: 8 buckets, Level 1: 8 buckets
// Horizon: 2^(3*2) = 64 ticks
vtimer_wheel_def(TestWheel, 3, 2, 16);

// Tiny wheel: 2 bits/level, 2 levels, 4 max timers
// Level 0: 4 buckets, Level 1: 4 buckets
// Horizon: 2^(2*2) = 16 ticks
vtimer_wheel_def(TinyWheel, 2, 2, 4);

// Three-level wheel: 2 bits/level, 3 levels, 8 max timers
// Level 0: 4, Level 1: 4, Level 2: 4; Horizon: 2^(2*3) = 64 ticks
vtimer_wheel_def(ThreeLevelWheel, 2, 3, 8);

// Single-level wheel: 3 bits/level, 1 level, 4 max timers (Horizon: 8 ticks)
vtimer_wheel_def(SingleLevelWheel, 3, 1, 4);

// ---------------------------------------------------------------------------
// TEST GROUP: VstdTimerGroup — Task 7a.3 Hierarchical Timing Wheel & Deadlines
// ---------------------------------------------------------------------------

TEST_GROUP(VstdTimerGroup) {};

// --- New vticks/vns comparison helpers (gt, ge) ---

TEST(VstdTimerGroup, VticksGtGe) {
    vticks a = { .raw = 100ULL };
    vticks b = { .raw = 50ULL };
    vticks c = { .raw = 100ULL };

    CHECK_TRUE(vticks_gt(a, b));
    CHECK_FALSE(vticks_gt(b, a));
    CHECK_FALSE(vticks_gt(a, c));

    CHECK_TRUE(vticks_ge(a, b));
    CHECK_FALSE(vticks_ge(b, a));
    CHECK_TRUE(vticks_ge(a, c));
}

TEST(VstdTimerGroup, VnsGtGe) {
    vns a = { .raw = 1000ULL };
    vns b = { .raw = 300ULL };
    vns c = { .raw = 1000ULL };

    CHECK_TRUE(vns_gt(a, b));
    CHECK_FALSE(vns_gt(b, a));
    CHECK_FALSE(vns_gt(a, c));

    CHECK_TRUE(vns_ge(a, b));
    CHECK_FALSE(vns_ge(b, a));
    CHECK_TRUE(vns_ge(a, c));
}

// --- vdeadline ---

TEST(VstdTimerGroup, DeadlineAfterNormal) {
    vticks now = { .raw = 100ULL };
    vticks delta = { .raw = 50ULL };
    vdeadline d = vdeadline_after(now, delta);
    UNSIGNED_LONGS_EQUAL(150ULL, d.expiry.raw);
    CHECK_FALSE(vdeadline_expired(d, now));
    vticks later = { .raw = 150ULL };
    CHECK_TRUE(vdeadline_expired(d, later));
    vticks past = { .raw = 200ULL };
    CHECK_TRUE(vdeadline_expired(d, past));
}

TEST(VstdTimerGroup, DeadlineAfterOverflowSaturates) {
    vticks now = { .raw = UINT64_MAX - 10ULL };
    vticks delta = { .raw = 20ULL };
    vdeadline d = vdeadline_after(now, delta);
    // Overflow: saturates to UINT64_MAX
    UNSIGNED_LONGS_EQUAL(UINT64_MAX, d.expiry.raw);
}

TEST(VstdTimerGroup, DeadlineExpiredEdgeCases) {
    vticks now = { .raw = 100ULL };
    vticks delta = { .raw = 0ULL };
    vdeadline d = vdeadline_after(now, delta);
    // Deadline at exactly now: expired immediately
    UNSIGNED_LONGS_EQUAL(100ULL, d.expiry.raw);
    CHECK_TRUE(vdeadline_expired(d, now));
}

// --- Timer Wheel Init ---

TEST(VstdTimerGroup, WheelInit) {
    TestWheel wheel;
    vticks start = { .raw = 1000ULL };
    vtimer_wheel_init(&wheel, start);

    UNSIGNED_LONGS_EQUAL(1000ULL, wheel.core.now.raw);
    UNSIGNED_LONGS_EQUAL(0u, wheel.core.active_count);
    UNSIGNED_LONGS_EQUAL(3u, wheel.core.bits_per_level);
    UNSIGNED_LONGS_EQUAL(2u, wheel.core.num_levels);
    UNSIGNED_LONGS_EQUAL(8u, wheel.core.slots_per_level);
    UNSIGNED_LONGS_EQUAL(64ULL, wheel.core.horizon);
    UNSIGNED_LONGS_EQUAL(16u, wheel.core.max_timers);
}

// --- Schedule ---

TEST(VstdTimerGroup, ScheduleNormal) {
    TestWheel wheel;
    vticks start = { .raw = 0ULL };
    vtimer_wheel_init(&wheel, start);

    vdeadline d = vdeadline_after(start, (vticks){ .raw = 5ULL });
    vtimer_status_t rc = vtimer_wheel_schedule(&wheel, 0u, d);
    CHECK_EQUAL(VTIMER_OK, rc);
    UNSIGNED_LONGS_EQUAL(1u, wheel.core.active_count);
}

TEST(VstdTimerGroup, SchedulePastDeadline) {
    TestWheel wheel;
    vticks start = { .raw = 100ULL };
    vtimer_wheel_init(&wheel, start);

    // Deadline in the past
    vdeadline d = { .expiry = { .raw = 50ULL } };
    vtimer_status_t rc = vtimer_wheel_schedule(&wheel, 0u, d);
    CHECK_EQUAL(VTIMER_ERR_PAST_DEADLINE, rc);
    UNSIGNED_LONGS_EQUAL(0u, wheel.core.active_count);
}

TEST(VstdTimerGroup, ScheduleHorizonOverflow) {
    TestWheel wheel;
    vticks start = { .raw = 0ULL };
    vtimer_wheel_init(&wheel, start);

    // Horizon is 64 ticks; schedule at tick 100
    vdeadline d = { .expiry = { .raw = 100ULL } };
    vtimer_status_t rc = vtimer_wheel_schedule(&wheel, 0u, d);
    CHECK_EQUAL(VTIMER_ERR_HORIZON_OVERFLOW, rc);
}

TEST(VstdTimerGroup, ScheduleCapacityFull) {
    TinyWheel wheel;
    vticks start = { .raw = 0ULL };
    vtimer_wheel_init(&wheel, start);

    // Fill all 4 timer slots
    for (uint32_t i = 0u; i < 4u; ++i) {
        vdeadline d = vdeadline_after(start, (vticks){ .raw = (uint64_t)(i + 1u) });
        vtimer_status_t rc = vtimer_wheel_schedule(&wheel, i, d);
        CHECK_EQUAL(VTIMER_OK, rc);
    }
    UNSIGNED_LONGS_EQUAL(4u, wheel.core.active_count);

    // 5th timer exceeds capacity
    vdeadline d5 = vdeadline_after(start, (vticks){ .raw = 5ULL });
    vtimer_status_t rc = vtimer_wheel_schedule(&wheel, 4u, d5);
    CHECK_EQUAL(VTIMER_ERR_CAPACITY_FULL, rc);
}

TEST(VstdTimerGroup, ScheduleDuplicateSlotId) {
    TestWheel wheel;
    vticks start = { .raw = 0ULL };
    vtimer_wheel_init(&wheel, start);

    vdeadline d1 = vdeadline_after(start, (vticks){ .raw = 5ULL });
    CHECK_EQUAL(VTIMER_OK, vtimer_wheel_schedule(&wheel, 0u, d1));

    // Scheduling same slot_id again should fail (slot already active)
    vdeadline d2 = vdeadline_after(start, (vticks){ .raw = 10ULL });
    CHECK_EQUAL(VTIMER_ERR_CAPACITY_FULL, vtimer_wheel_schedule(&wheel, 0u, d2));
}

// --- Advance ---

TEST(VstdTimerGroup, AdvanceSingleExpiry) {
    TestWheel wheel;
    vticks start = { .raw = 0ULL };
    vtimer_wheel_init(&wheel, start);

    vdeadline d = vdeadline_after(start, (vticks){ .raw = 5ULL });
    vtimer_wheel_schedule(&wheel, 3u, d);

    uint32_t expired[16];
    uint32_t count = 0u;

    // Advance to tick 4: nothing expires
    vtimer_status_t rc = vtimer_wheel_advance(&wheel, (vticks){ .raw = 4ULL },
                                               expired, 16u, &count);
    CHECK_EQUAL(VTIMER_OK, rc);
    UNSIGNED_LONGS_EQUAL(0u, count);

    // Advance to tick 5: timer 3 expires
    rc = vtimer_wheel_advance(&wheel, (vticks){ .raw = 5ULL },
                              expired, 16u, &count);
    CHECK_EQUAL(VTIMER_OK, rc);
    UNSIGNED_LONGS_EQUAL(1u, count);
    UNSIGNED_LONGS_EQUAL(3u, expired[0]);
    UNSIGNED_LONGS_EQUAL(0u, wheel.core.active_count);
}

TEST(VstdTimerGroup, AdvanceMultipleExpiry) {
    TestWheel wheel;
    vticks start = { .raw = 0ULL };
    vtimer_wheel_init(&wheel, start);

    // Schedule 3 timers at ticks 2, 4, 4
    vtimer_wheel_schedule(&wheel, 0u, vdeadline_after(start, (vticks){ .raw = 2ULL }));
    vtimer_wheel_schedule(&wheel, 1u, vdeadline_after(start, (vticks){ .raw = 4ULL }));
    vtimer_wheel_schedule(&wheel, 2u, vdeadline_after(start, (vticks){ .raw = 4ULL }));

    uint32_t expired[16];
    uint32_t count = 0u;

    // Advance to tick 5: all 3 timers expire
    vtimer_status_t rc = vtimer_wheel_advance(&wheel, (vticks){ .raw = 5ULL },
                                               expired, 16u, &count);
    CHECK_EQUAL(VTIMER_OK, rc);
    UNSIGNED_LONGS_EQUAL(3u, count);
    UNSIGNED_LONGS_EQUAL(0u, wheel.core.active_count);
}

TEST(VstdTimerGroup, AdvanceCascade) {
    TestWheel wheel;  // 3 bits/level, 2 levels: level 0 = 8 buckets, level 1 = 8 buckets
    vticks start = { .raw = 0ULL };
    vtimer_wheel_init(&wheel, start);

    // Schedule timer at tick 20 — goes into level 1 (delta 20 >= 8)
    vtimer_wheel_schedule(&wheel, 7u,
        vdeadline_after(start, (vticks){ .raw = 20ULL }));

    uint32_t expired[16];
    uint32_t count = 0u;

    // Advance to tick 15: timer not yet expired, but level 0 wraps at tick 8
    // triggering a cascade from level 1
    vtimer_status_t rc = vtimer_wheel_advance(&wheel, (vticks){ .raw = 15ULL },
                                               expired, 16u, &count);
    CHECK_EQUAL(VTIMER_OK, rc);
    UNSIGNED_LONGS_EQUAL(0u, count);
    UNSIGNED_LONGS_EQUAL(1u, wheel.core.active_count);  // still pending

    // Advance to tick 20: timer expires
    rc = vtimer_wheel_advance(&wheel, (vticks){ .raw = 20ULL },
                              expired, 16u, &count);
    CHECK_EQUAL(VTIMER_OK, rc);
    UNSIGNED_LONGS_EQUAL(1u, count);
    UNSIGNED_LONGS_EQUAL(7u, expired[0]);
}

TEST(VstdTimerGroup, AdvanceClockRegression) {
    TestWheel wheel;
    vticks start = { .raw = 100ULL };
    vtimer_wheel_init(&wheel, start);

    uint32_t expired[16];
    uint32_t count = 0u;

    // Try to advance backwards
    vtimer_status_t rc = vtimer_wheel_advance(&wheel, (vticks){ .raw = 50ULL },
                                               expired, 16u, &count);
    CHECK_EQUAL(VTIMER_ERR_CLOCK_REGRESSION, rc);
}

TEST(VstdTimerGroup, AdvanceOutputFull) {
    TestWheel wheel;
    vticks start = { .raw = 0ULL };
    vtimer_wheel_init(&wheel, start);

    // Schedule 4 timers all at tick 3
    for (uint32_t i = 0u; i < 4u; ++i) {
        vtimer_wheel_schedule(&wheel, i,
            vdeadline_after(start, (vticks){ .raw = 3ULL }));
    }

    uint32_t expired[2];  // Only space for 2
    uint32_t count = 0u;

    // Advance to tick 3: 4 timers expire but output holds only 2
    vtimer_status_t rc = vtimer_wheel_advance(&wheel, (vticks){ .raw = 3ULL },
                                               expired, 2u, &count);
    CHECK_EQUAL(VTIMER_OK_PARTIAL, rc);
    UNSIGNED_LONGS_EQUAL(2u, count);
    // 2 timers still active (not dropped)
    UNSIGNED_LONGS_EQUAL(2u, wheel.core.active_count);

    // Call again to drain remaining expired timers
    count = 0u;
    rc = vtimer_wheel_advance(&wheel, (vticks){ .raw = 3ULL },
                              expired, 2u, &count);
    CHECK_EQUAL(VTIMER_OK, rc);
    UNSIGNED_LONGS_EQUAL(2u, count);
    UNSIGNED_LONGS_EQUAL(0u, wheel.core.active_count);
}

// --- Cancel ---

TEST(VstdTimerGroup, CancelBeforeExpiry) {
    TestWheel wheel;
    vticks start = { .raw = 0ULL };
    vtimer_wheel_init(&wheel, start);

    vtimer_wheel_schedule(&wheel, 5u,
        vdeadline_after(start, (vticks){ .raw = 10ULL }));
    UNSIGNED_LONGS_EQUAL(1u, wheel.core.active_count);

    vtimer_status_t rc = vtimer_wheel_cancel(&wheel, 5u);
    CHECK_EQUAL(VTIMER_OK, rc);
    UNSIGNED_LONGS_EQUAL(0u, wheel.core.active_count);

    // Advancing past the cancelled deadline produces no expired IDs
    uint32_t expired[16];
    uint32_t count = 0u;
    vtimer_wheel_advance(&wheel, (vticks){ .raw = 15ULL },
                         expired, 16u, &count);
    UNSIGNED_LONGS_EQUAL(0u, count);
}

TEST(VstdTimerGroup, CancelInvalidId) {
    TestWheel wheel;
    vticks start = { .raw = 0ULL };
    vtimer_wheel_init(&wheel, start);

    // Cancel a slot that was never scheduled
    vtimer_status_t rc = vtimer_wheel_cancel(&wheel, 5u);
    CHECK_EQUAL(VTIMER_ERR_INVALID_ARG, rc);

    // Cancel out-of-range slot_id
    rc = vtimer_wheel_cancel(&wheel, 999u);
    CHECK_EQUAL(VTIMER_ERR_INVALID_ARG, rc);
}

TEST(VstdTimerGroup, CancelAlreadyExpired) {
    TestWheel wheel;
    vticks start = { .raw = 0ULL };
    vtimer_wheel_init(&wheel, start);

    vtimer_wheel_schedule(&wheel, 2u,
        vdeadline_after(start, (vticks){ .raw = 3ULL }));

    // Advance past deadline — timer expires
    uint32_t expired[16];
    uint32_t count = 0u;
    vtimer_wheel_advance(&wheel, (vticks){ .raw = 5ULL },
                         expired, 16u, &count);
    UNSIGNED_LONGS_EQUAL(1u, count);

    // Cancel the now-expired timer — should fail
    vtimer_status_t rc = vtimer_wheel_cancel(&wheel, 2u);
    CHECK_EQUAL(VTIMER_ERR_INVALID_ARG, rc);
}

// --- Spin Until ---

TEST(VstdTimerGroup, SpinUntilNormal) {
    struct timer_vtick_state state = { .current_tick = 100ULL };
    vdeadline d = vdeadline_after((vticks){ .raw = 100ULL }, (vticks){ .raw = 5ULL });

    // Poll function advances tick by 1 each call
    auto poll_fn = [](void *ctx) -> vticks {
        struct timer_vtick_state *s = (struct timer_vtick_state *)ctx;
        s->current_tick++;
        return (vticks){ .raw = s->current_tick };
    };

    vtimer_status_t rc = vtimer_spin_until(d, 100u, poll_fn, &state);
    CHECK_EQUAL(VTIMER_OK, rc);
    // Should have taken exactly 5 polls to reach tick 105
    UNSIGNED_LONGS_EQUAL(105ULL, state.current_tick);
}

TEST(VstdTimerGroup, SpinUntilBudgetExhausted) {
    struct timer_vtick_state state = { .current_tick = 0ULL };
    vdeadline d = vdeadline_after((vticks){ .raw = 0ULL }, (vticks){ .raw = 1000ULL });

    auto poll_fn = [](void *ctx) -> vticks {
        struct timer_vtick_state *s = (struct timer_vtick_state *)ctx;
        s->current_tick++;
        return (vticks){ .raw = s->current_tick };
    };

    vtimer_status_t rc = vtimer_spin_until(d, 10u, poll_fn, &state);
    CHECK_EQUAL(VTIMER_ERR_SPIN_BUDGET_EXHAUSTED, rc);
    UNSIGNED_LONGS_EQUAL(10ULL, state.current_tick);
}

TEST(VstdTimerGroup, SpinUntilInvalidArg) {
    vdeadline d = vdeadline_after((vticks){ .raw = 0ULL }, (vticks){ .raw = 10ULL });

    vtimer_status_t rc = vtimer_spin_until(d, 0u, timer_vtick_reader, NULL);
    CHECK_EQUAL(VTIMER_ERR_INVALID_ARG, rc);

    rc = vtimer_spin_until(d, 10u, NULL, NULL);
    CHECK_EQUAL(VTIMER_ERR_INVALID_ARG, rc);
}

// --- Null Pointer Guards ---

TEST(VstdTimerGroup, InitNullWheel) {
    vtimer_wheel_init((TestWheel *)NULL, (vticks){ .raw = 0ULL });
    // No crash — null guard
}

TEST(VstdTimerGroup, ScheduleNullWheel) {
    vdeadline d = vdeadline_after((vticks){ .raw = 0ULL }, (vticks){ .raw = 5ULL });
    vtimer_status_t rc = vtimer_wheel_schedule((TestWheel *)NULL, 0u, d);
    CHECK_EQUAL(VTIMER_ERR_INVALID_ARG, rc);
}

TEST(VstdTimerGroup, AdvanceNullWheel) {
    uint32_t expired[4];
    uint32_t count = 0u;
    vtimer_status_t rc = vtimer_wheel_advance((TestWheel *)NULL, (vticks){ .raw = 10ULL },
                                               expired, 4u, &count);
    CHECK_EQUAL(VTIMER_ERR_INVALID_ARG, rc);
}

TEST(VstdTimerGroup, CancelNullWheel) {
    vtimer_status_t rc = vtimer_wheel_cancel((TestWheel *)NULL, 0u);
    CHECK_EQUAL(VTIMER_ERR_INVALID_ARG, rc);
}

// --- Multi-level cascade (L2 -> L1 -> L0), boundary wrap, non-head cancel & edge guards ---

TEST(VstdTimerGroup, ThreeLevelCascadeAndWraparound) {
    ThreeLevelWheel wheel;
    vtimer_wheel_init(&wheel, (vticks){ .raw = 0ULL });

    // Schedule across L0 (tick 3), L1 (tick 9), L2->L0 (tick 18), and L2->L1->L0 (tick 21)
    CHECK_EQUAL(VTIMER_OK, vtimer_wheel_schedule(&wheel, 0u, (vdeadline){ .expiry = { .raw = 3ULL } }));
    CHECK_EQUAL(VTIMER_OK, vtimer_wheel_schedule(&wheel, 1u, (vdeadline){ .expiry = { .raw = 9ULL } }));
    CHECK_EQUAL(VTIMER_OK, vtimer_wheel_schedule(&wheel, 2u, (vdeadline){ .expiry = { .raw = 18ULL } }));
    CHECK_EQUAL(VTIMER_OK, vtimer_wheel_schedule(&wheel, 3u, (vdeadline){ .expiry = { .raw = 21ULL } }));

    uint32_t expired[8];
    uint32_t count = 0u;

    // Advance to 17: cascades L2[1] at tick 16 (slot 2 -> L0[2], slot 3 -> L1[1])
    CHECK_EQUAL(VTIMER_OK, vtimer_wheel_advance(&wheel, (vticks){ .raw = 17ULL }, expired, 8u, &count));
    UNSIGNED_LONGS_EQUAL(2u, count); // slots 0 and 1 fired
    UNSIGNED_LONGS_EQUAL(2u, wheel.core.active_count);

    // Advance to 21: fires slot 2 at 18, cascades L1[1] at 20, fires slot 3 at 21
    CHECK_EQUAL(VTIMER_OK, vtimer_wheel_advance(&wheel, (vticks){ .raw = 21ULL }, expired, 8u, &count));
    UNSIGNED_LONGS_EQUAL(2u, count);
    UNSIGNED_LONGS_EQUAL(2u, expired[0]);
    UNSIGNED_LONGS_EQUAL(3u, expired[1]);
    UNSIGNED_LONGS_EQUAL(0u, wheel.core.active_count);

    // Horizon boundary carry wrap: start at 55, schedule delta 57 -> expiry 112 (TestWheel horizon=64)
    TestWheel w2;
    vtimer_wheel_init(&w2, (vticks){ .raw = 55ULL });
    CHECK_EQUAL(VTIMER_OK, vtimer_wheel_schedule(&w2, 4u, (vdeadline){ .expiry = { .raw = 112ULL } }));
    CHECK_EQUAL(VTIMER_OK, vtimer_wheel_advance(&w2, (vticks){ .raw = 111ULL }, expired, 8u, &count));
    UNSIGNED_LONGS_EQUAL(0u, count);
    CHECK_EQUAL(VTIMER_OK, vtimer_wheel_advance(&w2, (vticks){ .raw = 112ULL }, expired, 8u, &count));
    UNSIGNED_LONGS_EQUAL(1u, count);
    UNSIGNED_LONGS_EQUAL(4u, expired[0]);
}

TEST(VstdTimerGroup, SingleLevelCancelTailAndAdvanceArgGuards) {
    SingleLevelWheel sw;
    vtimer_wheel_init(&sw, (vticks){ .raw = 5ULL });

    // Schedule two timers into the SAME bucket (tick 10 -> bucket 2: head is 1 -> 0)
    CHECK_EQUAL(VTIMER_OK, vtimer_wheel_schedule(&sw, 0u, (vdeadline){ .expiry = { .raw = 10ULL } }));
    CHECK_EQUAL(VTIMER_OK, vtimer_wheel_schedule(&sw, 1u, (vdeadline){ .expiry = { .raw = 10ULL } }));

    // Cancel tail entry (slot 0) to traverse non-head link in bucket list
    CHECK_EQUAL(VTIMER_OK, vtimer_wheel_cancel(&sw, 0u));
    UNSIGNED_LONGS_EQUAL(1u, sw.core.active_count);

    // Invalid arg: out_cap > 0 with NULL out_ids
    CHECK_EQUAL(VTIMER_ERR_INVALID_ARG,
                vtimer_wheel_advance(&sw, (vticks){ .raw = 6ULL }, NULL, 4u, NULL));

    // Valid: out_cap == 0 with NULL out_ids and NULL out_count when nothing expires
    CHECK_EQUAL(VTIMER_OK,
                vtimer_wheel_advance(&sw, (vticks){ .raw = 9ULL }, NULL, 0u, NULL));

    uint32_t expired[4];
    CHECK_EQUAL(VTIMER_OK,
                vtimer_wheel_advance(&sw, (vticks){ .raw = 10ULL }, expired, 4u, NULL));
    UNSIGNED_LONGS_EQUAL(1u, expired[0]);
    UNSIGNED_LONGS_EQUAL(0u, sw.core.active_count);

    // Multi-step partial drain (5 timers at tick 3, out_cap = 2 => partial in-loop, partial pre-loop, ok)
    TestWheel pw;
    vtimer_wheel_init(&pw, (vticks){ .raw = 0ULL });
    for (uint32_t i = 0u; i < 5u; ++i) {
        CHECK_EQUAL(VTIMER_OK, vtimer_wheel_schedule(&pw, i, (vdeadline){ .expiry = { .raw = 3ULL } }));
    }
    uint32_t out2[2];
    uint32_t cnt = 0u;
    CHECK_EQUAL(VTIMER_OK_PARTIAL, vtimer_wheel_advance(&pw, (vticks){ .raw = 4ULL }, out2, 2u, &cnt));
    UNSIGNED_LONGS_EQUAL(2u, cnt);
    UNSIGNED_LONGS_EQUAL(3ULL, pw.core.now.raw);

    CHECK_EQUAL(VTIMER_OK_PARTIAL, vtimer_wheel_advance(&pw, (vticks){ .raw = 4ULL }, out2, 2u, &cnt));
    UNSIGNED_LONGS_EQUAL(2u, cnt);
    UNSIGNED_LONGS_EQUAL(3ULL, pw.core.now.raw);

    CHECK_EQUAL(VTIMER_OK, vtimer_wheel_advance(&pw, (vticks){ .raw = 4ULL }, out2, 2u, &cnt));
    UNSIGNED_LONGS_EQUAL(1u, cnt);
    UNSIGNED_LONGS_EQUAL(4ULL, pw.core.now.raw);
    UNSIGNED_LONGS_EQUAL(0u, pw.core.active_count);
}
