#include "../HftOrderBook.h"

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

@implementation HftOrderBook

veriObjC(nolatency)
static inline struct hft_book_order *hft_book_find_active_order_(
    HftOrderBook *self,
    uint64_t order_id
) {
    uint32_t total = vblocklist_len(&self->orders);
    for (uint32_t i = 0u; i < total; ++i) {
        struct hft_book_order *ord = (struct hft_book_order *)vblocklist_at(&self->orders, i);
        if (ord && ord->active != 0u && ord->order_id == order_id) {
            return ord;
        }
    }
    return (struct hft_book_order *)NULL;
}

veriObjC(nolatency)
static inline struct hft_book_order *hft_book_find_reclaimable_slot_(
    HftOrderBook *self,
    uint32_t *out_idx
) {
    uint32_t total = vblocklist_len(&self->orders);
    for (uint32_t i = 0u; i < total; ++i) {
        struct hft_book_order *cand = (struct hft_book_order *)vblocklist_at(&self->orders, i);
        if (cand && cand->active == 0u) {
            *out_idx = i;
            return cand;
        }
    }
    *out_idx = total;
    return (struct hft_book_order *)NULL;
}

veriObjC(nolatency)
static inline void hft_book_deactivate_slot_(
    HftOrderBook *self,
    struct hft_book_order *ord
) {
    if (ord->timer_slot != HFT_TIMER_NONE) {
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
    (void)vtimer_wheel_advance(&self->timers, now, dummy, HFT_OO_MAX_ORDERS, &n);
}

- (bool)initWithArena:(struct veriobjc_stack *)arena
            startTick:(vticks)start_tick veriObjC(cold) {
    if (!arena || vblocklist_init(&self->orders, arena) != VBLOCKLIST_OK) {
        return false;
    }
    vtimer_wheel_init(&self->timers, start_tick);
    self->backing_arena        = arena;
    self->traded_notional      = 0ULL;
    self->rejected_adds        = 0u;
    self->unknown_modify_count = 0u;
    self->unknown_cancel_count = 0u;
    self->expired_count        = 0u;
    return true;
}

- (HftBookAddResult)addOrder:(struct hft_ev_add_payload)add
                        side:(uint16_t)side
                          at:(vticks)now veriObjC(nolatency) {
    if (add.order_id == 0ULL || add.price_ticks == 0u || add.qty_lots == 0u ||
        (side != HFT_SIDE_BID && side != HFT_SIDE_ASK)) {
        return vresult_err(HftBookAddResult, HFT_BOOK_ERR_INVALID_ARG);
    }

    uint32_t target_idx = 0u;
    struct hft_book_order *reuse_slot = hft_book_find_reclaimable_slot_(self, &target_idx);
    if (reuse_slot) {
        hft_book_deactivate_slot_(self, reuse_slot);
    } else if (target_idx >= HFT_OO_MAX_ORDERS) {
        self->rejected_adds++;
        return vresult_err(HftBookAddResult, HFT_BOOK_ERR_CAPACITY_FULL);
    }

    // Schedule any requested TTL before committing the slot so the book never holds a timerless order.
    uint32_t tslot = HFT_TIMER_NONE;
    if (add.ttl_ticks > 0ULL) {
        hft_book_slide_idle_timer_horizon_(self, now);
        vdeadline dl = vdeadline_after(now, (vticks){ .raw = add.ttl_ticks });
        if (vtimer_wheel_schedule(&self->timers, target_idx, dl) != VTIMER_OK) {
            self->rejected_adds++;
            return vresult_err(HftBookAddResult, HFT_BOOK_ERR_TIMER_REFUSED);
        }
        tslot = target_idx;
    }

    struct hft_book_order *slot = reuse_slot ? reuse_slot : vblocklist_push_slot(&self->orders);
    if (!slot) {
        if (tslot != HFT_TIMER_NONE) {
            (void)vtimer_wheel_cancel(&self->timers, tslot);
        }
        self->rejected_adds++;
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
    struct hft_book_order *ord = hft_book_find_active_order_(self, cancel.order_id);
    if (!ord) {
        self->unknown_cancel_count++;
        return vresult_err(HftBookOpResult, HFT_BOOK_ERR_NOT_FOUND);
    }
    hft_book_deactivate_slot_(self, ord);
    return vresult_ok(HftBookOpResult, 1u);
}

- (HftBookOpResult)tradeOrder:(struct hft_ev_mod_payload)trade veriObjC(nolatency) {
    struct hft_book_order *ord = hft_book_find_active_order_(self, trade.order_id);
    if (!ord) {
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
    struct hft_book_order *ord = hft_book_find_active_order_(self, order_id);
    if (!ord) {
        return vresult_err(HftBookOpResult, HFT_BOOK_ERR_NOT_FOUND);
    }
    hft_book_deactivate_slot_(self, ord);
    self->expired_count++;
    return vresult_ok(HftBookOpResult, 1u);
}

- (HftBookApplyResult)applyDecodedEvent:(HftDecodedEvent)ev
                                     at:(vticks)now veriObjC(nolatency) {
    struct hft_book_apply_outcome out = { 0ULL, 0u, 0u, 0u, 0u };
    vmatch(ev) {
        case HFT_EV_ADD_BID:
        case HFT_EV_ADD_ASK: {
            uint16_t side = (ev.tag == HFT_EV_ADD_BID) ? HFT_SIDE_BID : HFT_SIDE_ASK;
            HftBookAddResult add_res = [self addOrder:ev.payload.add side:side at:now];
            if (vresult_is_ok(add_res)) {
                (void)vresult_unwrap_checked(add_res);
                out.book_changed = 1u;
                return (HftBookApplyResult){ .is_ok = true, .value = out, .err = 0u };
            }
            return (HftBookApplyResult){ .is_ok = false, .value = out, .err = add_res.err };
        }
        case HFT_EV_MODIFY_QTY: {
            HftBookOpResult mod_res = [self modifyOrder:ev.payload.mod];
            if (vresult_is_ok(mod_res)) {
                (void)vresult_unwrap_checked(mod_res);
                out.book_changed = 1u;
            }
            return (HftBookApplyResult){ .is_ok = true, .value = out, .err = 0u };
        }
        case HFT_EV_CANCEL: {
            HftBookOpResult can_res = [self cancelOrder:ev.payload.cancel];
            if (vresult_is_ok(can_res)) {
                (void)vresult_unwrap_checked(can_res);
                out.book_changed = 1u;
            }
            return (HftBookApplyResult){ .is_ok = true, .value = out, .err = 0u };
        }
        case HFT_EV_TRADE: {
            HftBookOpResult tr = [self tradeOrder:ev.payload.mod];
            if (vresult_is_ok(tr)) {
                out.traded_order_id    = ev.payload.mod.order_id;
                out.traded_price_ticks = ev.payload.mod.price_ticks;
                out.fill_lots          = vresult_unwrap_checked(tr);
                out.book_changed       = 1u;
            }
            return (HftBookApplyResult){ .is_ok = true, .value = out, .err = 0u };
        }
    }
    return (HftBookApplyResult){ .is_ok = false, .value = out, .err = HFT_BOOK_ERR_INVALID_ARG };
}

- (uint32_t)rejectedAddCount veriObjC(pure, nolatency) {
    return self->rejected_adds;
}

- (uint32_t)unknownModifyCount veriObjC(pure, nolatency) {
    return self->unknown_modify_count;
}

- (uint32_t)unknownCancelCount veriObjC(pure, nolatency) {
    return self->unknown_cancel_count;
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
    uint32_t total = vblocklist_len(&self->orders);
    for (uint32_t i = 0u; i < total && due_count < max_n; ++i) {
        const struct hft_book_order *ord =
            (const struct hft_book_order *)vblocklist_at(&self->orders, i);
        if (!ord || ord->active == 0u || ord->timer_slot >= HFT_OO_MAX_ORDERS) {
            continue;
        }
        const struct vtimer_entry *ent = &self->timers.entries[ord->timer_slot];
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
        out_ids[pos]       = ord->order_id;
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

    uint32_t total = vblocklist_len(&self->orders);
    for (uint32_t i = 0u; i < total; ++i) {
        const struct hft_book_order *ord =
            (const struct hft_book_order *)vblocklist_at(&self->orders, i);
        if (ord && ord->active != 0u && ord->qty_lots != 0u) {
            hft_oo_accumulate_order_into_tob_(ord, out_snap);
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
    out_state->allocated_slots      = total;
    out_state->rejected_adds        = self->rejected_adds;
    out_state->unknown_modify_count = self->unknown_modify_count;
    out_state->unknown_cancel_count = self->unknown_cancel_count;
    for (uint32_t i = 0u; i < total; ++i) {
        const struct hft_book_order *ord =
            (const struct hft_book_order *)vblocklist_at(&self->orders, i);
        if (ord) {
            out_state->slots[i] = (struct hft_oo_order_slot){
                .order_id    = ord->order_id,
                .price_ticks = ord->price_ticks,
                .qty_lots    = ord->qty_lots,
                .side        = ord->side,
                .active      = ord->active,
                ._pad        = 0u
            };
        }
    }
    return true;
}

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
    self->traded_notional      = state->summary.traded_notional;
    self->expired_count        = state->summary.expired_count;
    self->rejected_adds        = state->rejected_adds;
    self->unknown_modify_count = state->unknown_modify_count;
    self->unknown_cancel_count = state->unknown_cancel_count;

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

@end
