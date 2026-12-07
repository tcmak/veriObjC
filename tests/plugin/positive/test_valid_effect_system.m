// Positive test: Effect system (@nolatency, @pure, @cold) and --effects-report survivor listing
#include "veriobjc_runtime.h"

veriObjC(effect_fence)
static inline void hw_store_fence(uint64_t *slot, uint64_t v) {
    *slot = v;
}

veriObjC(effect_io)
static inline void cold_diag_log(uint32_t code) {
    (void)code;
}

veriObjC(pure)
uint32_t compute_checksum(uint32_t a, uint32_t b) {
    return (a ^ b) + 0x9e3779b9u;
}

veriObjC(nolatency)
uint32_t fast_ring_publish(uint64_t *slot, uint32_t a, uint32_t b) {
    if (1) {
        uint32_t crc = compute_checksum(a, b);
        if (__builtin_expect(a > 0u, 1)) {
            hw_store_fence(slot, (uint64_t)crc);
        }
        if (a == b) {
            return crc ^ 1u;
        }
        return crc;
    }
    return 0u;
}

veriObjC(cold)
void cold_audit_entry(uint32_t code) {
    cold_diag_log(code);
}
