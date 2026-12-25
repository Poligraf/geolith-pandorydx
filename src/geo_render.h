#ifndef GEO_RENDER_H
#define GEO_RENDER_H

#include <stdint.h>

/* The picture is made from a log of what the 68K did to the video chip. A log
   entry is 32 bits: the upper 16 select what is written, the lower 16 are the
   data. 0x0000-0x87ff: VRAM word, 0xa000-0xbfff: palette entry. */
#define RC_PALETTE  0xa000
#define RC_DYNFIX   0x9000 // To 0x9fff: byte of the 4K selected by RC_DYNBANK
#define RC_DYNBANK  0xc00a
#define RC_LINE     0xc000 // Draw a scanline
#define RC_FRAME    0xc001 // End of the frame
#define RC_PALBANK  0xc002
#define RC_SHADOW   0xc003
#define RC_AACOUNT  0xc004
#define RC_AAOFF    0xc005
#define RC_FIX      0xc006 // LSPC_FIX_*
#define RC_FIXBANK  0xc007 // FIX_BANKSW_*
#define RC_NOSPR    0xc008
#define RC_NOFIX    0xc009

void geo_render_push(uint32_t what, uint32_t data);
void geo_render_publish(void);
void geo_render_dynfix(unsigned addr, unsigned data); // FIX tiles in RAM

/* threaded = 0: lines are drawn as they are logged, into the buffer given to
   geo_lspc_set_buffer. threaded = 1: another thread calls geo_render_frame */
void geo_render_set_threaded(int threaded);
int geo_render_threaded(void);
/* While the emulation is paused and the log is empty: act on entries at once
   (state loading, reset) although the threads exist */
void geo_render_set_direct(int direct);

/* Draws the next frame into out (320 pixels a line, 264 lines), waiting for the
   emulation where needed. out = NULL: keep up with the log without drawing.
   Returns 0 when geo_render_stop was called. */
int geo_render_frame(uint32_t *out);
unsigned geo_render_backlog(void); // Whole frames logged and not drawn yet
void geo_render_stop(int stop);
void geo_render_drain_wait(void); // Emulation side: until the log is empty

void geo_render_set_buffer(uint32_t *ptr);
void geo_render_set_lines(unsigned first, unsigned last);
void geo_render_set_sprlimit(unsigned limit);
void geo_render_set_crom(unsigned mask);
void geo_render_set_luts(const unsigned *normal, const unsigned *shadow);
void geo_render_resync(const uint16_t *vram, const uint16_t *palram);

#endif
