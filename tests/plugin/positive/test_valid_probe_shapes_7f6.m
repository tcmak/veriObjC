// Positive test (Task 7f.6):
// Valid twins for every 7f.6 probe shape:
//   1. Non-escaping mutually recursive helpers called in both orders.
//   2. Array-element (`arr[i]`) pointer tables used prior to move, and sibling-scope arenas.
//   3. Canonical `veriobjc_alloc_sealed` + derived-to-base upcasts.
//   4. Guard-clause `vresult` CFG dominance (`continue`, `break`, `return`, `||`, `&&`, `== false`) (LG-005).
//   5. Ordinary `@cold` helper factories & static boot-arena initialization (LG-011) + safe same-arena ivar wiring (LG-012).
//   6. `--opaque-report` zero-opaque steady callables vs. honest `@bodyless-extern` / `@unqualified-indirect-call` reporting in `@cold`.
#include "veriobjc_runtime.h"
#include "rt/dispatch.h"
#include "vstd/result.h"
#include "sys0/mem.h"

vresult_def(ValidProbeRes, int32_t, uint32_t);

// 1. Valid twin for mutually recursive helpers: reads flat int32_t without escaping pointer.
static int32_t sum_odd_rec(const int32_t *buf, uint32_t idx, uint32_t len);

static int32_t sum_even_rec(const int32_t *buf, uint32_t idx, uint32_t len) {
    if (!buf || idx >= len) return 0;
    return buf[idx] + sum_odd_rec(buf, idx + 1u, len);
}

static int32_t sum_odd_rec(const int32_t *buf, uint32_t idx, uint32_t len) {
    if (!buf || idx >= len) return 0;
    return (buf[idx] * 2) + sum_even_rec(buf, idx + 1u, len);
}

int32_t valid_recursive_helpers_both_orders(struct veriobjc_stack *stack) {
    if (!stack) return 0;
    int32_t first_prime = sum_odd_rec((const int32_t *)0, 0u, 0u);
    VERIOBJC_SCOPED_STACK(stack);
    int32_t *lanes = (int32_t *)veriobjc_stack_alloc(stack, 4u * sizeof(int32_t));
    if (!lanes) return first_prime;
    lanes[0] = 3;
    lanes[1] = 5;
    lanes[2] = 7;
    lanes[3] = 11;
    return first_prime + sum_even_rec(lanes, 0u, 4u) + sum_odd_rec(lanes, 0u, 4u);
}

// 2. Valid twin for array-element aliasing: read through `arr[i]` BEFORE moving `p0`.
struct ValidLinearNode {
    int32_t weight;
};

int32_t valid_array_slot_before_move(struct veriobjc_stack *stack) {
    if (!stack) return 0;
    VERIOBJC_SCOPED_STACK(stack);
    struct ValidLinearNode *p0 =
        (struct ValidLinearNode *)veriobjc_stack_alloc(stack, sizeof(struct ValidLinearNode));
    struct ValidLinearNode *p1 =
        (struct ValidLinearNode *)veriobjc_stack_alloc(stack, sizeof(struct ValidLinearNode));
    if (!p0 || !p1) return 0;
    p0->weight = 10;
    p1->weight = 20;

    struct ValidLinearNode *table[2] = { p0, p1 };
    int32_t sum_before_move = table[0]->weight + table[1]->weight;
    struct ValidLinearNode *handed_off = veriobjc_move(p0);
    return sum_before_move + (handed_off ? handed_off->weight : 0);
}

// 3 + 5. Valid `@sealed` hierarchy + `@cold` factory helpers on caller/static boot arenas (LG-011 & LG-012).
__attribute__((objc_root_class))
veriObjC(sealed)
@interface ValidProbeStage {
@public
    int32_t base_bias;
}
- (int32_t)apply:(int32_t)x veriObjC(pure, nolatency);
@end

@implementation ValidProbeStage
- (int32_t)apply:(int32_t)x veriObjC(pure, nolatency) {
    return x + self->base_bias;
}
@end

veriObjC(sealed, final)
@interface ValidProbeGainStage : ValidProbeStage {
@private
    int32_t shift_bits;
}
- (bool)initWithBias:(int32_t)bias shift:(int32_t)sh veriObjC(cold);
- (int32_t)apply:(int32_t)x veriObjC(pure, nolatency);
@end

@implementation ValidProbeGainStage
- (bool)initWithBias:(int32_t)bias shift:(int32_t)sh veriObjC(cold) {
    self->base_bias  = bias;
    self->shift_bits = sh;
    return true;
}
- (int32_t)apply:(int32_t)x veriObjC(pure, nolatency) {
    return (x << self->shift_bits) + self->base_bias;
}
@end

__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface ValidProbeComposite {
@private
    ValidProbeStage *primary_stage;
}
- (bool)wireStage:(ValidProbeStage *)stage veriObjC(cold);
- (int32_t)runSteady:(int32_t)input veriObjC(pure, nolatency);
@end

@implementation ValidProbeComposite
- (bool)wireStage:(ValidProbeStage *)stage veriObjC(cold) {
    if (!stage) return false;
    self->primary_stage = stage;
    return true;
}
- (int32_t)runSteady:(int32_t)input veriObjC(pure, nolatency) {
    if (!self->primary_stage) return 0;
    return [self->primary_stage apply:input];
}
@end

struct ValidProbeBootRig {
    struct veriobjc_stack boot_arena;
    ValidProbeComposite  *composite;
};

// LG-011 valid twin A: ordinary `@cold` C factory returning `veriobjc_alloc_sealed` on un-marked caller arena!
veriObjC(cold)
ValidProbeGainStage *valid_create_gain_stage_cold(
    struct veriobjc_stack *boot_arena,
    int32_t bias,
    int32_t shift
) {
    if (!boot_arena) return (ValidProbeGainStage *)0;
    ValidProbeGainStage *st = veriobjc_alloc_sealed(ValidProbeGainStage, boot_arena);
    if (!st || ![st initWithBias:bias shift:shift]) {
        return (ValidProbeGainStage *)0;
    }
    return st;
}

// LG-011 valid twin B: ordinary `@cold` wiring helper storing `veriobjc_alloc_sealed` into `rig->composite`
// AND after an inner sibling `{ VERIOBJC_SCOPED_STACK(...); }` has already exited!
veriObjC(cold)
bool valid_wire_boot_rig_cold(struct ValidProbeBootRig *rig, void *backing, size_t cap) {
    if (!rig || !backing) return false;
    veriobjc_stack_init(&rig->boot_arena, backing, cap);

    // Inner scratch block on `&rig->boot_arena` exits cleanly before permanent boot allocations:
    {
        VERIOBJC_SCOPED_STACK(&rig->boot_arena);
        int32_t *tmp_check = (int32_t *)veriobjc_stack_alloc(&rig->boot_arena, sizeof(int32_t));
        if (!tmp_check) return false;
        *tmp_check = 1;
    }

    ValidProbeGainStage *gain = valid_create_gain_stage_cold(&rig->boot_arena, 5, 1);
    ValidProbeComposite *comp = veriobjc_alloc_sealed(ValidProbeComposite, &rig->boot_arena);
    if (!gain || !comp || ![comp wireStage:gain]) {
        return false;
    }
    rig->composite = comp;
    return true;
}

// LG-011 valid twin C: static boot arena into static pipeline pointer inside `@cold`.
static uint8_t g_static_boot_bytes[256];
static struct veriobjc_stack g_static_boot_arena;
static ValidProbeGainStage *g_static_boot_stage = (ValidProbeGainStage *)0;

veriObjC(cold)
bool valid_init_static_boot_stage_cold(void) {
    veriobjc_stack_init(&g_static_boot_arena, g_static_boot_bytes, sizeof(g_static_boot_bytes));
    g_static_boot_stage = valid_create_gain_stage_cold(&g_static_boot_arena, 9, 2);
    return g_static_boot_stage != (ValidProbeGainStage *)0;
}

// 4. LG-005 valid twin: CFG guard-clause dominance (`continue`, `break`, `return`, `||`, `&&`, `== false`).
veriObjC(steady_begin);

veriObjC(pure, nolatency)
int32_t valid_vresult_cfg_guard_clauses(
    const ValidProbeRes *stream,
    uint32_t count,
    ValidProbeRes hdr_a,
    ValidProbeRes hdr_b
) {
    if (vresult_is_ok(hdr_a) == false || !hdr_b.is_ok) {
        return -1;
    }
    int32_t acc = vresult_unwrap_checked(hdr_a) + vresult_unwrap_checked(hdr_b);

    if (!stream) return acc;
    for (uint32_t i = 0u; i < count; ++i) {
        ValidProbeRes item = stream[i];
        if (!vresult_is_ok(item)) {
            continue;
        }
        int32_t val = vresult_unwrap_checked(item);
        if (val < 0) {
            ValidProbeRes stop_item = stream[i];
            if (!vresult_is_ok(stop_item)) {
                break;
            }
            acc += vresult_unwrap_checked(stop_item);
            break;
        }
        acc += val;
    }

    if (vresult_is_ok(hdr_a) && vresult_is_ok(hdr_b)) {
        acc += hdr_a.value - hdr_b.value;
    }
    return acc;
}

veriObjC(steady_end);

// 6. `--opaque-report` @cold control function exercising `@bodyless-extern` and `@unqualified-indirect-call`.
veriObjC(cold, effect_io)
extern void cold_external_audit_sink(int32_t code);

typedef int32_t (*unqualified_cold_hook_fn)(int32_t);

veriObjC(cold, effect_io)
int32_t cold_opaque_audit_probe(unqualified_cold_hook_fn hook, int32_t x) {
    cold_external_audit_sink(x);
    if (hook) {
        return hook(x);
    }
    return x;
}
