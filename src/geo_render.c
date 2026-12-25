/* Draws the picture for GEO_FAST builds. Pixel for pixel the same as the
   drawing code in geo_lspc.c, whose comments describe the hardware. */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

#include "geo.h"
#include "geo_lspc.h"
#include "geo_m68k.h"
#include "geo_render.h"
#include "geo_ring.h"

#define RING_SIZE   65536
#define RING_MASK   (RING_SIZE - 1)
#define LB_PAD      16
#define LB_SIZE     (LB_PAD + LSPC_WIDTH + LB_PAD)

static uint32_t ring[RING_SIZE] __attribute__((aligned(64)));
static geo_gate_t published;    // Entries written, as seen by the reader
static geo_gate_t consumed;     // Entries read
static geo_gate_t frames_in;    // Frames completely logged
static uint32_t wpos;           // Writer's own position
static uint32_t rpos;           // Reader's own position
static uint32_t rlimit;         // Writer: may write below this position
static uint32_t frames_out;
static int threaded = 0;
static int direct = 0;
static int stopping = 0;

// The renderer's own copy of the video chip's state
static uint16_t vram[0x8800] __attribute__((aligned(64)));
static uint32_t pal[2][SIZE_8K] __attribute__((aligned(64)));
static uint32_t *palette = pal[0];
static unsigned palbase, aa_counter, aa_disable, nospr, nofix;
static unsigned fixsel, fixbank;
static const uint8_t *fixdata;
static uint8_t dynfix[SIZE_128K];
static unsigned dynbank, dynbank_w;
static uint32_t *vbuf;
static unsigned line_first = LSPC_LINE_BORDER_TOP;
static unsigned line_last = LSPC_LINE_BORDER_BOTTOM;
static unsigned sprlimit = 96;
static uint32_t crommask;
static uint8_t lutn[64], luts[64];

static uint16_t linebuf[2][LB_SIZE] __attribute__((aligned(16)));
static unsigned lbactive;

// Sprites with a height, in drawing order; chained ones share a group
typedef struct { uint16_t num, x; uint16_t hshrink; } spr_t;
typedef struct { uint16_t ypos, rows, first, count; uint8_t size, vshrink; } grp_t;
static spr_t spr[382];
static grp_t grp[382];
static unsigned ngrp;
static unsigned sprdirty = 1;

// Which of a tile's 16 pixels are kept at each width, packed to the left
static uint8_t shrink_tbl[16][16] __attribute__((aligned(16)));

static void shrink_init(void) {
    static const uint16_t keep[16] = { // Bit n: pixel n is kept
        0x0100, 0x0110, 0x1110, 0x1114, 0x5114, 0x5154, 0x5554, 0x5555,
        0x5755, 0x575d, 0xd75d, 0xd7dd, 0xf7dd, 0xf7df, 0xffdf, 0xffff
    };
    for (unsigned s = 0; s < 16; ++s) {
        unsigned n = 0;
        memset(shrink_tbl[s], 0xff, 16); // 0xff: transparent
        for (unsigned p = 0; p < 16; ++p)
            if (keep[s] & (1 << p))
                shrink_tbl[s][n++] = p;
    }
}

static inline void palconv(unsigned i, unsigned data) {
    unsigned d = data >> 15;
    unsigned r = ((data >> 6) & 0x3c) | ((data >> 13) & 0x02) | d;
    unsigned g = ((data >> 2) & 0x3c) | ((data >> 12) & 0x02) | d;
    unsigned b = ((data << 2) & 0x3c) | ((data >> 11) & 0x02) | d;
    pal[0][i] = 0xff000000 | (lutn[r] << 16) | (lutn[g] << 8) | lutn[b];
    pal[1][i] = 0xff000000 | (luts[r] << 16) | (luts[g] << 8) | luts[b];
}

static void sprites_sort(void) {
    const uint16_t *scb2 = vram + 0x8000, *scb3 = vram + 0x8200;
    const uint16_t *scb4 = vram + 0x8400;
    unsigned x = 0, h = 0x0f, n = 0, size = 0;
    grp_t *g = NULL;

    ngrp = 0;
    for (unsigned i = 1; i < 382; ++i) {
        unsigned y = scb3[i];
        if (y & 0x40) {
            x += h + 1;
        }
        else {
            x = scb4[i] >> 7;
            size = y & 0x3f;
            g = NULL;
        }
        h = (scb2[i] >> 8) & 0x0f;
        if (!size)
            continue;
        if (!g) {
            g = &grp[ngrp++];
            g->ypos = y >> 7;
            g->size = size;
            g->rows = size << 4;
            g->vshrink = scb2[i] & 0xff;
            g->first = n;
            g->count = 0;
        }
        spr[n].num = i;
        spr[n].x = x & 0x1ff;
        spr[n].hshrink = h;
        ++n;
        ++g->count;
    }
    sprdirty = 0;
}

// The 8 bytes of a tile row: the left and the right 8 pixels, as displayed
static inline void draw_row(uint16_t *dst, uint32_t left, uint32_t right,
    unsigned hflip, unsigned hshrink, unsigned poffset) {
#ifdef __ARM_NEON
    static const uint8_t bits[2][8] = {
        { 0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80 },
        { 0x80, 0x40, 0x20, 0x10, 0x08, 0x04, 0x02, 0x01 }
    };
    uint8x8_t m = vld1_u8(bits[hflip]);
    uint8x16_t mask = vcombine_u8(m, m);
    uint8x8_t b = vcreate_u8(((uint64_t)right << 32) | left);
    uint8x16_t p0 = vcombine_u8(vdup_lane_u8(b, 0), vdup_lane_u8(b, 4));
    uint8x16_t p1 = vcombine_u8(vdup_lane_u8(b, 2), vdup_lane_u8(b, 6));
    uint8x16_t p2 = vcombine_u8(vdup_lane_u8(b, 1), vdup_lane_u8(b, 5));
    uint8x16_t p3 = vcombine_u8(vdup_lane_u8(b, 3), vdup_lane_u8(b, 7));
    // Each vtst gives all ones where the bit is set; insert them top down
    uint8x16_t pix = vshrq_n_u8(vtstq_u8(p3, mask), 7);
    pix = vsliq_n_u8(vshrq_n_u8(vtstq_u8(p2, mask), 7), pix, 1);
    pix = vsliq_n_u8(vshrq_n_u8(vtstq_u8(p1, mask), 7), pix, 1);
    pix = vsliq_n_u8(vshrq_n_u8(vtstq_u8(p0, mask), 7), pix, 1);
    if (hshrink != 15) {
        uint8x8x2_t t = { { vget_low_u8(pix), vget_high_u8(pix) } };
        uint8x16_t s = vld1q_u8(shrink_tbl[hshrink]);
        pix = vcombine_u8(vtbl2_u8(t, vget_low_u8(s)),
            vtbl2_u8(t, vget_high_u8(s)));
    }
    uint16x8_t po = vdupq_n_u16(poffset);
    uint16x8_t lo = vmovl_u8(vget_low_u8(pix));
    uint16x8_t hi = vmovl_u8(vget_high_u8(pix));
    uint16x8_t zero = vdupq_n_u16(0);
    uint16x8_t d0 = vld1q_u16(dst), d1 = vld1q_u16(dst + 8);
    vst1q_u16(dst, vbslq_u16(vceqq_u16(lo, zero), d0, vorrq_u16(lo, po)));
    vst1q_u16(dst + 8, vbslq_u16(vceqq_u16(hi, zero), d1, vorrq_u16(hi, po)));
#else
    for (unsigned n = 0; n < 16; ++n) {
        unsigned p = shrink_tbl[hshrink][n];
        if (p > 15)
            break;
        uint32_t v = (p < 8 ? left : right) >> ((p & 7) ^ (hflip ? 7 : 0));
        unsigned pix = (v & 1) | ((v >> 15) & 2) | ((v >> 6) & 4) |
            ((v >> 21) & 8);
        if (pix)
            dst[n] = poffset | pix;
    }
#endif
}

static inline uint32_t rd32(const uint8_t *p) {
    uint32_t v;
    memcpy(&v, p, 4);
    return v;
}

// Reorder a CD tile row [1, 0, 3, 2] to a cartridge one [0, 2, 1, 3]
static inline uint32_t cd_order(uint32_t v) {
    return ((v >> 8) & 0xff) | ((v >> 16) & 0xff00) | ((v & 0xff) << 16) |
        ((v << 8) & 0xff000000);
}

static void sprites_line(unsigned line, uint16_t *lb) {
    const romdata_t *rom = geo_romdata_ptr();
    const unsigned cd = ngsys.cdmode;
    const uint8_t *crom = rom->c;
    const uint32_t csz = rom->csz;
    unsigned left = sprlimit; // Sprites this line can still hold

    if (sprdirty)
        sprites_sort();

    for (const grp_t *g = grp, *ge = grp + ngrp; g != ge; ++g) {
        unsigned srow = (line + g->ypos) & 0x1ff;
        if (srow >= g->rows)
            continue;

        unsigned invert = srow > 0xff;
        unsigned zrow = srow & 0xff;
        if (invert)
            zrow ^= 0xff;
        if (g->size == 33) {
            unsigned period = (g->vshrink + 1) << 1;
            zrow = zrow % period;
            if (zrow > g->vshrink) {
                zrow = period - 1 - zrow;
                invert ^= 1;
            }
        }
        srow = rom->l0[(g->vshrink << 8) + zrow];
        if (invert)
            srow ^= 0x1ff;

        const unsigned tword = (srow >> 3) & 0x3e;
        const unsigned row = srow & 0x0f;
        const spr_t *s = spr + g->first, *se = s + g->count;
        unsigned last = g->count > left;
        if (last)
            se = s + left;
        left -= se - s;

        for (; s != se; ++s) {
            // Left of the screen a sprite wraps around from 512
            int x = s->x;
            if (x >= LSPC_WIDTH) {
                if (x <= 512 - 16)
                    continue;
                x -= 512;
            }

            const uint16_t *map = vram + (s->num << 6) + tword;
            unsigned attr = map[1];
            uint32_t tnum = (map[0] | ((attr & 0x00f0) << 12)) & crommask;
            if (!aa_disable) {
                if (attr & 0x08)
                    tnum = (tnum & ~0x07) | aa_counter;
                else if (attr & 0x04)
                    tnum = (tnum & ~0x03) | (aa_counter & 0x03);
            }
            uint32_t toffset = tnum << 7;
            if (GEO_UNLIKELY(toffset >= csz))
                toffset %= csz;

            const uint8_t *t =
                crom + toffset + (((attr & 0x02) ? 0x0f - row : row) << 2);
            uint32_t a = rd32(t + 64), b = rd32(t);
            if (!(a | b))
                continue;
            if (cd) {
                a = cd_order(a);
                b = cd_order(b);
            }
            unsigned hflip = attr & 0x01;
            draw_row(lb + LB_PAD + x, hflip ? b : a, hflip ? a : b, hflip,
                s->hshrink, ((attr >> 4) & 0x0ff0) + palbase);
        }
        if (last)
            return;
    }
}

static inline void fix_tile(uint32_t *out, const uint8_t *t, unsigned row,
    const uint32_t *p) {
    unsigned a = t[0x10 + row], b = t[0x18 + row];
    unsigned c = t[0x00 + row], d = t[0x08 + row];
    if (!(a | b | c | d))
        return;
    if (a & 0x0f) out[0] = p[a & 0x0f];
    if (a >> 4)   out[1] = p[a >> 4];
    if (b & 0x0f) out[2] = p[b & 0x0f];
    if (b >> 4)   out[3] = p[b >> 4];
    if (c & 0x0f) out[4] = p[c & 0x0f];
    if (c >> 4)   out[5] = p[c >> 4];
    if (d & 0x0f) out[6] = p[d & 0x0f];
    if (d >> 4)   out[7] = p[d >> 4];
}

static void fix_line(unsigned scanline, uint32_t *out) {
    const unsigned line = scanline - LSPC_LINE_BORDER_TOP;
    const unsigned trow = line >> 3, row = line & 0x07;
    const uint16_t *map = vram + 0x7000 + trow;
    const uint32_t *p = palette + palbase;

    // The board's own text never uses bank switching
    unsigned type = fixsel == LSPC_FIX_CART ? fixbank : FIX_BANKSW_NONE;
    unsigned bank = 0;
    if (type == FIX_BANKSW_LINE) {
        unsigned offsets[34], k = 0, y = 0;
        while (y < 32) {
            if (vram[0x7500 + k] == 0x0200 &&
                (vram[0x7580 + k] & 0xff00) == 0xff00) {
                bank = (~vram[0x7580 + k] & 0x03) * SIZE_4K;
                offsets[y++] = bank;
            }
            offsets[y++] = bank;
            k += 2;
        }
        bank = offsets[(trow - 2) & 0x1f];
    }

    for (unsigned x = 0; x < LSPC_FIXTILES_H; ++x) {
        unsigned entry = map[x << 5];
        if (type == FIX_BANKSW_TILE)
            bank = (~(vram[0x7500 + ((trow - 1) & 0x1f) + 32 * (x / 6)] >>
                (5 - (x % 6)) * 2) & 0x03) * SIZE_4K;
        fix_tile(out + (x << 3), fixdata + (((entry & 0x0fff) + bank) << 5),
            row, p + ((entry >> 8) & 0xf0));
    }
}

static void draw_line(unsigned scanline) {
    if (!vbuf)
        return;
    if (scanline >= line_first && scanline < line_last) {
        uint32_t *out = vbuf + scanline * LSPC_WIDTH;
        uint16_t *lb = linebuf[lbactive] + LB_PAD;
        // Entry 0 of palette 0 is never drawn: it stands for the backdrop
        uint32_t *p = palette;
        p[0] = p[palbase + 4095];
        for (unsigned x = 0; x < LSPC_WIDTH; x += 4) {
            uint32_t a = p[lb[x]], b = p[lb[x + 1]];
            uint32_t c = p[lb[x + 2]], d = p[lb[x + 3]];
            out[x] = a; out[x + 1] = b; out[x + 2] = c; out[x + 3] = d;
        }
        memset(linebuf[lbactive], 0, sizeof(linebuf[0]));
    }

    if (scanline + 2 >= line_first && scanline < line_last && !nospr) {
        // With fewer lines shown, what the last two draw would stay in the
        // buffers and turn up in the next frame's first two
        if (scanline + 2 < line_last || line_last >= LSPC_LINE_BORDER_BOTTOM)
            sprites_line(scanline - LSPC_LINE_BUFSTART, linebuf[lbactive]);
        lbactive ^= 1;
    }

    if (scanline >= line_first && scanline < line_last && !nofix)
        fix_line(scanline, vbuf + scanline * LSPC_WIDTH);
}

static void fix_select(void) {
    const romdata_t *rom = geo_romdata_ptr();
    fixdata = fixsel == LSPC_FIX_BOARD ? rom->sfix :
        rom->s == geo_m68k_dynfix_ptr() ? dynfix : rom->s;
}

// Handle one log entry; returns 1 at the end of a frame
static inline int entry(uint32_t e) {
    unsigned what = e >> 16, data = e & 0xffff;
    if (GEO_LIKELY(what < 0x8800)) {
        vram[what] = data;
        if (what >= 0x8000)
            sprdirty = 1;
        return 0;
    }
    if (what < RC_PALETTE) {
        dynfix[dynbank | (what & 0xfff)] = data;
        return 0;
    }
    if (what < RC_LINE) {
        palconv(what & 0x1fff, data);
        return 0;
    }
    switch (what) {
        case RC_LINE: draw_line(data); break;
        case RC_FRAME: return 1;
        case RC_PALBANK: palbase = data * SIZE_4K; break;
        case RC_SHADOW: palette = pal[data ? 1 : 0]; break;
        case RC_AACOUNT: aa_counter = data; break;
        case RC_AAOFF: aa_disable = data; break;
        case RC_FIX: fixsel = data; fix_select(); break;
        case RC_FIXBANK: fixbank = data; break;
        case RC_NOSPR: nospr = data; break;
        case RC_NOFIX: nofix = data; break;
        case RC_DYNBANK: dynbank = data << 12; break;
    }
    return 0;
}

void geo_render_publish(void) {
    if (threaded)
        geo_gate_set(&published, wpos);
}

void geo_render_push(uint32_t what, uint32_t data) {
    uint32_t e = (what << 16) | (data & 0xffff);
    if (!threaded || direct) {
        entry(e);
        return;
    }
    if (GEO_UNLIKELY(wpos == rlimit)) {
        geo_gate_set(&published, wpos);
        uint32_t c = geo_gate_get(&consumed);
        while (c + RING_SIZE == wpos)
            c = geo_gate_wait(&consumed, c, 0);
        rlimit = c + RING_SIZE;
    }
    ring[wpos++ & RING_MASK] = e;
    if (what == RC_FRAME) {
        geo_gate_set(&frames_in, frames_in.val + 1);
        geo_gate_set(&published, wpos);
    }
    else if (what == RC_LINE && !(data & 15)) {
        geo_gate_set(&published, wpos);
    }
}

void geo_render_dynfix(unsigned addr, unsigned data) {
    if (dynbank_w != addr >> 12) {
        dynbank_w = addr >> 12;
        geo_render_push(RC_DYNBANK, dynbank_w);
    }
    geo_render_push(RC_DYNFIX | (addr & 0xfff), data);
}

int geo_render_frame(uint32_t *out) {
    uint32_t avail = geo_gate_get(&published);
    vbuf = out;
    for (;;) {
        while (rpos == avail) {
            geo_gate_set(&consumed, rpos);
            if (__atomic_load_n(&stopping, __ATOMIC_ACQUIRE))
                return 0;
            avail = geo_gate_wait(&published, avail, 0);
            if (__atomic_load_n(&stopping, __ATOMIC_ACQUIRE) == 2)
                return 0;
        }
        uint32_t end = avail - rpos > 1024 ? rpos + 1024 : avail;
        while (rpos != end) {
            if (entry(ring[rpos++ & RING_MASK])) {
                ++frames_out;
                geo_gate_set(&consumed, rpos);
                return 1;
            }
        }
        geo_gate_set(&consumed, rpos);
    }
}

unsigned geo_render_backlog(void) {
    return geo_gate_get(&frames_in) - frames_out;
}

/* Lets a reader that waits for more leave. The position is moved by a harmless
   entry, so that the waiting side sees a change. */
void geo_render_stop(int stop) {
    __atomic_store_n(&stopping, stop, __ATOMIC_RELEASE);
    if (stop && threaded) {
        geo_render_push(RC_AACOUNT, aa_counter);
        geo_render_publish();
    }
}

void geo_render_drain_wait(void) {
    if (!threaded)
        return;
    geo_render_publish();
    uint32_t c = geo_gate_get(&consumed);
    while (c != wpos)
        c = geo_gate_wait(&consumed, c, 0);
}

void geo_render_set_threaded(int t) {
    threaded = t;
    wpos = rpos = 0;
    published.val = consumed.val = frames_in.val = frames_out = 0;
    rlimit = RING_SIZE;
    stopping = 0;
}

void geo_render_set_direct(int d) { direct = d; }
int geo_render_threaded(void) { return threaded; }
void geo_render_set_buffer(uint32_t *ptr) { vbuf = ptr; }
void geo_render_set_sprlimit(unsigned limit) { sprlimit = limit; }
void geo_render_set_crom(unsigned mask) { crommask = mask; }

void geo_render_set_lines(unsigned first, unsigned last) {
    line_first = first;
    line_last = last;
    memset(linebuf, 0, sizeof(linebuf));
}

void geo_render_set_luts(const unsigned *normal, const unsigned *shadow) {
    for (unsigned i = 0; i < 64; ++i) {
        lutn[i] = normal[i];
        luts[i] = shadow[i];
    }
}

// Only while the log is empty and nobody draws
void geo_render_resync(const uint16_t *v, const uint16_t *p) {
    if (!shrink_tbl[15][15])
        shrink_init();
    memcpy(vram, v, sizeof(vram));
    for (unsigned i = 0; i < SIZE_8K; ++i)
        palconv(i, p[i]);
    fix_select();
    sprdirty = 1;
}
