/* One writer, one reader queues between the emulation, sound and picture threads (GEO_FAST builds).
   A sleeping side is woken with a futex; nothing here depends on SDL. */
#ifndef GEO_RING_H
#define GEO_RING_H

#include <limits.h>
#include <linux/futex.h>
#include <stdint.h>
#include <sys/syscall.h>
#include <unistd.h>

#define GEO_LIKELY(x)   __builtin_expect(!!(x), 1)
#define GEO_UNLIKELY(x) __builtin_expect(!!(x), 0)

/* A counter that one thread raises and another waits for */
typedef struct geo_gate_s {
    uint32_t val;
    uint32_t sleepers;
} __attribute__((aligned(64))) geo_gate_t;

static inline uint32_t geo_gate_get(geo_gate_t *g) {
    return __atomic_load_n(&g->val, __ATOMIC_ACQUIRE);
}

static inline void geo_gate_set(geo_gate_t *g, uint32_t v) {
    __atomic_store_n(&g->val, v, __ATOMIC_SEQ_CST);
    if (GEO_UNLIKELY(__atomic_load_n(&g->sleepers, __ATOMIC_SEQ_CST)))
        syscall(SYS_futex, &g->val, FUTEX_WAKE_PRIVATE, INT_MAX, NULL, NULL, 0);
}

// Wait until the counter differs from "old"; returns the new value
static inline uint32_t geo_gate_wait(geo_gate_t *g, uint32_t old, unsigned spins) {
    uint32_t v;
    while (spins--) {
        if ((v = geo_gate_get(g)) != old)
            return v;
#if defined(__arm__)
        __asm__ volatile("yield");
#endif
    }
    __atomic_fetch_add(&g->sleepers, 1, __ATOMIC_SEQ_CST);
    while ((v = __atomic_load_n(&g->val, __ATOMIC_SEQ_CST)) == old)
        syscall(SYS_futex, &g->val, FUTEX_WAIT_PRIVATE, old, NULL, NULL, 0);
    __atomic_fetch_sub(&g->sleepers, 1, __ATOMIC_SEQ_CST);
    return v;
}

#endif
