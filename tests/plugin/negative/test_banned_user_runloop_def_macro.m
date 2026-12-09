// Negative plugin test (OO Refactoring Plan 2 Step 9 — VOBJC-META-013):
// Verifies that a user-defined class-generating macro of the same shape as
// `vrunloop_sealed_def` under a non-whitelisted name is rejected by VOBJC-META-013.

#include "veriobjc_runtime.h"
#include <rt/dispatch.h>

__attribute__((objc_root_class))
veriObjC(sealed)
@interface UserMacroPollBase
- (uint32_t)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency);
@end

@implementation UserMacroPollBase
- (uint32_t)poll:(vticks)now budget:(uint32_t)budget veriObjC(nolatency) {
    (void)now;
    (void)budget;
    return 0u;
}
@end

#define user_custom_runloop_def(Name, BaseClass, N) \
    __attribute__((objc_root_class)) \
    veriObjC(sealed, final) \
    @interface Name { \
    @private \
        BaseClass *slots[N]; \
        uint32_t   count; \
    } \
    - (void)initAtTick:(vticks)start_tick veriObjC(cold); \
    - (uint32_t)stepAt:(vticks)now veriObjC(nolatency); \
    @end \
    @implementation Name \
    - (void)initAtTick:(vticks)start_tick veriObjC(cold) { \
        (void)start_tick; \
        self->count = 0u; \
    } \
    - (uint32_t)stepAt:(vticks)now veriObjC(nolatency) { \
        return (self->count > 0u && self->slots[0]) ? [self->slots[0] poll:now budget:1u] : 0u; \
    } \
    @end

user_custom_runloop_def(UserCustomRunloop2, UserMacroPollBase, 2)
