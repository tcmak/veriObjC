// pipeline_oo.m — Task 7f.4 Steps 1–2 Red placeholder (fails smoke execution until OO slice lands)
#include "veriobjc_runtime.h"

veriObjC(cold, effect_io, effect_blocking)
int run_hft_oo_reference_pipeline(void) {
    return 1;
}

#ifdef VERIOBJC_EXAMPLE_MAIN
veriObjC(cold, effect_io, effect_blocking)
int main(void) {
    return run_hft_oo_reference_pipeline();
}
#endif
