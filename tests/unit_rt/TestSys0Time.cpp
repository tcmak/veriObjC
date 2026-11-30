#include "CppUTest/TestHarness.h"

extern "C" {
#include "veriobjc_runtime.h"
#include <sys0/time.h>
}

// ---------------------------------------------------------------------------
// Virtual tick source for deterministic testing (Rule 10: no wall-clock reads)
// ---------------------------------------------------------------------------

struct virtual_tick_state {
    uint64_t current_tick;
};

static vticks virtual_tick_reader(void *ctx) {
    struct virtual_tick_state *state = (struct virtual_tick_state *)ctx;
    return (vticks){ .raw = state->current_tick };
}

// Sequenced tick source: returns values from an array in order.
struct sequenced_tick_state {
    const uint64_t *values;
    uint32_t        count;
    uint32_t        index;
};

static vticks sequenced_tick_reader(void *ctx) {
    struct sequenced_tick_state *state = (struct sequenced_tick_state *)ctx;
    if (state->index < state->count) {
        return (vticks){ .raw = state->values[state->index++] };
    }
    return (vticks){ .raw = 0ULL };
}

// ---------------------------------------------------------------------------
// TEST GROUP: Sys0TimeGroup — Task 7a.1 Boot Calibration & Typed Clock Domains
// ---------------------------------------------------------------------------

TEST_GROUP(Sys0TimeGroup) {};

// --- Strong Type Safety Tests ---
// vticks and vns are distinct types with same-domain-only arithmetic.
// Cross-domain mixing is caught at compile time by type incompatibility.

TEST(Sys0TimeGroup, VticksSameDomainArithmetic) {
    vticks a = { .raw = 100ULL };
    vticks b = { .raw = 50ULL };

    vticks sum = vticks_add(a, b);
    UNSIGNED_LONGS_EQUAL(150ULL, sum.raw);

    vticks diff = vticks_sub(a, b);
    UNSIGNED_LONGS_EQUAL(50ULL, diff.raw);

    CHECK_TRUE(vticks_lt(b, a));
    CHECK_FALSE(vticks_lt(a, b));
    CHECK_TRUE(vticks_eq(a, a));
    CHECK_FALSE(vticks_eq(a, b));
    CHECK_TRUE(vticks_le(b, a));
    CHECK_TRUE(vticks_le(a, a));
}

TEST(Sys0TimeGroup, VnsSameDomainArithmetic) {
    vns a = { .raw = 1000ULL };
    vns b = { .raw = 300ULL };

    vns sum = vns_add(a, b);
    UNSIGNED_LONGS_EQUAL(1300ULL, sum.raw);

    vns diff = vns_sub(a, b);
    UNSIGNED_LONGS_EQUAL(700ULL, diff.raw);

    CHECK_TRUE(vns_lt(b, a));
    CHECK_FALSE(vns_lt(a, b));
    CHECK_TRUE(vns_eq(a, a));
    CHECK_FALSE(vns_eq(a, b));
    CHECK_TRUE(vns_le(b, a));
    CHECK_TRUE(vns_le(a, a));
}

// --- Virtual Clock Tests ---

TEST(Sys0TimeGroup, VirtualClockRead) {
    struct virtual_tick_state state = { .current_tick = 42ULL };
    struct sys0_virtual_clock vc = {
        .read_fn = virtual_tick_reader,
        .ctx     = &state
    };

    vticks t = sys0_virtual_clock_read(&vc);
    UNSIGNED_LONGS_EQUAL(42ULL, t.raw);

    // Advance virtual time
    state.current_tick = 999ULL;
    t = sys0_virtual_clock_read(&vc);
    UNSIGNED_LONGS_EQUAL(999ULL, t.raw);
}

TEST(Sys0TimeGroup, VirtualClockNullSafety) {
    vticks t = sys0_virtual_clock_read(nullptr);
    UNSIGNED_LONGS_EQUAL(0ULL, t.raw);

    struct sys0_virtual_clock vc_no_fn = { .read_fn = nullptr, .ctx = nullptr };
    t = sys0_virtual_clock_read(&vc_no_fn);
    UNSIGNED_LONGS_EQUAL(0ULL, t.raw);
}

// --- Calibration Tests ---

TEST(Sys0TimeGroup, CalibrationInitFromKnownFrequency) {
    // 3 GHz TSC: 1 tick = 1/3 ns
    struct sys0_clock_cal cal;
    vticks epoch = { .raw = 1000ULL };
    bool ok = sys0_clock_cal_init(&cal, 3000000000ULL, epoch);

    CHECK_TRUE(ok);
    CHECK_TRUE(sys0_clock_cal_is_valid(&cal));
    UNSIGNED_LONGS_EQUAL(3000000000ULL, cal.frequency_hz);
    UNSIGNED_LONGS_EQUAL(1000ULL, cal.epoch.raw);

    // The reduced fraction for 1e9/3e9 = 1/3
    UNSIGNED_LONGS_EQUAL(1ULL, cal.numer);
    UNSIGNED_LONGS_EQUAL(3ULL, cal.denom);
}

TEST(Sys0TimeGroup, CalibrationInit1GHz) {
    // 1 GHz: 1 tick = 1 ns  → numer=1, denom=1
    struct sys0_clock_cal cal;
    bool ok = sys0_clock_cal_init(&cal, 1000000000ULL, (vticks){ .raw = 0ULL });
    CHECK_TRUE(ok);
    UNSIGNED_LONGS_EQUAL(1ULL, cal.numer);
    UNSIGNED_LONGS_EQUAL(1ULL, cal.denom);
}

TEST(Sys0TimeGroup, CalibrationInit2_4GHz) {
    // 2.4 GHz: 1e9/2.4e9 = 5/12
    struct sys0_clock_cal cal;
    bool ok = sys0_clock_cal_init(&cal, 2400000000ULL, (vticks){ .raw = 0ULL });
    CHECK_TRUE(ok);
    // gcd(1000000000, 2400000000) = 200000000
    // numer = 1000000000/200000000 = 5
    // denom = 2400000000/200000000 = 12
    UNSIGNED_LONGS_EQUAL(5ULL, cal.numer);
    UNSIGNED_LONGS_EQUAL(12ULL, cal.denom);
}

TEST(Sys0TimeGroup, CalibrationInitOddFrequency) {
    // Test an odd frequency where gcd(1e9, freq) = 1
    // 2999999999 Hz (prime-ish): gcd is 1, so numer=1e9, denom=2999999999
    struct sys0_clock_cal cal;
    bool ok = sys0_clock_cal_init(&cal, 2999999999ULL, (vticks){ .raw = 0ULL });
    CHECK_TRUE(ok);
    // After binary GCD, 'a' stays odd throughout; both a=1e9 and b=2999999999
    // are odd after stripping shared powers of two (there are none, since
    // 2999999999 is odd). Then a=1e9 is even → stripped → ...
    // The important thing is it produces valid numer/denom.
    CHECK_TRUE(cal.numer > 0ULL);
    CHECK_TRUE(cal.denom > 0ULL);
    // Verify the fraction is correct: numer/denom = 1e9/freq
    // numer * freq == denom * 1e9
    UNSIGNED_LONGS_EQUAL(cal.numer * 2999999999ULL, cal.denom * 1000000000ULL);
}

TEST(Sys0TimeGroup, CalibrationInitEvenAfterStrippingSharedPowersOfTwo) {
    // Frequency where after stripping shared powers of two, 'a' (from 1e9)
    // is still even. 1e9 = 2^9 * 1953125. If freq shares exactly 2^9
    // but no more, then after shared-shift, a = 1953125 (odd).
    // Use freq = 512 * 3 = 1536 (shares 2^9 with 1e9 = 2^9 * 1953125).
    struct sys0_clock_cal cal;
    bool ok = sys0_clock_cal_init(&cal, 1536ULL, (vticks){ .raw = 0ULL });
    CHECK_TRUE(ok);
    // gcd(1e9, 1536) = gcd(2^9*1953125, 2^9*3) = 512 * gcd(1953125, 3) = 512*1 = 512
    // numer = 1e9/512 = 1953125, denom = 1536/512 = 3
    UNSIGNED_LONGS_EQUAL(1953125ULL, cal.numer);
    UNSIGNED_LONGS_EQUAL(3ULL, cal.denom);
}

TEST(Sys0TimeGroup, CalibrationDegenerateZeroFrequency) {
    struct sys0_clock_cal cal;
    bool ok = sys0_clock_cal_init(&cal, 0ULL, (vticks){ .raw = 0ULL });
    CHECK_FALSE(ok);
    CHECK_FALSE(sys0_clock_cal_is_valid(&cal));
    UNSIGNED_LONGS_EQUAL(0ULL, cal.frequency_hz);
    // denom must never be 0
    CHECK_TRUE(cal.denom >= 1ULL);
}

TEST(Sys0TimeGroup, CalibrationNullPointer) {
    bool ok = sys0_clock_cal_init(nullptr, 3000000000ULL, (vticks){ .raw = 0ULL });
    CHECK_FALSE(ok);
}

TEST(Sys0TimeGroup, CalibrationIsValidNull) {
    // Cover the null branch of sys0_clock_cal_is_valid
    CHECK_FALSE(sys0_clock_cal_is_valid(nullptr));
}

// --- Conversion Tests ---

TEST(Sys0TimeGroup, TicksToNanoseconds3GHz) {
    struct sys0_clock_cal cal;
    sys0_clock_cal_init(&cal, 3000000000ULL, (vticks){ .raw = 0ULL });

    // 3 ticks at 3 GHz = 1 ns
    vns ns = sys0_ticks_to_ns(&cal, (vticks){ .raw = 3ULL });
    UNSIGNED_LONGS_EQUAL(1ULL, ns.raw);

    // 300 ticks at 3 GHz = 100 ns
    ns = sys0_ticks_to_ns(&cal, (vticks){ .raw = 300ULL });
    UNSIGNED_LONGS_EQUAL(100ULL, ns.raw);

    // 0 ticks = 0 ns
    ns = sys0_ticks_to_ns(&cal, (vticks){ .raw = 0ULL });
    UNSIGNED_LONGS_EQUAL(0ULL, ns.raw);
}

TEST(Sys0TimeGroup, TicksToNanoseconds1GHz) {
    struct sys0_clock_cal cal;
    sys0_clock_cal_init(&cal, 1000000000ULL, (vticks){ .raw = 0ULL });

    // 1 tick at 1 GHz = 1 ns
    vns ns = sys0_ticks_to_ns(&cal, (vticks){ .raw = 1ULL });
    UNSIGNED_LONGS_EQUAL(1ULL, ns.raw);

    // 1000 ticks = 1000 ns
    ns = sys0_ticks_to_ns(&cal, (vticks){ .raw = 1000ULL });
    UNSIGNED_LONGS_EQUAL(1000ULL, ns.raw);
}

TEST(Sys0TimeGroup, TicksToNanosecondsRoundHalfUp) {
    struct sys0_clock_cal cal;
    // 3 GHz: ratio is 1/3
    // 2 ticks = 0.666 ns → truncated = 0, rounded = 1
    sys0_clock_cal_init(&cal, 3000000000ULL, (vticks){ .raw = 0ULL });

    vns truncated = sys0_ticks_to_ns(&cal, (vticks){ .raw = 2ULL });
    vns rounded   = sys0_ticks_to_ns_round(&cal, (vticks){ .raw = 2ULL });
    UNSIGNED_LONGS_EQUAL(0ULL, truncated.raw);  // 2*1/3 = 0
    UNSIGNED_LONGS_EQUAL(1ULL, rounded.raw);    // frac=2, denom=3: 2 >= 3-2=1 → round up

    // 5 ticks = 1.666 ns → truncated = 1, rounded = 2
    truncated = sys0_ticks_to_ns(&cal, (vticks){ .raw = 5ULL });
    rounded   = sys0_ticks_to_ns_round(&cal, (vticks){ .raw = 5ULL });
    UNSIGNED_LONGS_EQUAL(1ULL, truncated.raw);  // 5*1/3 = 1
    UNSIGNED_LONGS_EQUAL(2ULL, rounded.raw);    // frac=2, denom=3: 2 >= 1 → round up

    // 3 ticks = 1.0 ns → truncated = rounded = 1 (no rounding needed)
    truncated = sys0_ticks_to_ns(&cal, (vticks){ .raw = 3ULL });
    rounded   = sys0_ticks_to_ns_round(&cal, (vticks){ .raw = 3ULL });
    UNSIGNED_LONGS_EQUAL(1ULL, truncated.raw);
    UNSIGNED_LONGS_EQUAL(1ULL, rounded.raw);    // frac=0, denom=3: 0 >= 3 → no round

    // 1 tick = 0.333 ns → must round DOWN to 0 (< 0.5)
    truncated = sys0_ticks_to_ns(&cal, (vticks){ .raw = 1ULL });
    rounded   = sys0_ticks_to_ns_round(&cal, (vticks){ .raw = 1ULL });
    UNSIGNED_LONGS_EQUAL(0ULL, truncated.raw);
    UNSIGNED_LONGS_EQUAL(0ULL, rounded.raw);    // frac=1, denom=3: 1 >= 2 → no round

    // 4 ticks = 1.333 ns → must round DOWN to 1 (< 0.5 fractional)
    truncated = sys0_ticks_to_ns(&cal, (vticks){ .raw = 4ULL });
    rounded   = sys0_ticks_to_ns_round(&cal, (vticks){ .raw = 4ULL });
    UNSIGNED_LONGS_EQUAL(1ULL, truncated.raw);
    UNSIGNED_LONGS_EQUAL(1ULL, rounded.raw);    // frac=1, denom=3: 1 >= 2 → no round
}

TEST(Sys0TimeGroup, TicksToNsRoundNullCalibration) {
    // Cover null branch of sys0_ticks_to_ns_round
    vns ns = sys0_ticks_to_ns_round(nullptr, (vticks){ .raw = 100ULL });
    UNSIGNED_LONGS_EQUAL(0ULL, ns.raw);
}

TEST(Sys0TimeGroup, TicksToNsRoundDegenerateCalibration) {
    struct sys0_clock_cal cal;
    sys0_clock_cal_init(&cal, 0ULL, (vticks){ .raw = 0ULL });
    vns ns = sys0_ticks_to_ns_round(&cal, (vticks){ .raw = 100ULL });
    UNSIGNED_LONGS_EQUAL(0ULL, ns.raw);
}

TEST(Sys0TimeGroup, NanosecondsToTicks) {
    struct sys0_clock_cal cal;
    sys0_clock_cal_init(&cal, 3000000000ULL, (vticks){ .raw = 0ULL });

    // 1 ns at 3 GHz = 3 ticks
    vticks t = sys0_ns_to_ticks(&cal, (vns){ .raw = 1ULL });
    UNSIGNED_LONGS_EQUAL(3ULL, t.raw);

    // 100 ns = 300 ticks
    t = sys0_ns_to_ticks(&cal, (vns){ .raw = 100ULL });
    UNSIGNED_LONGS_EQUAL(300ULL, t.raw);

    // Round-trip: 100 ns → ticks → ns = 100
    vns roundtrip = sys0_ticks_to_ns(&cal, t);
    UNSIGNED_LONGS_EQUAL(100ULL, roundtrip.raw);
}

TEST(Sys0TimeGroup, NanosecondsToTicksRoundTrip1GHz) {
    struct sys0_clock_cal cal;
    sys0_clock_cal_init(&cal, 1000000000ULL, (vticks){ .raw = 0ULL });

    // 1:1 ratio: perfect round-trip
    for (uint64_t ns_val = 0ULL; ns_val < 100ULL; ++ns_val) {
        vticks t = sys0_ns_to_ticks(&cal, (vns){ .raw = ns_val });
        UNSIGNED_LONGS_EQUAL(ns_val, t.raw);
        vns rt = sys0_ticks_to_ns(&cal, t);
        UNSIGNED_LONGS_EQUAL(ns_val, rt.raw);
    }
}

TEST(Sys0TimeGroup, ConversionDegenerateCalibration) {
    struct sys0_clock_cal cal;
    sys0_clock_cal_init(&cal, 0ULL, (vticks){ .raw = 0ULL });

    // All conversions return 0 on degenerate calibration
    vns ns = sys0_ticks_to_ns(&cal, (vticks){ .raw = 999ULL });
    UNSIGNED_LONGS_EQUAL(0ULL, ns.raw);

    ns = sys0_ticks_to_ns_round(&cal, (vticks){ .raw = 999ULL });
    UNSIGNED_LONGS_EQUAL(0ULL, ns.raw);

    vticks t = sys0_ns_to_ticks(&cal, (vns){ .raw = 999ULL });
    UNSIGNED_LONGS_EQUAL(0ULL, t.raw);
}

TEST(Sys0TimeGroup, ConversionNullCalibration) {
    vns ns = sys0_ticks_to_ns(nullptr, (vticks){ .raw = 100ULL });
    UNSIGNED_LONGS_EQUAL(0ULL, ns.raw);

    vticks t = sys0_ns_to_ticks(nullptr, (vns){ .raw = 100ULL });
    UNSIGNED_LONGS_EQUAL(0ULL, t.raw);
}

TEST(Sys0TimeGroup, ConversionZeroedStructDenomZero) {
    // A zeroed struct (not from sys0_clock_cal_init) has denom=0, numer=0.
    // This covers the cal->denom == 0 / cal->numer == 0 guard branches
    // that sys0_clock_cal_init(cal, 0, ...) can never produce (it sets denom=1).
    struct sys0_clock_cal zeroed;
    __builtin_memset(&zeroed, 0, sizeof(zeroed));
    // Set frequency_hz nonzero so the frequency_hz==0 guard doesn't fire first
    zeroed.frequency_hz = 1ULL;

    // sys0_ticks_to_ns: cal->denom == 0 → return 0
    vns ns = sys0_ticks_to_ns(&zeroed, (vticks){ .raw = 42ULL });
    UNSIGNED_LONGS_EQUAL(0ULL, ns.raw);

    // sys0_ticks_to_ns_round: cal->denom == 0 → return 0
    ns = sys0_ticks_to_ns_round(&zeroed, (vticks){ .raw = 42ULL });
    UNSIGNED_LONGS_EQUAL(0ULL, ns.raw);

    // sys0_ns_to_ticks: cal->numer == 0 → return 0
    vticks t = sys0_ns_to_ticks(&zeroed, (vns){ .raw = 42ULL });
    UNSIGNED_LONGS_EQUAL(0ULL, t.raw);

    // sys0_ns_to_ticks: cal->numer != 0 && cal->frequency_hz == 0 → return 0
    zeroed.numer = 1ULL;
    zeroed.denom = 1ULL;
    zeroed.frequency_hz = 0ULL;
    t = sys0_ns_to_ticks(&zeroed, (vns){ .raw = 42ULL });
    UNSIGNED_LONGS_EQUAL(0ULL, t.raw);
}

// --- Overflow Safety Tests ---

TEST(Sys0TimeGroup, OverflowSafeLargeTickDelta) {
    // Real-world scenario: 2,999,999,999 Hz TSC (gcd=1 with 1e9)
    // With the old naive (delta * numer) / denom, 55 billion ticks would overflow.
    // With muldiv64, it handles arbitrary deltas.
    struct sys0_clock_cal cal;
    sys0_clock_cal_init(&cal, 2999999999ULL, (vticks){ .raw = 0ULL });

    // Large delta: 60 billion ticks (~20 seconds at 3 GHz)
    vticks big = { .raw = 60000000000ULL };
    vns ns = sys0_ticks_to_ns(&cal, big);
    // Expected: 60e9 * (1e9/gcd) / (2999999999/gcd)
    // Since gcd(1e9, 2999999999) = 1: 60e9 * 1e9 / 2999999999
    //   = 60000000000 * 1000000000 / 2999999999
    //   = 20000000006 (truncated)
    // Via muldiv64: q = 60e9 / 2999999999 = 20, r = 20
    //   base = 20 * 1e9 + (20 * 1e9) / 2999999999
    //        = 20000000000 + 20000000000 / 2999999999
    //        = 20000000000 + 6 = 20000000006
    UNSIGNED_LONGS_EQUAL(20000000006ULL, ns.raw);
}

TEST(Sys0TimeGroup, OverflowSafeLargeNsToTicks) {
    // Reverse direction: large ns → ticks, also overflow-safe
    struct sys0_clock_cal cal;
    sys0_clock_cal_init(&cal, 2999999999ULL, (vticks){ .raw = 0ULL });

    // 20 billion nanoseconds = ~20 seconds
    vns big_ns = { .raw = 20000000000ULL };
    vticks t = sys0_ns_to_ticks(&cal, big_ns);
    // Expected: 20e9 * 2999999999 / 1e9
    // Via muldiv64: q = 20e9 / 1e9 = 20, r = 0
    //   base = 20 * 2999999999 = 59999999980
    UNSIGNED_LONGS_EQUAL(59999999980ULL, t.raw);
}

TEST(Sys0TimeGroup, OverflowSafeRoundHalfUpLargeDelta) {
    // Round-half-up must also be overflow-safe
    struct sys0_clock_cal cal;
    sys0_clock_cal_init(&cal, 2999999999ULL, (vticks){ .raw = 0ULL });

    vticks big = { .raw = 60000000000ULL };
    vns ns_round = sys0_ticks_to_ns_round(&cal, big);
    // 60e9 ticks / 2999999999 Hz = 20000000006.666... ns
    // Fractional part 0.666... >= 0.5, so round-half-up = 20000000007
    UNSIGNED_LONGS_EQUAL(20000000007ULL, ns_round.raw);
}

TEST(Sys0TimeGroup, MulDiv64DenomZero) {
    // Cover denom==0 branch
    UNSIGNED_LONGS_EQUAL(0ULL, sys0_muldiv64(42ULL, 1ULL, 0ULL));
}

// --- Elapsed Since Epoch ---

TEST(Sys0TimeGroup, ElapsedNsSinceEpoch) {
    struct sys0_clock_cal cal;
    vticks epoch = { .raw = 1000ULL };
    sys0_clock_cal_init(&cal, 1000000000ULL, epoch);

    // At epoch: elapsed = 0
    vns e = sys0_elapsed_ns(&cal, epoch);
    UNSIGNED_LONGS_EQUAL(0ULL, e.raw);

    // 500 ticks after epoch at 1 GHz = 500 ns
    vticks now = { .raw = 1500ULL };
    e = sys0_elapsed_ns(&cal, now);
    UNSIGNED_LONGS_EQUAL(500ULL, e.raw);
}

TEST(Sys0TimeGroup, ElapsedNsDegenerateCalibration) {
    struct sys0_clock_cal cal;
    sys0_clock_cal_init(&cal, 0ULL, (vticks){ .raw = 0ULL });
    vns e = sys0_elapsed_ns(&cal, (vticks){ .raw = 999ULL });
    UNSIGNED_LONGS_EQUAL(0ULL, e.raw);
}

TEST(Sys0TimeGroup, ElapsedNsNullCalibration) {
    // Cover null branch of sys0_elapsed_ns
    vns e = sys0_elapsed_ns(nullptr, (vticks){ .raw = 999ULL });
    UNSIGNED_LONGS_EQUAL(0ULL, e.raw);
}

// --- Virtual Clock Calibration (new 2-arg API) ---

TEST(Sys0TimeGroup, CalibrationFromVirtualClock3GHz) {
    // Simulate a 3 GHz clock: virtual clock returns 0 then 3000 ticks
    // across a 1000 ns (1 µs) calibration window.
    uint64_t seq[] = { 0ULL, 3000ULL };
    struct sequenced_tick_state state = { .values = seq, .count = 2, .index = 0 };
    struct sys0_virtual_clock vc = {
        .read_fn = sequenced_tick_reader,
        .ctx     = &state
    };

    struct sys0_clock_cal cal;
    bool ok = sys0_clock_cal_init_from_virtual(&cal, &vc, 1000ULL);
    CHECK_TRUE(ok);
    CHECK_TRUE(sys0_clock_cal_is_valid(&cal));
    UNSIGNED_LONGS_EQUAL(3000000000ULL, cal.frequency_hz);
    // epoch should be sample_start = 0
    UNSIGNED_LONGS_EQUAL(0ULL, cal.epoch.raw);

    // Verify conversions work: 3 ticks = 1 ns
    vns ns = sys0_ticks_to_ns(&cal, (vticks){ .raw = 3ULL });
    UNSIGNED_LONGS_EQUAL(1ULL, ns.raw);
}

TEST(Sys0TimeGroup, CalibrationFromVirtualClockZeroDelta) {
    // Both samples return the same tick value → zero delta
    uint64_t seq[] = { 100ULL, 100ULL };
    struct sequenced_tick_state state = { .values = seq, .count = 2, .index = 0 };
    struct sys0_virtual_clock vc = {
        .read_fn = sequenced_tick_reader,
        .ctx     = &state
    };

    struct sys0_clock_cal cal;
    bool ok = sys0_clock_cal_init_from_virtual(&cal, &vc, 1000ULL);
    CHECK_FALSE(ok);
    CHECK_FALSE(sys0_clock_cal_is_valid(&cal));
}

TEST(Sys0TimeGroup, CalibrationFromVirtualClockNullVC) {
    struct sys0_clock_cal cal;
    bool ok = sys0_clock_cal_init_from_virtual(&cal, nullptr, 1000ULL);
    CHECK_FALSE(ok);
}

TEST(Sys0TimeGroup, CalibrationFromVirtualClockNullCal) {
    struct virtual_tick_state state = { .current_tick = 0ULL };
    struct sys0_virtual_clock vc = {
        .read_fn = virtual_tick_reader,
        .ctx     = &state
    };
    bool ok = sys0_clock_cal_init_from_virtual(nullptr, &vc, 1000ULL);
    CHECK_FALSE(ok);
}

TEST(Sys0TimeGroup, CalibrationFromVirtualClockZeroInterval) {
    // known_interval_ns == 0 → degenerate
    uint64_t seq[] = { 0ULL, 3000ULL };
    struct sequenced_tick_state state = { .values = seq, .count = 2, .index = 0 };
    struct sys0_virtual_clock vc = {
        .read_fn = sequenced_tick_reader,
        .ctx     = &state
    };

    struct sys0_clock_cal cal;
    bool ok = sys0_clock_cal_init_from_virtual(&cal, &vc, 0ULL);
    CHECK_FALSE(ok);
}

TEST(Sys0TimeGroup, CalibrationFromVirtualClockNonDivisibleInterval) {
    // known_interval_ns = 700 (does not divide 1e9 evenly)
    // 1e9 / 700 = 1428571, 1e9 % 700 = 300
    // With 2100 ticks in 700 ns: freq = 2100 * 1428571 + (2100 * 300) / 700
    //                                 = 2999999100 + 900 = 3000000000
    uint64_t seq[] = { 0ULL, 2100ULL };
    struct sequenced_tick_state state = { .values = seq, .count = 2, .index = 0 };
    struct sys0_virtual_clock vc = {
        .read_fn = sequenced_tick_reader,
        .ctx     = &state
    };

    struct sys0_clock_cal cal;
    bool ok = sys0_clock_cal_init_from_virtual(&cal, &vc, 700ULL);
    CHECK_TRUE(ok);
    UNSIGNED_LONGS_EQUAL(3000000000ULL, cal.frequency_hz);
}

// --- Cross-domain type safety (compile-time) ---
// The following test verifies that vticks and vns are structurally distinct.
// If someone tried to pass a vticks where a vns is expected, the C compiler
// would reject it. We verify they are distinct sizeof-compatible but
// type-incompatible structures.

TEST(Sys0TimeGroup, TypeSafetyDistinctStructs) {
    // Both are 8 bytes (uint64_t wrapper)
    UNSIGNED_LONGS_EQUAL(sizeof(uint64_t), sizeof(vticks));
    UNSIGNED_LONGS_EQUAL(sizeof(uint64_t), sizeof(vns));

    // vticks_add accepts vticks, vns_add accepts vns — they are different types.
    // This test exists to document the design; the compile-time check is
    // that the functions have different parameter types.
    // Cross-domain mixing is verified in tests/plugin/negative/test_banned_clock_domain_mix.m
    vticks ta = { .raw = 1ULL };
    vticks tb = { .raw = 2ULL };
    vticks tc = vticks_add(ta, tb);
    UNSIGNED_LONGS_EQUAL(3ULL, tc.raw);

    vns na = { .raw = 1ULL };
    vns nb = { .raw = 2ULL };
    vns nc = vns_add(na, nb);
    UNSIGNED_LONGS_EQUAL(3ULL, nc.raw);
}
