// Negative test (Task 7f.6 #1 — VOBJC-MEM-001):
// Mutually recursive helper summary SCC caching order-dependence.
// Calling `rec_b` (or `out_rec_y` / `ret_rec_n`) first from an unrelated earlier
// caller must NEVER poison `HelperSummaryCache` with a partial recursion-cut `{}`
// summary that allows a later `rec_a(scoped_ptr, ...)` call to escape undetected.
#include "veriobjc_runtime.h"

static int32_t *g_rec_global_sink = (int32_t *)0;

static void rec_b(int32_t *p, int depth);

static void rec_a(int32_t *p, int depth) {
    if (depth <= 0) {
        return;
    }
    rec_b(p, depth - 1);
}

static void rec_b(int32_t *p, int depth) {
    if (depth == 0) {
        g_rec_global_sink = p;
        return;
    }
    rec_a(p, depth - 1);
}

// Unrelated earlier caller primes `rec_b` first with NULL.
void primer_call_b_before_a(void) {
    rec_b((int32_t *)0, 0);
}

// Must FAIL (VOBJC-MEM-001): `rec_a` forwards `scoped_a` to `rec_b` -> `g_rec_global_sink`.
void illegal_escape_order_b_primed_then_a(struct veriobjc_stack *stack) {
    if (!stack) return;
    VERIOBJC_SCOPED_STACK(stack);
    int32_t *scoped_a = (int32_t *)veriobjc_stack_alloc(stack, sizeof(int32_t));
    rec_a(scoped_a, 1);
}

// Symmetric check: 3-way mutual recursion cycle `cyc_1 -> cyc_2 -> cyc_3 -> cyc_1`
// where `cyc_1` is analyzed first and `cyc_3` stores its parameter to `g_alt_global_sink`.
static int32_t *g_alt_global_sink = (int32_t *)0;

static void cyc_2(int32_t *p, int depth);
static void cyc_3(int32_t *p, int depth);

static void cyc_1(int32_t *p, int depth) {
    if (depth <= 0) return;
    cyc_2(p, depth - 1);
}

static void cyc_2(int32_t *p, int depth) {
    if (depth <= 0) return;
    cyc_3(p, depth - 1);
}

static void cyc_3(int32_t *p, int depth) {
    if (depth == 0) {
        g_alt_global_sink = p;
        return;
    }
    cyc_1(p, depth - 1);
}

// Must FAIL (VOBJC-MEM-001): `cyc_1 -> cyc_2 -> cyc_3` leaks `scoped_cyc` to `g_alt_global_sink`.
void illegal_escape_three_way_recursive_cycle(struct veriobjc_stack *stack) {
    if (!stack) return;
    VERIOBJC_SCOPED_STACK(stack);
    int32_t *scoped_cyc = (int32_t *)veriobjc_stack_alloc(stack, sizeof(int32_t));
    cyc_1(scoped_cyc, 2);
}

// Mutual recursion escaping through an out-parameter (`out_rec_q` primed before `out_rec_p`).
static void out_rec_q(int32_t **dst, int32_t *src, int depth);

static void out_rec_p(int32_t **dst, int32_t *src, int depth) {
    if (depth <= 0) return;
    out_rec_q(dst, src, depth - 1);
}

static void out_rec_q(int32_t **dst, int32_t *src, int depth) {
    if (depth == 0) {
        if (dst) *dst = src;
        return;
    }
    out_rec_p(dst, src, depth - 1);
}

void primer_call_out_q_first(void) {
    out_rec_q((int32_t **)0, (int32_t *)0, 0);
}

// Must FAIL (VOBJC-MEM-001): `out_rec_p` stores inner `scoped_out` into `outer_slot`.
void illegal_escape_recursive_out_param(struct veriobjc_stack *stack) {
    if (!stack) return;
    int32_t *outer_slot = (int32_t *)0;
    {
        VERIOBJC_SCOPED_STACK(stack);
        int32_t *scoped_out = (int32_t *)veriobjc_stack_alloc(stack, sizeof(int32_t));
        out_rec_p(&outer_slot, scoped_out, 1);
    }
    (void)outer_slot;
}

// Mutual recursion returning a parameter (`ret_rec_n` primed before `ret_rec_m`).
static int32_t *ret_rec_n(int32_t *p, int depth);

static int32_t *ret_rec_m(int32_t *p, int depth) {
    if (depth <= 0) return (int32_t *)0;
    return ret_rec_n(p, depth - 1);
}

static int32_t *ret_rec_n(int32_t *p, int depth) {
    if (depth == 0) return p;
    return ret_rec_m(p, depth - 1);
}

int32_t *primer_call_ret_n_first(void) {
    return ret_rec_n((int32_t *)0, 0);
}

// Must FAIL (VOBJC-MEM-001): `ret_rec_m` returns `scoped_ret` into `outer_ret`.
void illegal_escape_recursive_return(struct veriobjc_stack *stack) {
    if (!stack) return;
    int32_t *outer_ret = (int32_t *)0;
    {
        VERIOBJC_SCOPED_STACK(stack);
        int32_t *scoped_ret = (int32_t *)veriobjc_stack_alloc(stack, sizeof(int32_t));
        outer_ret = ret_rec_m(scoped_ret, 1);
    }
    (void)outer_ret;
}
