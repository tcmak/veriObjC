#pragma once
#include "veriobjc_runtime.h"

#ifdef __cplusplus
extern "C" {
#endif

// ---------------------------------------------------------------------------
// @vstd-header: <vstd/execution.h>
// @vstd-purpose: Stack-allocated value senders (`vsender_i32`), interrupt-woken async tasks (`vasync_task_def`), and acyclic static task DAG WCET annotations (`VOBJC-MEM-013`, `VOBJC-MEM-022`).
// @vstd-tier: Stable
// @vstd-errors: Tier 1 (total primitives): senders return `struct vsender_i32` values directly; `vasync_task_is_ready` returns `bool` (busy-wait loops on it are rejected by `VOBJC-MEM-022`).
// @vstd-example-begin
// #include <veriobjc_runtime.h>
// #include <vstd/execution.h>
//
// vasync_task_def(IrqSampleTask, int32_t);
//
// static int32_t double_sample(int32_t x) { return x * 2; }
//
// static int32_t run_irq_sender_demo(IrqSampleTask *task) {
//     vasync_task_init(task, 7u);
//     vasync_irq_wake(task, 21);
//     if (!vasync_task_is_ready(task)) {
//         return 0;
//     }
//     return vsender_sync_wait_i32(vsender_then_i32(vsender_just_i32(task->result_val), double_sample));
// }
// @vstd-example-end
// ---------------------------------------------------------------------------

/// Function-pointer signature for pure `int32_t -> int32_t` stack sender continuations (`vsender_then_i32`).
typedef int32_t (*vsender_step_i32_fn)(int32_t);

/// Stack-allocated value sender carrying an `int32_t` payload without heap futures.
struct vsender_i32 {
    int32_t value;
};

/// Wraps an immediate `int32_t` value into a `struct vsender_i32`.
static inline struct vsender_i32 vsender_just_i32(int32_t val) {
    struct vsender_i32 s = { .value = val };
    return s;
}

/// Applies continuation `fn` to `prev.value` (or preserves `prev` when `fn` is `NULL`).
static inline struct vsender_i32 vsender_then_i32(struct vsender_i32 prev, vsender_step_i32_fn fn) {
    if (!fn) {
        return prev;
    }
    struct vsender_i32 next = { .value = fn(prev.value) };
    return next;
}

/// Extracts the completed `int32_t` value from stack sender `s`.
static inline int32_t vsender_sync_wait_i32(struct vsender_i32 s) {
    return s.value;
}

/// Defines a flat interrupt-woken async task container (`VOBJC-MEM-022` bans `while (vasync_task_is_ready(...))` spin rings).
#define vasync_task_def(TaskName, ResultType) \
    typedef struct __attribute__((annotate("objc_vasync_task"), annotate("objc_flat"))) { \
        uint32_t   irq_vector; \
        uint32_t   ready_flag; \
        ResultType result_val; \
    } TaskName

static inline void __vasync_task_init_raw(
    void *task_obj,
    uint32_t *irq_ptr,
    uint32_t *ready_ptr,
    void *result_ptr,
    size_t result_size,
    uint32_t irq_vec
) {
    if (!task_obj) {
        return;
    }
    *irq_ptr = irq_vec;
    __atomic_store_n(ready_ptr, 0u, __ATOMIC_RELAXED);
    uint8_t *dst = (uint8_t *)result_ptr;
    for (size_t i = 0u; i < result_size; ++i) {
        dst[i] = 0u;
    }
}

static inline void __vasync_irq_wake_raw(
    void *task_obj,
    uint32_t *ready_ptr,
    void *result_ptr,
    size_t result_size,
    const void *val_ptr
) {
    if (!task_obj) {
        return;
    }
    uint8_t *dst = (uint8_t *)result_ptr;
    const uint8_t *src = (const uint8_t *)val_ptr;
    for (size_t i = 0u; i < result_size; ++i) {
        dst[i] = src[i];
    }
    __atomic_store_n(ready_ptr, 1u, __ATOMIC_RELEASE);
}

static inline bool __vasync_task_is_ready_raw(const void *task_obj, const uint32_t *ready_ptr) {
    if (!task_obj) {
        return false;
    }
    return __atomic_load_n(ready_ptr, __ATOMIC_ACQUIRE) != 0u;
}

#ifdef __cplusplus
#define __vasync_val_ptr(ElemType, val) (&static_cast<const ElemType &>(val))
#else
#define __vasync_val_ptr(ElemType, val) ((const void *)(const ElemType[1]){ (val) })
#endif

/// Initializes `task_ptr` bound to hardware interrupt vector `irq_vec` with `ready_flag = 0`.
#define vasync_task_init(task_ptr, irq_vec) \
    __vasync_task_init_raw( \
        (task_ptr), \
        (task_ptr) ? &(task_ptr)->irq_vector : (uint32_t *)NULL, \
        (task_ptr) ? &(task_ptr)->ready_flag : (uint32_t *)NULL, \
        (task_ptr) ? (void *)&(task_ptr)->result_val : NULL, \
        sizeof((task_ptr)->result_val), \
        (uint32_t)(irq_vec))

/// Stores `val` into `task_ptr->result_val` and publishes `ready_flag = 1` with release ordering.
#define vasync_irq_wake(task_ptr, val) \
    __vasync_irq_wake_raw( \
        (task_ptr), \
        (task_ptr) ? &(task_ptr)->ready_flag : (uint32_t *)NULL, \
        (task_ptr) ? (void *)&(task_ptr)->result_val : NULL, \
        sizeof((task_ptr)->result_val), \
        __vasync_val_ptr(__typeof__((task_ptr)->result_val), (val)))

/// Performs a single non-spinning acquire check returning `true` when `task_ptr` has been woken (`VOBJC-MEM-022`).
#define vasync_task_is_ready(task_ptr) \
    __vasync_task_is_ready_raw( \
        (task_ptr), \
        (task_ptr) ? &(task_ptr)->ready_flag : (const uint32_t *)NULL)

/// Declares a compile-time static task DAG edge `from_node -> to_node` with `wcet_cycles` (`VOBJC-MEM-013` rejects cycles).
#define vtask_dag_edge(from_node, to_node, wcet_cycles) \
    __veriobjc_dag_edge((from_node), (to_node), (wcet_cycles))

/// Queries the compile-time critical-path WCET computed over all `vtask_dag_edge` declarations in the TU.
#define vtask_dag_critical_path_wcet() \
    __veriobjc_dag_critical_path_wcet()

#ifdef __cplusplus
}
#endif
