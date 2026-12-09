#include "veriobjc_runtime.h"

__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface SignalTap {
@private
    int32_t coefficient;
    int32_t sample_history;
}
- (void)initWithCoefficient:(int32_t)coeff sample:(int32_t)sample;
- (int32_t)evaluateTap;
@end

@implementation SignalTap
- (void)initWithCoefficient:(int32_t)coeff sample:(int32_t)sample {
    self->coefficient    = coeff;
    self->sample_history = sample;
}

- (int32_t)evaluateTap {
    return self->coefficient * self->sample_history;
}
@end

__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface FirFilterBank {
@private
    SignalTap *taps[16];
}
- (bool)setTapAt:(uint32_t)idx tap:(SignalTap *)tap;
- (int32_t)computeFilterOutput;
@end

@implementation FirFilterBank
- (bool)setTapAt:(uint32_t)idx tap:(SignalTap *)tap {
    if (idx >= 16u) {
        return false;
    }
    self->taps[idx] = tap;
    return true;
}

- (int32_t)computeFilterOutput {
    int32_t sum = 0;
    for (SignalTap *tap in self) {
        if (tap) {
            sum += [tap evaluateTap];
        }
    }
    return sum;
}
@end

int32_t run_fir_filter_bank(FirFilterBank *bank) {
    if (!bank) {
        return 0;
    }
    return [bank computeFilterOutput];
}
