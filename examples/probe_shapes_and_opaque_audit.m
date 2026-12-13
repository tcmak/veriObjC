// examples/probe_shapes_and_opaque_audit.m — Task 7f.6 Showcase:
// Demonstrates:
//   1. Ordinary `@cold` helper factory allocation (`LG-011`) on a capability-bound boot arena
//      with safe collaborator ivar wiring (`LG-012`) and zero compound-literal macro workarounds.
//   2. `clang::CFG` guard-clause dominance on `vresult` (`LG-005`): `if (!vresult_is_ok(r)) continue;`
//      and compound `||` early-return guards inside a `veriObjC(steady_begin)`..`veriObjC(steady_end)` region.
//   3. Non-escaping mutually recursive steady helpers and pre-move array-slot tables.
//   4. Zero unanalyzed constructs (`Opaque: 0 (fully-analyzed)`) across every steady callable under `--opaque-report`.

#include "veriobjc_runtime.h"
#include <rt/dispatch.h>
#include <vstd/result.h>
#include <sys0/mem.h>

vresult_def(FrameStepRes, int32_t, uint32_t);

enum {
    FRAME_ERR_BAD_TAG  = 1u,
    FRAME_ERR_NEGATIVE = 2u
};

struct veriObjC(flat) RawQuoteSample {
    uint32_t valid_tag;
    int32_t  delta_ticks;
};

__attribute__((objc_root_class))
veriObjC(sealed)
@interface QuoteFilterStage {
@public
    int32_t floor_ticks;
}
- (FrameStepRes)decodeSample:(struct RawQuoteSample)s veriObjC(pure, nolatency);
@end

@implementation QuoteFilterStage
- (FrameStepRes)decodeSample:(struct RawQuoteSample)s veriObjC(pure, nolatency) {
    if (s.valid_tag == 0u) {
        return vresult_err(FrameStepRes, FRAME_ERR_BAD_TAG);
    }
    return vresult_ok(FrameStepRes, s.delta_ticks + self->floor_ticks);
}
@end

veriObjC(sealed, final)
@interface ClampedQuoteStage : QuoteFilterStage {
@private
    int32_t scale_shift;
}
- (bool)initWithFloor:(int32_t)fl shift:(int32_t)sh veriObjC(cold);
- (FrameStepRes)decodeSample:(struct RawQuoteSample)s veriObjC(pure, nolatency);
@end

@implementation ClampedQuoteStage

- (bool)initWithFloor:(int32_t)fl shift:(int32_t)sh veriObjC(cold) {
    self->floor_ticks = fl;
    self->scale_shift = sh;
    return true;
}

veriObjC(steady_begin);

- (FrameStepRes)decodeSample:(struct RawQuoteSample)s veriObjC(pure, nolatency) {
    if (s.valid_tag != 0xA5u) {
        return vresult_err(FrameStepRes, FRAME_ERR_BAD_TAG);
    }
    int32_t scaled = (s.delta_ticks << self->scale_shift) + self->floor_ticks;
    if (scaled < 0) {
        return vresult_err(FrameStepRes, FRAME_ERR_NEGATIVE);
    }
    return vresult_ok(FrameStepRes, scaled);
}

veriObjC(steady_end);

@end

__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface QuoteBatchEvaluator {
@private
    QuoteFilterStage *stage;
    int32_t           committed_total;
}
- (bool)initWithStage:(QuoteFilterStage *)st veriObjC(cold);
- (FrameStepRes)ingestBatch:(const struct RawQuoteSample *)samples
                      count:(uint32_t)count
                     header:(FrameStepRes)hdr veriObjC(nolatency);
- (int32_t)committedTotal veriObjC(pure, nolatency);
@end

@implementation QuoteBatchEvaluator

- (bool)initWithStage:(QuoteFilterStage *)st veriObjC(cold) {
    if (!st) return false;
    self->stage           = st;
    self->committed_total = 0;
    return true;
}

veriObjC(steady_begin);

static int32_t fold_odd_deltas(const int32_t *vals, uint32_t idx, uint32_t n);

static int32_t fold_even_deltas(const int32_t *vals, uint32_t idx, uint32_t n) {
    if (!vals || idx >= n) return 0;
    return vals[idx] + fold_odd_deltas(vals, idx + 1u, n);
}

static int32_t fold_odd_deltas(const int32_t *vals, uint32_t idx, uint32_t n) {
    if (!vals || idx >= n) return 0;
    return vals[idx] + fold_even_deltas(vals, idx + 1u, n);
}

- (FrameStepRes)ingestBatch:(const struct RawQuoteSample *)samples
                      count:(uint32_t)count
                     header:(FrameStepRes)hdr veriObjC(nolatency) {
    if (!self->stage || !samples || !vresult_is_ok(hdr)) {
        return vresult_err(FrameStepRes, FRAME_ERR_BAD_TAG);
    }
    int32_t running = vresult_unwrap_checked(hdr);
    int32_t accepted[4] = { 0, 0, 0, 0 };
    uint32_t acc_n = 0u;

    for (uint32_t i = 0u; i < count; ++i) {
        FrameStepRes dec = [self->stage decodeSample:samples[i]];
        if (!vresult_is_ok(dec)) {
            continue;
        }
        int32_t v = vresult_unwrap_checked(dec);
        if (acc_n < 4u) {
            accepted[acc_n++] = v;
        }
    }

    running += fold_even_deltas(accepted, 0u, acc_n);
    self->committed_total += running;
    return vresult_ok(FrameStepRes, running);
}

- (int32_t)committedTotal veriObjC(pure, nolatency) {
    return self->committed_total;
}

veriObjC(steady_end);

@end

// Ordinary `@cold` C factory function (LG-011 closed: no compound-literal caller macro needed!).
veriObjC(cold)
static QuoteBatchEvaluator *create_quote_evaluator_cold(struct veriobjc_stack *boot_arena) {
    if (!boot_arena) return (QuoteBatchEvaluator *)0;
    ClampedQuoteStage *stage = veriobjc_alloc_sealed(ClampedQuoteStage, boot_arena);
    QuoteBatchEvaluator *ev  = veriobjc_alloc_sealed(QuoteBatchEvaluator, boot_arena);
    if (!stage || !ev || ![stage initWithFloor:2 shift:1] || ![ev initWithStage:stage]) {
        return (QuoteBatchEvaluator *)0;
    }
    return ev;
}

veriObjC(cold, effect_io)
int main(void) {
    static uint8_t arena_mem[512] __attribute__((aligned(64)));
    varena_cap cap = sys0_boot_reserve_arena(arena_mem, sizeof(arena_mem), 0u);
    struct veriobjc_stack boot_arena;
    if (!sys0_arena_cap_bind_stack(cap, &boot_arena)) {
        return 1;
    }

    QuoteBatchEvaluator *ev = create_quote_evaluator_cold(&boot_arena);
    if (!ev) {
        return 2;
    }

    const struct RawQuoteSample batch[4] = {
        { .valid_tag = 0xA5u, .delta_ticks = 5 },  // (5 << 1) + 2 = 12
        { .valid_tag = 0x00u, .delta_ticks = 99 }, // skipped via `continue` guard
        { .valid_tag = 0xA5u, .delta_ticks = -9 }, // negative -> skipped via `continue` guard
        { .valid_tag = 0xA5u, .delta_ticks = 10 }  // (10 << 1) + 2 = 22
    };

    FrameStepRes hdr = vresult_ok(FrameStepRes, 6);
    FrameStepRes res = [ev ingestBatch:batch count:4u header:hdr];
    if (!vresult_is_ok(res)) {
        return 3;
    }
    int32_t step_val = vresult_unwrap_checked(res);
    // 6 + 12 + 22 = 40
    if (step_val != 40 || [ev committedTotal] != 40) {
        return 4;
    }
    return 0;
}
