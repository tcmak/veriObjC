// fix_protocol_dfa_router.m — Compile-Time Regular Expressions (`vregex`) to `.rodata` DFA
// Stateless FIX tag checks are plain functions (Step 10: no hollow class wrapper).

#include "veriobjc_runtime.h"

veriObjC(pure, nolatency)
bool is_valid_instrument_symbol(const char *buf, size_t len) {
    return buf && vregex_match("[A-Z]+[0-9]*", buf, len);
}

veriObjC(pure, nolatency)
bool is_valid_fix_header(const char *buf, size_t len) {
    return buf && vregex_match("8=FIX(42|44|50)", buf, len);
}

veriObjC(pure, nolatency)
bool validate_incoming_fix_frame(
    const char *hdr_buf,
    size_t hdr_len,
    const char *sym_buf,
    size_t sym_len
) {
    if (!is_valid_fix_header(hdr_buf, hdr_len)) {
        return false;
    }
    return is_valid_instrument_symbol(sym_buf, sym_len);
}
