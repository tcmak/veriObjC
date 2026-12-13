// Task 7c.2 (§2.1, VOBJC-MEM-033, LG-004 static-state & external-global rules):
// Reject inside `veriObjC(steady_begin)` / `veriObjC(steady_end)`:
//   1. Mutable file-scope `static uint64_t leak;`
//   2. Mutable function-local `static uint64_t seq;`
//   3. Shallow pointer-const `static int * const p` (mutable pointee) and
//      non-const pointer `static const int *p` and `const struct { int *p; }`
//   4. `volatile const`, `_Atomic`, and `_Thread_local` statics regardless of `const`
//   5. Reading or mutating a non-capability mutable global defined *outside*
//      the steady region (side-door leak).
#include "veriobjc_runtime.h"

static uint64_t g_outside_mutable_side_door = 42ULL;
static int g_mutable_pointee_target = 7;

struct sneaky_ptr_wrapper {
    int *mut_ptr;
};

__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface MutableIvarBox {
@public
    uint32_t counter;
}
@end

@implementation MutableIvarBox
@end

veriObjC(steady_begin);

// 1. Mutable file-scope static inside steady region
static uint64_t leak = 0ULL;

// 1b. `const` ObjC object pointer (ivars remain mutable across steady turns!)
static MutableIvarBox * const kConstObjPtrWithMutableIvars = (MutableIvarBox *)0;

// 3a. Pointer-const with mutable pointee (`++*shallow_const_ptr` mutates state!)
static int * const shallow_const_ptr = &g_mutable_pointee_target;

// 3b. Mutable pointer to const int
static const int *mutable_ptr_to_const = (const int *)0;

// 3c. `const` struct wrapping a pointer to mutable int
static const struct sneaky_ptr_wrapper kWrappedMutPtr = {
    .mut_ptr = &g_mutable_pointee_target
};

// 4. `volatile`, `_Atomic`, and `_Thread_local` statics rejected even with `const`
static volatile const uint32_t kVolatileMmioShadow = 1u;
static _Atomic uint32_t kAtomicCounter = 0u;
static _Thread_local const uint32_t kTlsConstSlot = 9u;

uint64_t steady_region_function_local_and_side_door(uint64_t delta) {
    // 2. Mutable function-local static
    static uint64_t local_persist_seq = 0ULL;
    local_persist_seq += delta;

    // 5. Side-door reference to mutable global defined outside the steady region
    g_outside_mutable_side_door += delta;
    return local_persist_seq + g_outside_mutable_side_door + leak
         + (uint64_t)(*shallow_const_ptr)
         + (uint64_t)(mutable_ptr_to_const ? *mutable_ptr_to_const : 0)
         + (uint64_t)(*kWrappedMutPtr.mut_ptr)
         + (uint64_t)kVolatileMmioShadow
         + (uint64_t)kAtomicCounter
         + (uint64_t)kTlsConstSlot
         + (uint64_t)(kConstObjPtrWithMutableIvars != (MutableIvarBox *)0);
}

veriObjC(steady_end);
