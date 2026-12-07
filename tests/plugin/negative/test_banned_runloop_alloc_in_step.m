// Banned (Task 7a.4): calling heap malloc() inside a @nolatency runloop step.
// Rejected by the shipped Task 2.8.1 @alloc gate.

#include "veriobjc_runtime.h"
#include <vstd/runloop.h>

extern void *malloc(size_t size);

veriObjC(nolatency)
uint32_t bad_runloop_alloc_pollable(void *ctx, vticks now, uint32_t budget) {
    (void)ctx;
    (void)now;
    (void)budget;
    void *p = malloc(64u);
    return (p != NULL) ? 1u : 0u;
}
