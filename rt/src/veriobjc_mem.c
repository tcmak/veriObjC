#include "veriobjc_runtime.h"

// ---------------------------------------------------------------------------
// rt/src/veriobjc_mem.c — Freestanding ISO C Memory Primitives (Task 7f.2)
//
// Compiled with `-fno-builtin` scoped strictly to this translation unit so
// Clang/LLVM cannot lower byte loops back into recursive `memcpy` / `memset` /
// `memmove` / `memcmp` calls, while keeping `-mno-sse` integer-only codegen
// for bare-metal / kernel targets.
//
// Overlap contract (ISO C23 §7.26.2):
//   - `memcpy` behavior is undefined on overlapping [src, src + n) and
//     [dst, dst + n) regions; callers requiring overlap safety MUST call
//     `memmove`.
//   - `memmove` handles arbitrary overlapping regions deterministically by
//     copying forward when `dst < src` and backward when `dst > src`.
// ---------------------------------------------------------------------------

void *memcpy(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    for (size_t i = 0u; i < n; ++i) {
        d[i] = s[i];
    }
    return dst;
}

void *memset(void *dst, int c, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    uint8_t byte_val = (uint8_t)c;
    for (size_t i = 0u; i < n; ++i) {
        d[i] = byte_val;
    }
    return dst;
}

void *memmove(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    if (d == s || n == 0u) {
        return dst;
    }
    if ((uintptr_t)d < (uintptr_t)s) {
        for (size_t i = 0u; i < n; ++i) {
            d[i] = s[i];
        }
    } else {
        for (size_t i = n; i > 0u; --i) {
            d[i - 1u] = s[i - 1u];
        }
    }
    return dst;
}

int memcmp(const void *s1, const void *s2, size_t n) {
    const uint8_t *a = (const uint8_t *)s1;
    const uint8_t *b = (const uint8_t *)s2;
    for (size_t i = 0u; i < n; ++i) {
        if (a[i] != b[i]) {
            return (int)a[i] - (int)b[i];
        }
    }
    return 0;
}
