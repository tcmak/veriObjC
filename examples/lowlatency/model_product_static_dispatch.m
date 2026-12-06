// model_product_static_dispatch.m — Block 7b Belief-Test Example #7 (exercises Task 2.3)
// Provenance: Savine, *Modern Computational Finance* (Wiley 2019) Ch. 6 template-method
//   model/product decoupling via closed-world `@sealed`/`@final` static dispatch
//   (100% VeriObjC-native design; zero `objc_msgSend`, zero `-lobjc`, zero heap).

#include "veriobjc_runtime.h"
#include "rt/dispatch.h"
#include "vstd/span.h"

// 1. Sealed Model Hierarchy (`TickDynamicsModel`)
__attribute__((objc_root_class))
__attribute__((objc_sealed))
@interface TickDynamicsModel {
@public
    int32_t spot_ticks;
}
- (int32_t)evolveAtHorizon:(int32_t)step_idx shock:(int32_t)shock_ticks;
@end

@implementation TickDynamicsModel
- (int32_t)evolveAtHorizon:(int32_t)step_idx shock:(int32_t)shock_ticks {
    return spot_ticks + step_idx + shock_ticks;
}
@end

__attribute__((objc_sealed))
__attribute__((objc_final))
@interface DriftTickModel : TickDynamicsModel {
@public
    int32_t drift_per_step;
}
- (int32_t)evolveAtHorizon:(int32_t)step_idx shock:(int32_t)shock_ticks;
@end

@implementation DriftTickModel
- (int32_t)evolveAtHorizon:(int32_t)step_idx shock:(int32_t)shock_ticks {
    return spot_ticks + (drift_per_step * step_idx) + shock_ticks;
}
@end

__attribute__((objc_sealed))
__attribute__((objc_final))
@interface MeanRevertTickModel : TickDynamicsModel {
@public
    int32_t anchor_ticks;
    int32_t pull_shift;
}
- (int32_t)evolveAtHorizon:(int32_t)step_idx shock:(int32_t)shock_ticks;
@end

@implementation MeanRevertTickModel
- (int32_t)evolveAtHorizon:(int32_t)step_idx shock:(int32_t)shock_ticks {
    int32_t gap = anchor_ticks - spot_ticks;
    return spot_ticks + (gap >> pull_shift) + step_idx + shock_ticks;
}
@end

// 2. Sealed Product Hierarchy (`PayoffProduct`) — decoupled from concrete model!
__attribute__((objc_root_class))
__attribute__((objc_sealed))
@interface PayoffProduct {
@public
    int32_t notional_lots;
}
- (int32_t)evaluateTerminalSpot:(int32_t)terminal_ticks;
@end

@implementation PayoffProduct
- (int32_t)evaluateTerminalSpot:(int32_t)terminal_ticks {
    return terminal_ticks * notional_lots;
}
@end

__attribute__((objc_sealed))
__attribute__((objc_final))
@interface VanillaCallProduct : PayoffProduct {
@public
    int32_t strike_ticks;
}
- (int32_t)evaluateTerminalSpot:(int32_t)terminal_ticks;
@end

@implementation VanillaCallProduct
- (int32_t)evaluateTerminalSpot:(int32_t)terminal_ticks {
    int32_t intrinsic = terminal_ticks - strike_ticks;
    return (intrinsic > 0) ? (intrinsic * notional_lots) : 0;
}
@end

__attribute__((objc_sealed))
__attribute__((objc_final))
@interface DigitalCapProduct : PayoffProduct {
@public
    int32_t trigger_ticks;
    int32_t payout_per_lot;
}
- (int32_t)evaluateTerminalSpot:(int32_t)terminal_ticks;
@end

@implementation DigitalCapProduct
- (int32_t)evaluateTerminalSpot:(int32_t)terminal_ticks {
    return (terminal_ticks >= trigger_ticks) ? (payout_per_lot * notional_lots) : 0;
}
@end

vspan_def(PayoffProductSpan, PayoffProduct *);

// Polymorphic valuation engine: dispatches across BOTH `@sealed` hierarchies via
// lowered 16-bit tag switches (`@__veriobjc_dispatch_*`) with zero `objc_msgSend`.
__attribute__((noinline))
veriobjc_nolatency
int32_t price_portfolio_step(
    TickDynamicsModel *model,
    PayoffProductSpan products,
    int32_t horizon_step,
    int32_t shock_ticks
) {
    int32_t terminal = [model evolveAtHorizon:horizon_step shock:shock_ticks];
    int32_t total_payoff = 0;
    for (size_t i = 0u; i < products.len; ++i) {
        PayoffProduct **prod_slot = vspan_at(&products, i);
        if (prod_slot && *prod_slot) {
            total_payoff += [*prod_slot evaluateTerminalSpot:terminal];
        }
    }
    return total_payoff;
}

veriobjc_nolatency
int run_model_product_dispatch_belief(void) {
    uint8_t arena_mem[512] __attribute__((aligned(16)));
    struct veriobjc_stack stack;
    veriobjc_stack_init(&stack, arena_mem, sizeof(arena_mem));

    int32_t drift_portfolio_val = 0;
    int32_t revert_portfolio_val = 0;
    {
        VERIOBJC_SCOPED_STACK(&stack);

        DriftTickModel      *m_drift  = veriobjc_alloc_sealed(DriftTickModel, &stack);
        MeanRevertTickModel *m_revert = veriobjc_alloc_sealed(MeanRevertTickModel, &stack);
        VanillaCallProduct  *p_call   = veriobjc_alloc_sealed(VanillaCallProduct, &stack);
        DigitalCapProduct   *p_digi   = veriobjc_alloc_sealed(DigitalCapProduct, &stack);
        if (!m_drift || !m_revert || !p_call || !p_digi) {
            return 1;
        }

        // m_drift: 1000 + 4 * 5 + 10 = 1030
        m_drift->spot_ticks     = 1000;
        m_drift->drift_per_step = 4;

        // m_revert: 1000 + ((1040 - 1000) >> 2) + 5 + 10 = 1000 + 10 + 15 = 1025
        m_revert->spot_ticks   = 1000;
        m_revert->anchor_ticks = 1040;
        m_revert->pull_shift   = 2;

        // p_call: strike 1015, notional 10 -> at 1030: 150; at 1025: 100
        p_call->notional_lots = 10;
        p_call->strike_ticks  = 1015;

        // p_digi: trigger 1028, payout 25 * 4 = 100 -> at 1030: 100; at 1025: 0
        p_digi->notional_lots  = 4;
        p_digi->trigger_ticks  = 1028;
        p_digi->payout_per_lot = 25;

        PayoffProduct *book[2] = { p_call, p_digi };
        PayoffProductSpan book_span = vspan_from_array(PayoffProductSpan, book);

        drift_portfolio_val  = price_portfolio_step(m_drift, book_span, 5, 10);
        revert_portfolio_val = price_portfolio_step(m_revert, book_span, 5, 10);
    }

    if (drift_portfolio_val != 250 || revert_portfolio_val != 100) {
        return 2;
    }
    if (veriobjc_stack_used(&stack) != 0u) {
        return 3;
    }
    return 0;
}

#ifdef VERIOBJC_EXAMPLE_MAIN
int main(void) {
    return run_model_product_dispatch_belief();
}
#endif
