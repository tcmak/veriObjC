#include "veriobjc_runtime.h"

veriObjC(flat)
typedef struct {
    uint64_t sequence_num;
    int64_t  limit_price;
    uint32_t shares;
    uint16_t symbol_id;
    uint16_t side;
} ExecutionReport;

__attribute__((objc_root_class))
veriObjC(sealed, final)
@interface ExecutionRouter {
@private
    uint32_t router_node_id;
    uint32_t forwarded_count;
}
- (void)initWithNodeId:(uint32_t)node_id;
- (uint32_t)forwardedCount;
- (bool)forwardReport:(ExecutionReport)report toChannel:(struct veriobjc_channel *)ch;
@end

@implementation ExecutionRouter
- (void)initWithNodeId:(uint32_t)node_id {
    self->router_node_id  = node_id;
    self->forwarded_count = 0u;
}

- (uint32_t)forwardedCount {
    return self->forwarded_count;
}

- (bool)forwardReport:(ExecutionReport)report toChannel:(struct veriobjc_channel *)ch {
    if (!ch) {
        return false;
    }
    if (!veriobjc_channel_send(ch, &report, sizeof(ExecutionReport))) {
        return false;
    }
    self->forwarded_count += 1u;
    return true;
}
@end

bool run_linear_channel_step(
    struct veriobjc_stack *stack,
    ExecutionRouter *router,
    struct veriobjc_channel *tx_channel,
    ExecutionReport *out_received
) {
    if (!stack || !router || !tx_channel || !out_received) {
        return false;
    }
    [router initWithNodeId:1u];

    {
        VERIOBJC_SCOPED_STACK(stack);
        ExecutionReport *staged = (ExecutionReport *)veriobjc_stack_alloc(stack, sizeof(ExecutionReport));
        if (!staged) {
            return false;
        }
        staged->sequence_num = 42u;
        staged->limit_price  = 125000;
        staged->shares       = 500u;
        staged->symbol_id    = 7u;
        staged->side         = 1u;

        ExecutionReport owned_report = *staged;
        bool sent = [router forwardReport:veriobjc_move(owned_report) toChannel:tx_channel];
        if (!sent) {
            return false;
        }
    }

    return veriobjc_channel_recv(tx_channel, out_received, sizeof(ExecutionReport));
}
