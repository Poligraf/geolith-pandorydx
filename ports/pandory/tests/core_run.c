/* Runs a game without a window and writes one line per frame: checksums of the picture, the sound and (every
   60 frames) the whole machine state. The same file is compiled against the untouched core and against ours;
   the two outputs must be equal.
     core_run <neogeo.zip> <game.neo> <frames> <seed> [system 1=MVS 2=UNI] [region] [ppm frame] [ppm file] */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <miniz.h>
#include "geo.h"
#include "geo_lspc.h"
#include "geo_mixer.h"
#include "geo_neo.h"
#include "geo_rtc.h"

static uint32_t vbuf[320 * 264];
static int16_t abuf[8192];
static uint32_t acrc, asamps;
#ifdef CORE_RUN_THREADS
/* Sound and picture on threads of their own, as the port runs them, free to
   lag behind; only the machine state waits for the sound */
#include <pthread.h>
#include "geo_render.h"
static uint32_t *t_v, *t_a, *t_n, *t_s;
static int t_vf, t_af;
static void *render_main(void *a) {
    int frames = *(int*)a;
    while (t_vf < frames && geo_render_frame(vbuf))
        t_v[t_vf++] = (uint32_t)mz_crc32(0, (unsigned char*)(vbuf + 320 * 16), 320 * 224 * 4);
    return 0;
}
static void *sound_main(void *a) { (void)a; geo_sound_thread(); return 0; }
#endif
static unsigned joy[2] = { 0xff, 0xff }, stat_a = 0x07, stat_b = 0x0f;

static void logcb(int lv, const char *f, ...) {
    if (lv < GEO_LOG_WRN) return;
    va_list a; va_start(a, f); vfprintf(stderr, f, a); va_end(a);
}
static unsigned in_joy(unsigned p) { return joy[p]; }
static unsigned in_a(void) { return stat_a | 0x18; }
static unsigned in_b(void) { return stat_b; }
static unsigned in_sys(void) { return 0xc0; }
static unsigned in_dip(void) { return 0xff; }
static int in_time(int64_t *t) { *t = 946782245; return 1; }
static void audio(size_t n) {
    acrc = (uint32_t)mz_crc32(acrc, (const unsigned char*)abuf, n * 2);
    asamps += n;
#ifdef CORE_RUN_THREADS
    t_a[t_af] = acrc; t_n[t_af++] = asamps;
#endif
}

static uint32_t rs;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs; }

/* A credit and Start now and then, directions held for a while, buttons tapped */
static void inputs(int f) {
    int p = f % 600;
    stat_a = (p >= 200 && p < 206) ? 0x06 : (p >= 220 && p < 226) ? 0x05 : 0x07;
    stat_b = (p >= 260 && p < 268) ? 0x0e : (p >= 280 && p < 288) ? 0x0b : 0x0f;
    if (f % 8 == 0)
        for (int i = 0; i < 2; ++i) {
            uint32_t r = rnd();
            unsigned v = 0;
            if (r & 1) v |= (r & 2) ? 0x08 : 0x04;
            if ((r & 0x0c) == 0) v |= (r & 0x10) ? 1 : 2;
            v |= (r >> 8) & (r >> 12) & 0xf0;
            joy[i] = 0xff & ~v;
        }
}

int main(int argc, char **argv) {
    if (argc < 5) return 2;
    int frames = atoi(argv[3]);
    rs = 2463534242u + (uint32_t)atoi(argv[4]) * 7919u;
    geo_log_set_callback(logcb);
    geo_set_region(argc > 6 ? atoi(argv[6]) : REGION_US);
    geo_set_system(argc > 5 ? atoi(argv[5]) : SYSTEM_MVS);
    geo_set_adpcm_wrap(1);
    if (getenv("CORE_RUN_OC")) geo_set_div68k(0); /* the 68000 at 24 MHz */
    geo_mixer_set_rate(48000);
#ifdef GEO_FAST
    if (getenv("CORE_RUN_YMRATE")) geo_mixer_set_ymrate(atoi(getenv("CORE_RUN_YMRATE"))); /* 55555: as the port does */
#endif
    geo_mixer_init();
    geo_lspc_set_palette(0);
    geo_rtc_set_callback(in_time);
    geo_init();
    if (!geo_bios_load_file(argv[1])) return 3;

    FILE *fp = fopen(argv[2], "rb");
    if (!fp) return 4;
    fseek(fp, 0, SEEK_END); long sz = ftell(fp); rewind(fp);
    uint8_t *rom = malloc(sz + 65536);
    if (!rom || fread(rom, 1, sz, fp) != (size_t)sz) return 5;
    fclose(fp);
    if (!geo_neo_load(rom, sz)) return 6;

    geo_input_set_callback(0, in_joy); geo_input_set_callback(1, in_joy);
    geo_input_sys_set_callback(0, in_a); geo_input_sys_set_callback(1, in_b);
    geo_input_sys_set_callback(2, in_sys); geo_input_sys_set_callback(3, in_dip);
    geo_input_sys_set_callback(4, in_sys);
    geo_lspc_set_buffer(vbuf);
    geo_mixer_set_buffer(abuf);
    geo_mixer_set_callback(audio);
    geo_reset(1);

    int ppm = argc > 8 ? atoi(argv[7]) : -1;
    struct timespec a, b;
    clock_gettime(CLOCK_MONOTONIC, &a);
#ifdef CORE_RUN_THREADS
    pthread_t tr, ts;
    t_v = calloc(frames, 4); t_a = calloc(frames, 4); t_n = calloc(frames, 4); t_s = calloc(frames, 4);
    geo_render_set_lines(16, 240); /* as the port does */
    geo_render_set_threaded(1); geo_sound_set_threaded(1);
    pthread_create(&tr, 0, render_main, &frames); pthread_create(&ts, 0, sound_main, 0);
    for (int f = 0; f < frames; ++f) {
        inputs(f);
        geo_exec();
        if (f % 60 == 59) t_s[f] = (uint32_t)mz_crc32(0, geo_state_save_raw(), geo_state_size());
    }
    geo_state_save_raw(); /* waits for the sound of the last frames; stopping drops what is still queued */
    pthread_join(tr, 0); geo_sound_stop(); pthread_join(ts, 0);
    for (int f = 0; f < frames; ++f) {
        printf("%d v%08x a%08x/%u", f, t_v[f], t_a[f], t_n[f]);
        if (f % 60 == 59) printf(" s%08x", t_s[f]);
        putchar('\n');
    }
    frames = -frames;
#endif
    for (int f = 0; f < frames; ++f) {
        inputs(f);
        geo_exec();
#ifdef CORE_RUN_FINISH
        CORE_RUN_FINISH;
#endif
        printf("%d v%08lx a%08x/%u", f, (unsigned long)mz_crc32(0, (unsigned char*)(vbuf + 320 * 16), 320 * 224 * 4),
            acrc, asamps);
        if (f % 60 == 59)
            printf(" s%08lx", (unsigned long)mz_crc32(0, geo_state_save_raw(), geo_state_size()));
        putchar('\n');
        if (f == ppm) {
            FILE *o = fopen(argv[8], "wb");
            fprintf(o, "P6\n320 224\n255\n");
            for (int i = 320 * 16; i < 320 * 240; ++i) {
                uint8_t c[3] = { vbuf[i] >> 16, vbuf[i] >> 8, vbuf[i] };
                fwrite(c, 1, 3, o);
            }
            fclose(o);
        }
    }
    if (getenv("CORE_RUN_STATE") && frames > 0) { /* a state taken now, 90 frames, back, the same 90 frames again */
        uint8_t *s = malloc(geo_state_size());
        uint32_t keep = rs, crc[2] = { 0, 0 }, end[2];
        memcpy(s, geo_state_save_raw(), geo_state_size());
        for (int k = 0; k < 2; ++k) {
            if (k) { rs = keep; geo_state_load_raw(s); }
            for (int f = 0; f < 90; ++f) {
                inputs(f);
                geo_exec();
                crc[k] = (uint32_t)mz_crc32(crc[k], (unsigned char*)(vbuf + 320 * 16), 320 * 224 * 4);
            }
            end[k] = (uint32_t)mz_crc32(0, geo_state_save_raw(), geo_state_size());
        }
        printf("state: pictures %08x %08x, end %08x %08x: %s\n", crc[0], crc[1], end[0], end[1],
            crc[0] == crc[1] && end[0] == end[1] ? "same" : "DIFFERENT");
    }
    clock_gettime(CLOCK_MONOTONIC, &b);
    fprintf(stderr, "%s: %d frames, %.3f ms a frame\n", argv[2], abs(frames),
        ((b.tv_sec - a.tv_sec) * 1e3 + (b.tv_nsec - a.tv_nsec) / 1e6) / abs(frames));
    return 0;
}
