// Negative test (Task 7f.6 #5 / LG-005 — VOBJC-MEM-014):
// CFG dominance for `vresult`: non-aborting guard clauses and post-loop `break` exits
// must NOT prove `.is_ok` at merge points where an error path remains reachable.
#include "veriobjc_runtime.h"
#include "vstd/result.h"

vresult_def(ProbeIntRes, int32_t, uint32_t);

// 1. Negated guard clause falls through without return/continue/break.
int32_t illegal_fallthrough_negated_guard(ProbeIntRes r, uint32_t *err_counter) {
    if (!vresult_is_ok(r)) {
        if (err_counter) (*err_counter)++;
    }
    return vresult_unwrap_checked(r);
}

// 2. `if (!vresult_is_ok(r)) break;` proves `r` inside the loop body AFTER the guard,
//    NOT outside the loop after `break` exits on error!
int32_t illegal_post_break_unwrap_outside_loop(const ProbeIntRes *items, uint32_t n) {
    ProbeIntRes cur = vresult_err(ProbeIntRes, 1u);
    for (uint32_t i = 0u; i < n; ++i) {
        cur = items[i];
        if (!vresult_is_ok(cur)) {
            break;
        }
    }
    return vresult_unwrap_checked(cur);
}

// 3. Reassigning `r` after an early-return guard invalidates the prior `.is_ok` proof.
int32_t illegal_reassigned_after_guard(ProbeIntRes first, ProbeIntRes second) {
    if (!vresult_is_ok(first)) {
        return -1;
    }
    first = second;
    return vresult_unwrap_checked(first);
}
