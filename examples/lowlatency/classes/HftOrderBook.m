#include "../HftOrderBook.h"

veriObjC(steady_begin);

veriObjC(pure, nolatency)
static inline void hft_oo_accumulate_order_into_tob_(
    const struct hft_book_order *ord,
    struct hft_book_snapshot_v1 *snap
) {
    snap->active_order_count++;
    if (ord->side == HFT_SIDE_BID) {
        if (ord->price_ticks > snap->best_bid_ticks) {
            snap->best_bid_ticks = ord->price_ticks;
            snap->best_bid_lots  = ord->qty_lots;
        } else if (ord->price_ticks == snap->best_bid_ticks) {
            snap->best_bid_lots += ord->qty_lots;
        }
    } else if (ord->side == HFT_SIDE_ASK) {
        if (snap->best_ask_ticks == 0u || ord->price_ticks < snap->best_ask_ticks) {
            snap->best_ask_ticks = ord->price_ticks;
            snap->best_ask_lots  = ord->qty_lots;
        } else if (ord->price_ticks == snap->best_ask_ticks) {
            snap->best_ask_lots += ord->qty_lots;
        }
    }
}

veriObjC(steady_end);

@implementation HftOrderBook

veriObjC(steady_begin);

veriObjC(nolatency)
static inline struct hft_book_order *hft_book_slot_at_(
    HftOrderBook *self,
    uint32_t idx
) {
    return (struct hft_book_order *)vblocklist_at(&self->orders, idx);
}

struct hft_book_slot_cursor {
    struct hft_book_order *ord;
    uint32_t               idx;
    uint32_t               total;
};

#define hft_book_for_each_slot_(book_ptr, cur_var) \
    for (struct hft_book_slot_cursor cur_var = { \
             .ord   = (struct hft_book_order *)NULL, \
             .idx   = 0u, \
             .total = vblocklist_len(&(book_ptr)->orders) }; \
         cur_var.idx < cur_var.total && \
         ((cur_var.ord = hft_book_slot_at_((book_ptr), cur_var.idx)) != (struct hft_book_order *)NULL || true); \
         ++cur_var.idx) \
        if (cur_var.ord != (struct hft_book_order *)NULL)

veriObjC(nolatency)
static inline struct hft_book_order *hft_book_find_active_order_(
    HftOrderBook *self,
    uint64_t order_id
) {
    hft_book_for_each_slot_(self, cur) {
        if (cur.ord->active != 0u && cur.ord->order_id == order_id) {
            return cur.ord;
        }
    }
    return (struct hft_book_order *)NULL;
}

veriObjC(nolatency)
static inline struct hft_book_order *hft_book_find_reclaimable_slot_(
    HftOrderBook *self,
    uint32_t *out_idx
) {
    hft_book_for_each_slot_(self, cur) {
        if (cur.ord->active == 0u) {
            *out_idx = cur.idx;
            return cur.ord;
        }
    }
    *out_idx = vblocklist_len(&self->orders);
    return (struct hft_book_order *)NULL;
}

veriObjC(nolatency)
static inline void hft_book_deactivate_slot_(
    HftOrderBook *self,
    struct hft_book_order *ord
) {
    if (ord->timer_slot != HFT_TIMER_NONE) {
        // Idempotent slot teardown: timer entry may already be inactive after wheel advance.
        (void)vtimer_wheel_cancel(&self->timers, ord->timer_slot);
        ord->timer_slot = HFT_TIMER_NONE;
    }
    ord->active = 0u;
}

veriObjC(nolatency)
static inline void hft_book_slide_idle_timer_horizon_(
    HftOrderBook *self,
    vticks now
) {
    if (!vticks_lt(self->timers.core.now, now)) {
        return;
    }
    for (uint32_t i = 0u; i < HFT_OO_MAX_ORDERS; ++i) {
        if (self->timers.entries[i].active &&
            !vticks_lt(now, self->timers.entries[i].deadline)) {
            return;
        }
    }
    uint32_t dummy[HFT_OO_MAX_ORDERS];
    uint32_t n = 0u;
    // Safe to ignore status: loop above proved `now > timers.core.now` and zero active entries are due.
    (void)vtimer_wheel_advance(&self->timers, now, dummy, HFT_OO_MAX_ORDERS, &n);
}

veriObjC(steady_end);

- (bool)initWithArena:(struct veriobjc_stack *)arena
            startTick:(vticks)start_tick veriObjC(cold) {
    if (!arena || vblocklist_init(&self->orders, arena) != VBLOCKLIST_OK) {
        return false;
    }
    vtimer_wheel_init(&self->timers, start_tick);
    self->backing_arena          = arena;
    self->traded_notional        = 0ULL;
    self->capacity_rejected_adds = 0u;
    self->timer_refused_adds     = 0u;
    self->duplicate_id_adds      = 0u;
    self->unknown_modify_count   = 0u;
    self->unknown_cancel_count   = 0u;
    self->unknown_trade_count    = 0u;
    self->expired_count          = 0u;
    return true;
}

veriObjC(steady_begin);

- (HftBookAddResult)addOrder:(struct hft_ev_add_payload)add
                        side:(uint16_t)side
                          at:(vticks)now veriObjC(nolatency) {
    if (add.order_id == 0ULL || add.price_ticks == 0u || add.qty_lots == 0u ||
        (side != HFT_SIDE_BID && side != HFT_SIDE_ASK)) {
        return vresult_err(HftBookAddResult, HFT_BOOK_ERR_INVALID_ARG);
    }
    if (hft_book_find_active_order_(self, add.order_id) != (struct hft_book_order *)NULL) {
        self->duplicate_id_adds++;
        return vresult_err(HftBookAddResult, HFT_BOOK_ERR_DUPLICATE_ID);
    }

    uint32_t target_idx = 0u;
    struct hft_book_order *reuse_slot = hft_book_find_reclaimable_slot_(self, &target_idx);
    if (reuse_slot) {
        hft_book_deactivate_slot_(self, reuse_slot);
    } else if (target_idx >= HFT_OO_MAX_ORDERS) {
        self->capacity_rejected_adds++;
        return vresult_err(HftBookAddResult, HFT_BOOK_ERR_CAPACITY_FULL);
    }

    // Schedule any requested TTL before committing the slot so the book never holds a timerless order.
    uint32_t tslot = HFT_TIMER_NONE;
    if (add.ttl_ticks > 0ULL) {
        hft_book_slide_idle_timer_horizon_(self, now);
        vdeadline dl = vdeadline_after(now, (vticks){ .raw = add.ttl_ticks });
        if (vtimer_wheel_schedule(&self->timers, target_idx, dl) != VTIMER_OK) {
            self->timer_refused_adds++;
            return vresult_err(HftBookAddResult, HFT_BOOK_ERR_TIMER_REFUSED);
        }
        tslot = target_idx;
    }

    struct hft_book_order *slot = reuse_slot ? reuse_slot : vblocklist_push_slot(&self->orders);
    if (!slot) {
        if (tslot != HFT_TIMER_NONE) {
            // Roll back just-scheduled timer slot on arena exhaustion; tslot is guaranteed valid.
            (void)vtimer_wheel_cancel(&self->timers, tslot);
        }
        return vresult_err(HftBookAddResult, HFT_BOOK_ERR_ARENA_EXHAUST);
    }

    *slot = (struct hft_book_order){
        .order_id    = add.order_id,
        .price_ticks = add.price_ticks,
        .qty_lots    = add.qty_lots,
        .side        = side,
        .active      = 1u,
        .timer_slot  = tslot,
        ._pad        = 0ULL
    };
    return vresult_ok(HftBookAddResult, target_idx);
}

- (HftBookOpResult)modifyOrder:(struct hft_ev_mod_payload)mod veriObjC(nolatency) {
    // Wire decode (`hft_oo_decode_wire_frame`) already rules out `order_id == 0` and `qty_lots == 0`,
    // so reaching either here is an invariant/API error (`HFT_BOOK_ERR_INVALID_ARG`), not a wire rejection.
    if (mod.order_id == 0ULL || mod.qty_lots == 0u) {
        return vresult_err(HftBookOpResult, HFT_BOOK_ERR_INVALID_ARG);
    }
    struct hft_book_order *ord = hft_book_find_active_order_(self, mod.order_id);
    if (!ord) {
        self->unknown_modify_count++;
        return vresult_err(HftBookOpResult, HFT_BOOK_ERR_NOT_FOUND);
    }
    ord->qty_lots = mod.qty_lots;
    if (mod.price_ticks != 0u) {
        ord->price_ticks = mod.price_ticks;
    }
    return vresult_ok(HftBookOpResult, ord->qty_lots);
}

- (HftBookOpResult)cancelOrder:(struct hft_ev_cancel_payload)cancel veriObjC(nolatency) {
    if (cancel.order_id == 0ULL) {
        return vresult_err(HftBookOpResult, HFT_BOOK_ERR_INVALID_ARG);
    }
    struct hft_book_order *ord = hft_book_find_active_order_(self, cancel.order_id);
    if (!ord) {
        self->unknown_cancel_count++;
        return vresult_err(HftBookOpResult, HFT_BOOK_ERR_NOT_FOUND);
    }
    hft_book_deactivate_slot_(self, ord);
    return vresult_ok(HftBookOpResult, 1u);
}

- (HftBookOpResult)tradeOrder:(struct hft_ev_trade_payload)trade veriObjC(nolatency) {
    if (trade.order_id == 0ULL || trade.price_ticks == 0u || trade.qty_lots == 0u) {
        return vresult_err(HftBookOpResult, HFT_BOOK_ERR_INVALID_ARG);
    }
    struct hft_book_order *ord = hft_book_find_active_order_(self, trade.order_id);
    if (!ord) {
        self->unknown_trade_count++;
        return vresult_err(HftBookOpResult, HFT_BOOK_ERR_NOT_FOUND);
    }
    uint32_t fill = (trade.qty_lots < ord->qty_lots) ? trade.qty_lots : ord->qty_lots;
    ord->qty_lots -= fill;
    if (ord->qty_lots == 0u) {
        hft_book_deactivate_slot_(self, ord);
    }
    self->traded_notional += (uint64_t)trade.price_ticks * (uint64_t)fill;
    return vresult_ok(HftBookOpResult, fill);
}

- (HftBookOpResult)expireOrderId:(uint64_t)order_id veriObjC(nolatency) {
    if (order_id == 0ULL) {
        return vresult_err(HftBookOpResult, HFT_BOOK_ERR_INVALID_ARG);
    }
    struct hft_book_order *ord = hft_book_find_active_order_(self, order_id);
    if (!ord) {
        return vresult_err(HftBookOpResult, HFT_BOOK_ERR_NOT_FOUND);
    }
    hft_book_deactivate_slot_(self, ord);
    self->expired_count++;
    return vresult_ok(HftBookOpResult, 1u);
}

// Single wire-rejection vs. invariant-error classifier owned by `HftOrderBook`:
//   - Wire-reachable outcomes (`NOT_FOUND`, `CAPACITY_FULL`, `TIMER_REFUSED`) return `is_ok = true`
//     with `HFT_APPLY_REJECTED` + reason (live and replay share identical deterministic counters).
//   - Non-wire-reachable failures (`INVALID_ARG`, `ARENA_EXHAUST`, unknown tag) return `is_ok = false`.
- (HftBookApplyResult)applyDecodedEvent:(HftDecodedEvent)ev
                                     at:(vticks)now veriObjC(nolatency) {
    struct hft_book_apply_outcome out = {
        .traded_order_id    = 0ULL,
        .traded_price_ticks = 0u,
        .fill_lots          = 0u,
        .status             = HFT_APPLY_APPLIED,
        .rejection          = HFT_REJECT_NONE,
        .book_changed       = 0u,
        ._pad               = 0u
    };
    vmatch(ev) {
        case HFT_EV_ADD_BID:
        case HFT_EV_ADD_ASK: {
            uint16_t side = (ev.tag == HFT_EV_ADD_BID) ? HFT_SIDE_BID : HFT_SIDE_ASK;
            HftBookAddResult add_res = [self addOrder:ev.payload.add side:side at:now];
            if (vresult_is_ok(add_res)) {
                // Satisfy linear vresult consumption (VOBJC-MEM-025); slot index unused here.
                (void)vresult_unwrap_checked(add_res);
                out.book_changed = 1u;
                return (HftBookApplyResult){ .is_ok = true, .value = out, .err = 0u };
            }
            if (add_res.err == HFT_BOOK_ERR_CAPACITY_FULL) {
                out.status    = HFT_APPLY_REJECTED;
                out.rejection = HFT_REJECT_CAPACITY_FULL;
                return (HftBookApplyResult){ .is_ok = true, .value = out, .err = 0u };
            }
            if (add_res.err == HFT_BOOK_ERR_TIMER_REFUSED) {
                out.status    = HFT_APPLY_REJECTED;
                out.rejection = HFT_REJECT_TIMER_REFUSED;
                return (HftBookApplyResult){ .is_ok = true, .value = out, .err = 0u };
            }
            if (add_res.err == HFT_BOOK_ERR_DUPLICATE_ID) {
                out.status    = HFT_APPLY_REJECTED;
                out.rejection = HFT_REJECT_DUPLICATE_ID;
                return (HftBookApplyResult){ .is_ok = true, .value = out, .err = 0u };
            }
            return (HftBookApplyResult){ .is_ok = false, .value = out, .err = add_res.err };
        }
        case HFT_EV_MODIFY_QTY: {
            HftBookOpResult mod_res = [self modifyOrder:ev.payload.mod];
            if (vresult_is_ok(mod_res)) {
                // Satisfy linear vresult consumption (VOBJC-MEM-025); updated qty unused here.
                (void)vresult_unwrap_checked(mod_res);
                out.book_changed = 1u;
                return (HftBookApplyResult){ .is_ok = true, .value = out, .err = 0u };
            }
            if (mod_res.err == HFT_BOOK_ERR_NOT_FOUND) {
                out.status    = HFT_APPLY_REJECTED;
                out.rejection = HFT_REJECT_UNKNOWN_MODIFY;
                return (HftBookApplyResult){ .is_ok = true, .value = out, .err = 0u };
            }
            return (HftBookApplyResult){ .is_ok = false, .value = out, .err = mod_res.err };
        }
        case HFT_EV_CANCEL: {
            HftBookOpResult can_res = [self cancelOrder:ev.payload.cancel];
            if (vresult_is_ok(can_res)) {
                // Satisfy linear vresult consumption (VOBJC-MEM-025); cancel sentinel unused here.
                (void)vresult_unwrap_checked(can_res);
                out.book_changed = 1u;
                return (HftBookApplyResult){ .is_ok = true, .value = out, .err = 0u };
            }
            if (can_res.err == HFT_BOOK_ERR_NOT_FOUND) {
                out.status    = HFT_APPLY_REJECTED;
                out.rejection = HFT_REJECT_UNKNOWN_CANCEL;
                return (HftBookApplyResult){ .is_ok = true, .value = out, .err = 0u };
            }
            return (HftBookApplyResult){ .is_ok = false, .value = out, .err = can_res.err };
        }
        case HFT_EV_TRADE: {
            HftBookOpResult tr = [self tradeOrder:ev.payload.trade];
            if (vresult_is_ok(tr)) {
                out.traded_order_id    = ev.payload.trade.order_id;
                out.traded_price_ticks = ev.payload.trade.price_ticks;
                out.fill_lots          = vresult_unwrap_checked(tr);
                out.book_changed       = 1u;
                return (HftBookApplyResult){ .is_ok = true, .value = out, .err = 0u };
            }
            if (tr.err == HFT_BOOK_ERR_NOT_FOUND) {
                out.status    = HFT_APPLY_REJECTED;
                out.rejection = HFT_REJECT_UNKNOWN_TRADE;
                return (HftBookApplyResult){ .is_ok = true, .value = out, .err = 0u };
            }
            return (HftBookApplyResult){ .is_ok = false, .value = out, .err = tr.err };
        }
    }
    return (HftBookApplyResult){ .is_ok = false, .value = out, .err = HFT_BOOK_ERR_INVALID_ARG };
}

- (uint32_t)rejectedAddCount veriObjC(pure, nolatency) {
    return self->capacity_rejected_adds + self->timer_refused_adds + self->duplicate_id_adds;
}

- (uint32_t)capacityRejectedAddCount veriObjC(pure, nolatency) {
    return self->capacity_rejected_adds;
}

- (uint32_t)timerRefusedAddCount veriObjC(pure, nolatency) {
    return self->timer_refused_adds;
}

- (uint32_t)duplicateIdAddCount veriObjC(pure, nolatency) {
    return self->duplicate_id_adds;
}

- (uint32_t)unknownModifyCount veriObjC(pure, nolatency) {
    return self->unknown_modify_count;
}

- (uint32_t)unknownCancelCount veriObjC(pure, nolatency) {
    return self->unknown_cancel_count;
}

- (uint32_t)unknownTradeCount veriObjC(pure, nolatency) {
    return self->unknown_trade_count;
}

- (uint32_t)slotCountUsed veriObjC(nolatency) {
    return vblocklist_len(&self->orders);
}

- (bool)pollExpiredAt:(vticks)now
          outOrderIds:(uint64_t *)out_ids
           maxExpired:(uint32_t)cap
             outCount:(uint32_t *)out_expired veriObjC(nolatency) {
    if (!out_ids || !out_expired || cap == 0u) {
        return false;
    }
    *out_expired = 0u;
    uint32_t max_n = (cap <= HFT_OO_TIMER_POLL_BUDGET) ? cap : HFT_OO_TIMER_POLL_BUDGET;
    uint64_t due_deadlines[HFT_OO_TIMER_POLL_BUDGET];
    uint32_t due_count = 0u;

    // Pure query: inspect due active order timers without mutating `orders` or `timers`.
    hft_book_for_each_slot_(self, cur) {
        if (due_count >= max_n) {
            break;
        }
        if (cur.ord->active == 0u || cur.ord->timer_slot >= HFT_OO_MAX_ORDERS) {
            continue;
        }
        const struct vtimer_entry *ent = &self->timers.entries[cur.ord->timer_slot];
        if (!ent->active || vticks_lt(now, ent->deadline)) {
            continue;
        }
        uint32_t pos = due_count;
        while (pos > 0u && ent->deadline.raw < due_deadlines[pos - 1u]) {
            due_deadlines[pos] = due_deadlines[pos - 1u];
            out_ids[pos]       = out_ids[pos - 1u];
            --pos;
        }
        due_deadlines[pos] = ent->deadline.raw;
        out_ids[pos]       = cur.ord->order_id;
        due_count++;
    }
    *out_expired = due_count;
    return true;
}

- (bool)readOrderSlotAt:(uint32_t)idx
               outOrder:(struct hft_book_order *)out_order veriObjC(nolatency) {
    if (!out_order || idx >= vblocklist_len(&self->orders)) {
        return false;
    }
    const struct hft_book_order *ord =
        (const struct hft_book_order *)vblocklist_at(&self->orders, idx);
    if (!ord) {
        return false;
    }
    *out_order = *ord;
    return true;
}

- (bool)computeSnapshot:(struct hft_book_snapshot_v1 *)out_snap veriObjC(nolatency) {
    if (!out_snap) {
        return false;
    }
    *out_snap = (struct hft_book_snapshot_v1){
        .traded_notional = self->traded_notional,
        .expired_count   = self->expired_count
    };

    hft_book_for_each_slot_(self, cur) {
        if (cur.ord->active != 0u && cur.ord->qty_lots != 0u) {
            hft_oo_accumulate_order_into_tob_(cur.ord, out_snap);
        }
    }
    return true;
}

- (bool)buildPersistedState:(struct hft_oo_persisted_state *)out_state veriObjC(nolatency) {
    if (!out_state) {
        return false;
    }
    uint32_t total = vblocklist_len(&self->orders);
    if (total > HFT_OO_MAX_ORDERS) {
        return false;
    }
    __builtin_memset(out_state, 0, sizeof(*out_state));
    if (![self computeSnapshot:&out_state->summary]) {
        return false;
    }
    out_state->allocated_slots        = total;
    out_state->capacity_rejected_adds = self->capacity_rejected_adds;
    out_state->timer_refused_adds     = self->timer_refused_adds;
    out_state->duplicate_id_adds      = self->duplicate_id_adds;
    out_state->unknown_modify_count   = self->unknown_modify_count;
    out_state->unknown_cancel_count   = self->unknown_cancel_count;
    out_state->unknown_trade_count    = self->unknown_trade_count;
    hft_book_for_each_slot_(self, cur) {
        out_state->slots[cur.idx] = (struct hft_oo_order_slot){
            .order_id    = cur.ord->order_id,
            .price_ticks = cur.ord->price_ticks,
            .qty_lots    = cur.ord->qty_lots,
            .side        = cur.ord->side,
            .active      = cur.ord->active,
            ._pad        = 0u
        };
    }
    return true;
}

veriObjC(steady_end);

// Offline replay-only restore: timers remain disarmed (`HFT_TIMER_NONE`) because
// checkpoint replay consumes recorded `HFT_JSRC_TIMER_EXPIRE` entries from the journal.
- (bool)restoreFromPersistedState:(const struct hft_oo_persisted_state *)state
                           atTick:(vticks)tick veriObjC(cold) {
    if (!state || !self->backing_arena || state->allocated_slots > HFT_OO_MAX_ORDERS) {
        return false;
    }
    if (![self initWithArena:self->backing_arena startTick:tick]) {
        return false;
    }
    self->traded_notional        = state->summary.traded_notional;
    self->expired_count          = state->summary.expired_count;
    self->capacity_rejected_adds = state->capacity_rejected_adds;
    self->timer_refused_adds     = state->timer_refused_adds;
    self->duplicate_id_adds      = state->duplicate_id_adds;
    self->unknown_modify_count   = state->unknown_modify_count;
    self->unknown_cancel_count   = state->unknown_cancel_count;
    self->unknown_trade_count    = state->unknown_trade_count;

    for (uint32_t i = 0u; i < state->allocated_slots; ++i) {
        struct hft_book_order *slot = vblocklist_push_slot(&self->orders);
        if (!slot) {
            return false;
        }
        *slot = (struct hft_book_order){
            .order_id    = state->slots[i].order_id,
            .price_ticks = state->slots[i].price_ticks,
            .qty_lots    = state->slots[i].qty_lots,
            .side        = state->slots[i].side,
            .active      = state->slots[i].active,
            .timer_slot  = HFT_TIMER_NONE,
            ._pad        = 0ULL
        };
    }
    return true;
}

- (bool)restoreRawOrderSlot:(struct hft_book_order)ord
             tradedNotional:(uint64_t)notional
               expiredCount:(uint16_t)expired veriObjC(cold) {
    struct hft_book_order *slot = vblocklist_push_slot(&self->orders);
    if (!slot) {
        return false;
    }
    *slot                 = ord;
    slot->timer_slot      = HFT_TIMER_NONE;
    self->traded_notional = notional;
    self->expired_count   = expired;
    return true;
}

#undef hft_book_for_each_slot_

@end
