// Task 9.1.2a (Red -> Green): Conflicting redeclaration intersection test.
// When one redeclaration declares `veriObjC(cold)` and another declares
// `veriObjC(nolatency)`, Clang Sema inherits `AnnotateAttr("objc_cold")` onto
// the definition (`isInherited() == true`), which MUST NOT grant `@cold`
// caller permission to a `veriObjC(nolatency)` body.
#include "veriobjc_runtime.h"

veriObjC(cold) static void cold_helper(void) {}

veriObjC(cold) void inconsistent_caller(void);
veriObjC(nolatency) void inconsistent_caller(void) {
    cold_helper();
}
