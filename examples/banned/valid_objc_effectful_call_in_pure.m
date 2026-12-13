// examples/banned/valid_objc_effectful_call_in_pure.m
// Valid stock Clang 23 Objective-C / C23, rejected by VeriObjC VOBJC-MEM-035:
// Calling an effectful routine (`veriObjC(effect_io)`) from a `veriObjC(pure)` function.
#include "veriobjc_runtime.h"

veriObjC(effect_io)
static void corpus_io_trace_sink(uint32_t seq) {
    (void)seq;
}

veriObjC(pure)
uint32_t corpus_pure_hash_with_hidden_io(uint32_t seq) {
    corpus_io_trace_sink(seq);
    return seq ^ 0x9E3779B9u;
}
