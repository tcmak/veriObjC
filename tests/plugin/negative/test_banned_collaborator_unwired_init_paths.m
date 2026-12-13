// Negative Plugin Test (Task 7u.8.3 / VOBJC-MEM-036 / LG-013):
// Syntactic/CFG definite-assignment of non-nullable @private collaborator ivars:
//   1. bool @cold initializer leaving a collaborator unassigned on one `return true` branch
//   2. vresult @cold initializer assigning NULL on a `vresult_ok` path
//   3. void @cold initializer taking an early `return;` leaving collaborator unassigned
//   4. Pointer-returning @cold initializer omitting second collaborator before `return self`
//   5. Class with non-nullable @private collaborator ivar and zero @cold initializers
//   6. Non-initializer method clobbering a collaborator ivar with NULL post-init
//   7. Unanalyzed indirect write (`&self->book` passed to helper) failing closed AND
//      surfacing `@opaque-ivar-addr (&self->book)` under `--opaque-report`

#include "rt/dispatch.h"
#include "veriobjc_runtime.h"
#include "vstd/result.h"
#include <stdbool.h>
#include <stdint.h>

vresult_def(WireInitStatus, uint32_t, uint32_t);

veriObjC(sealed, final) __attribute__((objc_root_class))
@interface WiredBookDep {
@private
    uint32_t lots;
}
- (uint32_t)readLots veriObjC(pure, nolatency);
@end

@implementation WiredBookDep
- (uint32_t)readLots veriObjC(pure, nolatency) {
    return self->lots;
}
@end

veriObjC(sealed, final) __attribute__((objc_root_class))
@interface WiredLedgerDep {
@private
    uint32_t seq;
}
- (uint32_t)readSeq veriObjC(pure, nolatency);
@end

@implementation WiredLedgerDep
- (uint32_t)readSeq veriObjC(pure, nolatency) {
    return self->seq;
}
@end

// 1. bool initializer missing `self->book` on `!assign_book` branch reaching `return true`
veriObjC(sealed, final) __attribute__((objc_root_class))
@interface PartialBranchBoolOwner {
@private
    WiredBookDep   *book;
    WiredLedgerDep *ledger;
}
- (bool)initWithBook:(WiredBookDep *)b ledger:(WiredLedgerDep *)l flag:(bool)assign_book veriObjC(cold);
@end

@implementation PartialBranchBoolOwner
- (bool)initWithBook:(WiredBookDep *)b ledger:(WiredLedgerDep *)l flag:(bool)assign_book veriObjC(cold) {
    if (!b || !l) return false;
    if (assign_book) {
        self->book = b;
    }
    self->ledger = l;
    return true;
}
@end

// 2. vresult initializer assigning NULL on a vresult_ok return path
veriObjC(sealed, final) __attribute__((objc_root_class))
@interface NullOnVResultOkOwner {
@private
    WiredBookDep *book;
}
- (WireInitStatus)initWithBookRes:(WiredBookDep *)b veriObjC(cold);
@end

@implementation NullOnVResultOkOwner
- (WireInitStatus)initWithBookRes:(WiredBookDep *)b veriObjC(cold) {
    if (!b) return vresult_err(WireInitStatus, 1u);
    self->book = (WiredBookDep *)0;
    return vresult_ok(WireInitStatus, 1u);
}
@end

// 3. void initializer with early `return;` leaving `self->book` unassigned on normal exit
veriObjC(sealed, final) __attribute__((objc_root_class))
@interface EarlyReturnVoidOwner {
@private
    WiredBookDep *book;
}
- (void)initVoidBook:(WiredBookDep *)b veriObjC(cold);
@end

@implementation EarlyReturnVoidOwner
- (void)initVoidBook:(WiredBookDep *)b veriObjC(cold) {
    if (!b) {
        return;
    }
    self->book = b;
}
@end

// 4. Pointer-returning @cold initializer omitting `self->ledger` before `return self`
veriObjC(sealed, final) __attribute__((objc_root_class))
@interface MissingSecondPtrInitOwner {
@private
    WiredBookDep   *book;
    WiredLedgerDep *ledger;
}
- (MissingSecondPtrInitOwner *)initSelfWithBook:(WiredBookDep *)b ledger:(WiredLedgerDep *)l veriObjC(cold);
@end

@implementation MissingSecondPtrInitOwner
- (MissingSecondPtrInitOwner *)initSelfWithBook:(WiredBookDep *)b ledger:(WiredLedgerDep *)l veriObjC(cold) {
    if (!b || !l) return (MissingSecondPtrInitOwner *)0;
    self->book = b;
    return self;
}
@end

// 5. Class declaring non-nullable @private collaborator ivar with zero @cold initializers
veriObjC(sealed, final) __attribute__((objc_root_class))
@interface ZeroInitCollabOwner {
@private
    WiredBookDep *book;
}
- (uint32_t)steadyQuery veriObjC(pure, nolatency);
@end

@implementation ZeroInitCollabOwner
- (uint32_t)steadyQuery veriObjC(pure, nolatency) {
    return [self->book readLots];
}
@end

// 6. Non-initializer method overwriting collaborator ivar with NULL post-init
veriObjC(sealed, final) __attribute__((objc_root_class))
@interface PostInitNullClobberOwner {
@private
    WiredBookDep *book;
}
- (bool)initWithBook:(WiredBookDep *)b veriObjC(cold);
- (void)clobberBookSteady veriObjC(nolatency);
@end

@implementation PostInitNullClobberOwner
- (bool)initWithBook:(WiredBookDep *)b veriObjC(cold) {
    if (!b) return false;
    self->book = b;
    return true;
}
- (void)clobberBookSteady veriObjC(nolatency) {
    self->book = (WiredBookDep *)0;
}
@end

// 7. Unanalyzed indirect write shape (`&self->book`) fails closed and surfaces in --opaque-report
veriObjC(cold)
static inline void opaque_indirect_ivar_fill(WiredBookDep **out_slot, WiredBookDep *val) {
    if (out_slot) *out_slot = val;
}

veriObjC(sealed, final) __attribute__((objc_root_class))
@interface OpaqueIndirectInitOwner {
@private
    WiredBookDep *book;
}
- (bool)initIndirect:(WiredBookDep *)b veriObjC(cold);
@end

@implementation OpaqueIndirectInitOwner
- (bool)initIndirect:(WiredBookDep *)b veriObjC(cold) {
    if (!b) return false;
    opaque_indirect_ivar_fill(&self->book, b);
    return true;
}
@end
