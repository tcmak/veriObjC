// Negative test (Task 7f.6 #7 / LG-012 & LG-011 — VOBJC-MEM-001):
// Objective-C `ObjCIvarRefExpr` (`self->ivar`, `obj->ivar`) and `ObjCMethodDecl`
// closed-world parameter-to-ivar / parameter-to-global / parameter-to-out-param sinks,
// plus active `VERIOBJC_SCOPED_STACK` arena-escape rejection across `@cold` factories.
#include "veriobjc_runtime.h"
#include "rt/dispatch.h"

static int32_t *g_objc_method_global_sink = (int32_t *)0;

__attribute__((objc_root_class))
veriObjC(sealed)
@interface ProbePolySinkBase {
@public
    int32_t tag_id;
}
- (void)relayScoped:(int32_t *)ptr veriObjC(nolatency);
@end

@implementation ProbePolySinkBase
- (void)relayScoped:(int32_t *)ptr veriObjC(nolatency) {
    (void)ptr;
}
@end

veriObjC(sealed, final)
@interface ProbePolySinkLeaf : ProbePolySinkBase {
@public
    int32_t *leaf_stashed;
}
- (void)relayScoped:(int32_t *)ptr veriObjC(nolatency);
@end

@implementation ProbePolySinkLeaf
- (void)relayScoped:(int32_t *)ptr veriObjC(nolatency) {
    self->leaf_stashed = ptr;
}
@end

__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface ProbeIvarHolder {
@public
    int32_t *stashed_ptr;
}
- (void)illegalDirectSelfIvarEscape:(struct veriobjc_stack *)stack veriObjC(nolatency);
- (void)stashParamToIvar:(int32_t *)candidate veriObjC(nolatency);
- (void)stashParamToGlobal:(int32_t *)candidate veriObjC(cold);
- (int32_t *)echoParamBack:(int32_t *)candidate veriObjC(nolatency);
@end

@implementation ProbeIvarHolder

// 1. Direct `self->stashed_ptr = inner` inside an Objective-C method.
- (void)illegalDirectSelfIvarEscape:(struct veriobjc_stack *)stack veriObjC(nolatency) {
    if (!stack) return;
    VERIOBJC_SCOPED_STACK(stack);
    int32_t *inner_self = (int32_t *)veriobjc_stack_alloc(stack, sizeof(int32_t));
    self->stashed_ptr = inner_self;
}

- (void)stashParamToIvar:(int32_t *)candidate veriObjC(nolatency) {
    self->stashed_ptr = candidate;
}

- (void)stashParamToGlobal:(int32_t *)candidate veriObjC(cold) {
    g_objc_method_global_sink = candidate;
}

- (int32_t *)echoParamBack:(int32_t *)candidate veriObjC(nolatency) {
    return candidate;
}

@end

// 2. Direct `holder->stashed_ptr = inner` on a parameter/outer Objective-C object.
void illegal_direct_obj_ivar_escape(ProbeIvarHolder *holder, struct veriobjc_stack *stack) {
    if (!holder || !stack) return;
    VERIOBJC_SCOPED_STACK(stack);
    int32_t *inner_obj = (int32_t *)veriobjc_stack_alloc(stack, sizeof(int32_t));
    holder->stashed_ptr = inner_obj;
}

// 3. Method summary escape `[holder stashParamToIvar:inner_msg]` into `holder` ivar.
void illegal_method_ivar_summary_escape(ProbeIvarHolder *holder, struct veriobjc_stack *stack) {
    if (!holder || !stack) return;
    VERIOBJC_SCOPED_STACK(stack);
    int32_t *inner_msg = (int32_t *)veriobjc_stack_alloc(stack, sizeof(int32_t));
    [holder stashParamToIvar:inner_msg];
}

// 4. Polymorphic `@sealed` base-pointer message send where a concrete subclass
//    override stashes the argument into `self->leaf_stashed`.
veriObjC(nolatency)
void illegal_sealed_poly_method_escape(ProbePolySinkBase *base, struct veriobjc_stack *stack) {
    if (!base || !stack) return;
    VERIOBJC_SCOPED_STACK(stack);
    int32_t *inner_poly = (int32_t *)veriobjc_stack_alloc(stack, sizeof(int32_t));
    [base relayScoped:inner_poly];
}

// 5. Method returning its parameter (`[holder echoParamBack:inner_echo]`) stored to outer var,
//    plus method storing parameter to global (`[holder stashParamToGlobal:inner_glob]`).
veriObjC(cold)
void illegal_method_return_and_global_escape(ProbeIvarHolder *holder, struct veriobjc_stack *stack) {
    if (!holder || !stack) return;
    int32_t *outer_echo = (int32_t *)0;
    {
        VERIOBJC_SCOPED_STACK(stack);
        int32_t *inner_echo = (int32_t *)veriobjc_stack_alloc(stack, sizeof(int32_t));
        outer_echo = [holder echoParamBack:inner_echo];
        [holder stashParamToGlobal:inner_echo];
    }
    (void)outer_echo;
}

// 6. LG-011 caller-mark safety: `boot_make_holder` is a valid `@cold` factory on an
//    un-marked arena parameter, MUST still be rejected when called on an actively
//    `VERIOBJC_SCOPED_STACK`-marked arena and stored into `outer_holder`!
veriObjC(cold)
static ProbeIvarHolder *boot_make_holder(struct veriobjc_stack *arena) {
    return veriobjc_alloc_sealed(ProbeIvarHolder, arena);
}

veriObjC(cold)
void illegal_factory_escape_past_active_scoped_mark(struct veriobjc_stack *stack) {
    if (!stack) return;
    ProbeIvarHolder *outer_holder = (ProbeIvarHolder *)0;
    {
        VERIOBJC_SCOPED_STACK(stack);
        outer_holder = boot_make_holder(stack);
    }
    (void)outer_holder;
}

// 7. LG-011 parameter-arena-to-global safety: an unknown caller parameter arena
//    cannot be assumed to outlive static/global storage.
static ProbeIvarHolder *g_leaked_param_arena_holder = (ProbeIvarHolder *)0;

veriObjC(cold)
void illegal_param_arena_alloc_to_global(struct veriobjc_stack *param_arena) {
    g_leaked_param_arena_holder = veriobjc_alloc_sealed(ProbeIvarHolder, param_arena);
}
