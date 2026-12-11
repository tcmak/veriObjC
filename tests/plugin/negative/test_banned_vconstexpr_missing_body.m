// Task 9.1.2c (Red -> Green, case ii): Calling a vconstexpr-annotated function
// whose body is absent from the translation unit (bare prototype / missing
// definition, which stock Clang accepts without -Werror) must fail closed
// with VOBJC-META-016.
#include "veriobjc_runtime.h"

vconstexpr uint32_t missing_body_constexpr_table(uint32_t tier);

uint32_t caller_of_bodyless_vconstexpr(void) {
    return missing_body_constexpr_table(2u);
}
