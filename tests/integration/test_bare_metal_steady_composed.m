// test_bare_metal_steady_composed.m — Task 7d.5 Bare-Metal End-to-End Harness
// Compiled and linked with:
//   -ffreestanding -nostdlibinc -mno-sse -nostdlib -static -Wl,-e,_start
// Excludes /usr/include and host/include completely, links against libveriobjc_rt.a
// and the freestanding steady-path examples, and executes directly via _start.

#include "veriobjc_runtime.h"
#include <rt/dispatch.h>
#include <sys0/boot.h>
#include <sys0/mem.h>
#include <sys0/mmu.h>
#include <sys0/time.h>
#include <hw/loopback.h>
#include <vstd/channel.h>
#include <vstd/io.h>
#include <vstd/journal.h>
#include <vstd/runloop.h>
#include <vstd/timer.h>

// --- Freestanding ISO C memory intrinsics routed to <sys0/mem.h> ------------

void *memcpy(void *dst, const void *src, size_t n) {
    return sys0_memcpy(dst, src, n);
}

void *memset(void *dst, int c, size_t n) {
    return sys0_memset(dst, c, n);
}

int memcmp(const void *s1, const void *s2, size_t n) {
    return sys0_memcmp(s1, s2, n);
}

void *memmove(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    if (!d || !s || d == s || n == 0u) {
        return dst;
    }
    if (d < s) {
        for (size_t i = 0u; i < n; ++i) {
            d[i] = s[i];
        }
    } else {
        for (size_t i = n; i > 0u; --i) {
            d[i - 1u] = s[i - 1u];
        }
    }
    return dst;
}

// --- External steady-path example entrypoints linked into the same ELF ------

extern int kernel_process_dma_batch(void *dma_window, size_t window_size);
extern uint64_t sys0_freestanding_self_test(void *dma_page, uint64_t phys_addr);
extern int checkpoint_and_verify_order_book(void *scratch_arena, size_t arena_size);
extern int32_t hello_uart_baremetal_entry(void);
extern int32_t run_io_loopback_demo(void);
extern vtimer_status_t run_timer_wheel_demo(void);
extern vrunloop_status_t run_runloop_example_demo(void);
extern vjournal_status_t run_journal_example_demo(void);

// --- Composed @sealed hierarchy + 7a.1..7a.5 steady pipeline ----------------

__attribute__((objc_root_class, objc_sealed))
@interface BareMetalOrderRule
- (uint32_t)scoreLots:(uint32_t)lots;
@end

__attribute__((objc_final))
@interface BareMetalPassiveRule : BareMetalOrderRule {
@public
    uint32_t bonus;
}
@end

__attribute__((objc_final))
@interface BareMetalAggressiveRule : BareMetalOrderRule {
@public
    uint32_t penalty;
}
@end

@implementation BareMetalOrderRule
- (uint32_t)scoreLots:(uint32_t)lots {
    return lots;
}
@end

@implementation BareMetalPassiveRule
- (uint32_t)scoreLots:(uint32_t)lots {
    return lots + self->bonus;
}
@end

@implementation BareMetalAggressiveRule
- (uint32_t)scoreLots:(uint32_t)lots {
    return (lots > self->penalty) ? (lots - self->penalty) : 0u;
}
@end

struct __attribute__((annotate("objc_flat"))) bm_order_msg {
    uint32_t lots;
    uint32_t is_passive;
};

vspsc_channel_def(BmOrderChan, struct bm_order_msg, 8);
vdma_ring_def(BmOutboundRing, 16, 8);
vtimer_wheel_def(BmTimerWheel, 4, 2, 8);
vjournal_def(BmJournal, 8);
vrunloop_def(BmRunloop, 2, 4);

struct bm_steady_state {
    BmOrderChan    in_chan;
    BmOutboundRing out_ring;
    BmTimerWheel   timers;
    BmJournal      journal;
    varena_cap     arena_cap;
    uint32_t       scored_sum;
    uint32_t       timers_fired;
};

veriobjc_nolatency
static uint32_t bm_score_with_rule(BareMetalOrderRule *rule, uint32_t lots) {
    return [rule scoreLots:lots];
}

veriobjc_nolatency
static uint32_t bm_eval_order(varena_cap cap, struct bm_order_msg msg) {
    struct veriobjc_stack scratch;
    if (!sys0_arena_cap_bind_stack(cap, &scratch)) {
        return 0u;
    }
    VERIOBJC_SCOPED_STACK(&scratch);

    if (msg.is_passive != 0u) {
        BareMetalPassiveRule *p = veriobjc_alloc_sealed(BareMetalPassiveRule, &scratch);
        if (!p) {
            return 0u;
        }
        p->bonus = 10u;
        return bm_score_with_rule(p, msg.lots);
    }

    BareMetalAggressiveRule *a = veriobjc_alloc_sealed(BareMetalAggressiveRule, &scratch);
    if (!a) {
        return 0u;
    }
    a->penalty = 3u;
    return bm_score_with_rule(a, msg.lots);
}

veriobjc_nolatency
static uint32_t bm_poll_orders(void *ctx, vticks now, uint32_t budget) {
    struct bm_steady_state *st = (struct bm_steady_state *)ctx;
    struct bm_order_msg batch[4];
    uint32_t drained = 0u;
    if (vrunloop_drain_spsc(&st->in_chan, batch, budget, &drained) != VRUNLOOP_OK) {
        return 0u;
    }
    for (uint32_t i = 0u; i < drained; ++i) {
        uint32_t score = bm_eval_order(st->arena_cap, batch[i]);
        st->scored_sum += score;
        uint8_t frame[4] = {
            (uint8_t)(score & 0xFFu),
            (uint8_t)((score >> 8u) & 0xFFu),
            0xBEu,
            0xEFu
        };
        if (vjournal_submit_dma(&st->journal, now, 1u, &st->out_ring, frame, 4u) != VJOURNAL_OK) {
            return 0u;
        }
    }
    return drained;
}

veriobjc_nolatency
static uint32_t bm_poll_timers(void *ctx, vticks now, uint32_t budget) {
    struct bm_steady_state *st = (struct bm_steady_state *)ctx;
    uint32_t expired[4];
    uint32_t fired = 0u;
    if (vrunloop_poll_timers(&st->timers, now, expired, budget, &fired) != VRUNLOOP_OK) {
        return 0u;
    }
    st->timers_fired += fired;
    return fired;
}

static uint8_t g_bm_dma_page[4096] __attribute__((aligned(4096)));
static uint8_t g_bm_arena_buf[2048] __attribute__((aligned(64)));
static uint8_t g_bm_journal_wire[1024] __attribute__((aligned(16)));

veriobjc_cold veriobjc_effect_io
static int run_composed_bare_metal_suite(void) {
    // 1. Verify runtime ABI anchor from libveriobjc_rt.a
    if (veriobjc_rt_abi_version != 1u) {
        return 10;
    }

    // 2. Execute linked freestanding C & ObjC steady-path examples
    if (kernel_process_dma_batch(g_bm_dma_page, sizeof(g_bm_dma_page)) != 0) {
        return 11;
    }
    if (sys0_freestanding_self_test(g_bm_dma_page, 0x100000ULL) == 0ULL) {
        return 12;
    }
    if (checkpoint_and_verify_order_book(g_bm_dma_page, sizeof(g_bm_dma_page)) != 0) {
        return 13;
    }
    if (hello_uart_baremetal_entry() != 0) {
        return 14;
    }
    if (run_io_loopback_demo() != 50) {
        return 15;
    }
    if (run_timer_wheel_demo() != VTIMER_OK) {
        return 16;
    }
    if (run_runloop_example_demo() != VRUNLOOP_OK) {
        return 17;
    }
    if (run_journal_example_demo() != VJOURNAL_OK) {
        return 18;
    }

    // 3. Boot calibration (7a.1) + sealed capability reservation (7a.2)
    struct sys0_clock_cal cal;
    if (!sys0_clock_cal_init(&cal, 2000000000ULL, (vticks){ .raw = 0ULL })) {
        return 20;
    }
    if (sys0_ticks_to_ns(&cal, (vticks){ .raw = 200ULL }).raw != 100ULL) {
        return 21;
    }

    vcore_set cores = sys0_boot_reserve_cores(0x03ULL, 0u);
    varena_cap arena = sys0_boot_reserve_arena(
        g_bm_arena_buf, sizeof(g_bm_arena_buf), SYS0_ARENA_FLAG_PINNED
    );
    vmap_cap map_cap = sys0_boot_map_from_arena(
        arena, SYS0_MAP_FLAG_READ | SYS0_MAP_FLAG_WRITE | SYS0_MAP_FLAG_PINNED
    );
    if (!sys0_core_set_is_valid(cores) ||
        !sys0_arena_cap_is_valid(arena) ||
        !sys0_map_cap_is_valid(map_cap)) {
        return 22;
    }

    // 4. Composed @sealed + vtimer_wheel + vrunloop + vjournal steady execution
    static struct bm_steady_state st;
    vspsc_channel_init(&st.in_chan);
    vdma_ring_init(&st.out_ring);
    vtimer_wheel_init(&st.timers, (vticks){ .raw = 0ULL });
    vjournal_init(&st.journal, (vticks){ .raw = 0ULL });
    st.arena_cap = arena;
    st.scored_sum = 0u;
    st.timers_fired = 0u;

    BmRunloop loop;
    vrunloop_init(&loop, (vticks){ .raw = 0ULL });
    if (vrunloop_register(&loop, bm_poll_orders, &st, 4u, NULL) != VRUNLOOP_OK) {
        return 23;
    }
    if (vrunloop_register(&loop, bm_poll_timers, &st, 4u, NULL) != VRUNLOOP_OK) {
        return 24;
    }

    struct bm_order_msg m1 = { .lots = 20u, .is_passive = 1u }; // score = 30
    struct bm_order_msg m2 = { .lots = 15u, .is_passive = 0u }; // score = 12
    (void)vspsc_channel_send(&st.in_chan, m1);
    (void)vspsc_channel_send(&st.in_chan, m2);

    vdeadline dl = vdeadline_after((vticks){ .raw = 0ULL }, (vticks){ .raw = 12ULL });
    if (vtimer_wheel_schedule(&st.timers, 0u, dl) != VTIMER_OK) {
        return 25;
    }

    struct vrunloop_step_result tr;
    if (vrunloop_step(&loop, (vticks){ .raw = 12ULL }, &tr) != VRUNLOOP_OK) {
        return 26;
    }
    if (st.scored_sum != 42u || st.timers_fired != 1u || tr.total_work != 3u) {
        return 27;
    }

    size_t written = 0u;
    if (vjournal_to_bytes(&st.journal, g_bm_journal_wire, sizeof(g_bm_journal_wire), &written) != VJOURNAL_OK) {
        return 28;
    }
    uint32_t verified_records = 0u;
    uint32_t verified_hash = 0u;
    if (vjournal_validate_bytes(g_bm_journal_wire, written, &verified_records, &verified_hash) != VJOURNAL_OK ||
        verified_records != 2u) {
        return 29;
    }

    return 0;
}

veriobjc_cold veriobjc_effect_io
int bare_metal_main(void) {
    return run_composed_bare_metal_suite();
}

// --- Architecture-specific freestanding ELF _start entrypoint ---------------

#if defined(__x86_64__)
__asm__(
    ".global _start\n"
    "_start:\n"
    "    xorl %ebp, %ebp\n"
    "    andq $-16, %rsp\n"
    "    call bare_metal_main\n"
    "    movl %eax, %edi\n"
    "    movl $60, %eax\n"
    "    syscall\n"
    "    ud2\n"
);
#elif defined(__aarch64__)
__asm__(
    ".global _start\n"
    "_start:\n"
    "    bl bare_metal_main\n"
    "    mov x8, #93\n"
    "    svc #0\n"
    "    brk #1\n"
);
#else
void _start(void) {
    (void)bare_metal_main();
    for (;;) {}
}
#endif
