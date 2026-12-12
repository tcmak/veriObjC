// Task 7c.1 (§1.1 #1, Red -> Green): Converting a `veriObjC(cold, effect_io)`
// function to a `veriObjC(fn_effect(nolatency))` typedef must be rejected
// at compile time with VOBJC-META-015 (both permission excess and guarantee shortfall).
#include "veriobjc_runtime.h"

typedef uint32_t (*steady_tick_fn_t)(uint32_t x) veriObjC(fn_effect(nolatency));

veriObjC(cold, effect_io)
static uint32_t cold_io_stage(uint32_t x) {
    return x + 1u;
}

uint32_t bind_cold_into_nolatency_slot(uint32_t v) {
    steady_tick_fn_t fn = cold_io_stage;
    steady_tick_fn_t casted = (steady_tick_fn_t)cold_io_stage;
    return fn(v) + casted(v);
}
