// Valid stock Objective-C corpus file (Task 7f.6 #1 — VOBJC-MEM-001):
// Compiles cleanly under plain Clang 23 (-Werror), rejected by VeriObjC regardless of
// helper call/declaration order when mutually recursive helpers leak a scoped pointer.
#include "veriobjc_runtime.h"

static int32_t *g_corpus_rec_sink = (int32_t *)0;

static void corpus_rec_b(int32_t *p, int depth);

static void corpus_rec_a(int32_t *p, int depth) {
    if (depth <= 0) return;
    corpus_rec_b(p, depth - 1);
}

static void corpus_rec_b(int32_t *p, int depth) {
    if (depth == 0) {
        g_corpus_rec_sink = p;
        return;
    }
    corpus_rec_a(p, depth - 1);
}

void corpus_prime_b_first(void) {
    corpus_rec_b((int32_t *)0, 0);
}

void corpus_escape_recursive_a_after_b_primed(struct veriobjc_stack *stack) {
    if (!stack) return;
    VERIOBJC_SCOPED_STACK(stack);
    int32_t *local_val = (int32_t *)veriobjc_stack_alloc(stack, sizeof(int32_t));
    corpus_rec_a(local_val, 1);
}
