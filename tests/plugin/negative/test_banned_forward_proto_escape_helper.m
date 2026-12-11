// Task 9.1.2b (Red -> Green): Escaping data-stack reference via a forward-declared
// intra-TU helper defined below the caller MUST diagnose the spec-correct
// VOBJC-MEM-001 helper-escape provenance (global sink via helper), never drift
// to an external FFI boundary diagnostic (VOBJC-MEM-008).
#include "veriobjc_runtime.h"

static int32_t *g_forward_escape_sink = 0;

static void stash_stack_ptr_below(int32_t *ptr);

void caller_leaks_through_forward_helper(struct veriobjc_stack *arena) {
    if (!arena) return;
    VERIOBJC_SCOPED_STACK(arena);
    int32_t *inner_ptr = (int32_t *)veriobjc_stack_alloc(arena, sizeof(int32_t));
    if (inner_ptr) {
        *inner_ptr = 42;
        stash_stack_ptr_below(inner_ptr);
    }
}

static void stash_stack_ptr_below(int32_t *ptr) {
    g_forward_escape_sink = ptr;
}
