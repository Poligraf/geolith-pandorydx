/* 68K memory access for GEO_FAST builds: one table lookup for plain memory,
   the functions of geo_m68k.c for everything else. Included by m68kcpu.h. */
#ifndef GEO_M68K_FAST_H
#define GEO_M68K_FAST_H

#include <stdint.h>

/* For each 64K page: host address of the page minus the page's own 68K
   address, or 0 where a function has to handle the access. Cartridge
   mode only: in CD mode all entries stay 0. */
extern uintptr_t geo_m68k_rmap[256];
extern uintptr_t geo_m68k_wmap[256];

extern unsigned (*geo_m68k_read_8_fn)(unsigned);
extern unsigned (*geo_m68k_read_16_fn)(unsigned);
extern void (*geo_m68k_write_8_fn)(unsigned, unsigned);
extern void (*geo_m68k_write_16_fn)(unsigned, unsigned);

typedef uint16_t __attribute__((may_alias, aligned(1))) geo_u16;
typedef uint32_t __attribute__((may_alias, aligned(1))) geo_u32;

#define GEO_HIT(x) __builtin_expect((x) != 0, 1)

static inline unsigned geo_m68k_rd8(unsigned a) {
    uintptr_t p = geo_m68k_rmap[a >> 16];
    return GEO_HIT(p) ? *(uint8_t*)(p + a) : geo_m68k_read_8_fn(a);
}

static inline unsigned geo_m68k_rd16(unsigned a) {
    uintptr_t p = geo_m68k_rmap[a >> 16];
    return GEO_HIT(p) ? __builtin_bswap16(*(geo_u16*)(p + a)) :
        geo_m68k_read_16_fn(a);
}

static inline unsigned geo_m68k_rd32(unsigned a) {
    uintptr_t p = geo_m68k_rmap[a >> 16];
    if (GEO_HIT(p) && (a & 0xffff) <= 0xfffc)
        return __builtin_bswap32(*(geo_u32*)(p + a));
    unsigned hi = geo_m68k_rd16(a);
    // Past the last address upstream finds nothing: leave that to its function
    return (hi << 16) | (a + 2 > 0xffffff ? geo_m68k_read_16_fn(a + 2) :
        geo_m68k_rd16(a + 2));
}

static inline void geo_m68k_wr8(unsigned a, unsigned v) {
    uintptr_t p = geo_m68k_wmap[a >> 16];
    if (GEO_HIT(p))
        *(uint8_t*)(p + a) = v;
    else
        geo_m68k_write_8_fn(a, v);
}

static inline void geo_m68k_wr16(unsigned a, unsigned v) {
    uintptr_t p = geo_m68k_wmap[a >> 16];
    if (GEO_HIT(p))
        *(geo_u16*)(p + a) = __builtin_bswap16(v);
    else
        geo_m68k_write_16_fn(a, v);
}

static inline void geo_m68k_wr32(unsigned a, unsigned v) {
    uintptr_t p = geo_m68k_wmap[a >> 16];
    if (GEO_HIT(p) && (a & 0xffff) <= 0xfffc) {
        *(geo_u32*)(p + a) = __builtin_bswap32(v);
        return;
    }
    geo_m68k_wr16(a, v >> 16);
    geo_m68k_wr16((a + 2) & 0xffffff, v & 0xffff);
}

#define m68k_read_memory_8   geo_m68k_rd8
#define m68k_read_memory_16  geo_m68k_rd16
#define m68k_read_memory_32  geo_m68k_rd32
#define m68k_write_memory_8  geo_m68k_wr8
#define m68k_write_memory_16 geo_m68k_wr16
#define m68k_write_memory_32 geo_m68k_wr32

// Cycles left when the current instruction began
extern int geo_m68k_instr_start;
extern int m68ki_initial_cycles;

// Run instructions until "cycles" have passed (or one instruction more)
void m68k_run_batch(int cycles);

// Wait states upstream adds to its counter for an access; only STOP sees them
int geo_m68k_waits(unsigned address, int write);
int geo_m68k_is_cd(void);

#endif
