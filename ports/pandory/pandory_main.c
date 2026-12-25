/* Geolith on the Pandory DX: SDL2 front end.
   Threads: this one (events, drawing, display), the 68000 with the video chip's registers (emu_main), the Z80 with the
   sound chip (sound_main), SDL's audio callback. See README.md. */
#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <SDL.h>

#include "geo.h"
#include "geo_lspc.h"
#include "geo_m68k.h"
#include "geo_mixer.h"
#include "geo_neo.h"
#include "geo_render.h"
#include "geo_rtc.h"

#include "pandory_font.h"
#include "pandory_input.h"
#include "pandory_ring.h"
#include "pandory_scale.h"

#define PIC_W LSPC_WIDTH_VISIBLE  /* 304: the outer 8 pixels each side were hidden on the real screen */
#define PIC_H LSPC_HEIGHT_VISIBLE /* 224 */
#define PIC_X 8
#define PIC_Y 16
#define RATE 48000
#define FILL 2300 /* samples kept waiting: 48 ms */

#ifndef SDL_PIXELFORMAT_XRGB8888
#define SDL_PIXELFORMAT_XRGB8888 SDL_PIXELFORMAT_RGB888
#endif

static double now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}
static double cpu_ms(clockid_t c) {
    struct timespec t;
    return clock_gettime(c, &t) ? 0 : t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

/* ---- settings --------------------------------------------------------------------------------------------------- */
static struct { int scale, frameskip, system, region, slot, ball; } cfg = { SCALE_AUTO, 1, SYSTEM_MVS, REGION_US, 0, 25 };
static const char *scale_names[] = { "automatic", "whole pixels", "4:3", "full screen" };
static const char *system_names[] = { "AES (console)", "MVS (arcade)", "Universe BIOS" };
static const char *region_names[] = { "USA", "Japan", "Asia", "Europe" };
static int scale_env = -1, skip_env = -1, profile = 0;

static void cfg_load(void) {
    char l[128];
    int v;
    FILE *f = fopen("geolith.cfg", "r");
    if (!f) return;
    while (fgets(l, sizeof l, f)) {
        if (sscanf(l, "scale=%d", &v) == 1 && v >= 0 && v < SCALE_MODES) cfg.scale = v;
        if (sscanf(l, "frameskip=%d", &v) == 1) cfg.frameskip = !!v;
        if (sscanf(l, "system=%d", &v) == 1 && v >= SYSTEM_AES && v <= SYSTEM_UNI) cfg.system = v;
        if (sscanf(l, "region=%d", &v) == 1 && v >= 0 && v <= 3) cfg.region = v;
        if (sscanf(l, "slot=%d", &v) == 1 && v >= 0 && v <= 9) cfg.slot = v;
        if (sscanf(l, "trackball=%d", &v) == 1 && v >= 5 && v <= 200) cfg.ball = v;
    }
    fclose(f);
}
static void cfg_save(void) {
    FILE *f = fopen("geolith.cfg.new", "w");
    if (!f) return;
    fprintf(f, "scale=%d\nframeskip=%d\nsystem=%d\nregion=%d\nslot=%d\ntrackball=%d\n", cfg.scale, cfg.frameskip, cfg.system,
        cfg.region, cfg.slot, cfg.ball);
    if (!fclose(f)) rename("geolith.cfg.new", "geolith.cfg");
}

/* ---- display ---------------------------------------------------------------------------------------------------- */
static SDL_Window *win;
static SDL_Renderer *ren;
static SDL_Texture *tex;
static int out_w, out_h, tex_linear = -1;
static place_t place;
static uint32_t frame[LSPC_WIDTH * LSPC_SCANLINES]; /* the machine's picture, as geo_render draws it */
static uint32_t screen[PIC_W * PIC_H];              /* menu and lists */
static double t_upload, t_present;

static void display_place(void) {
    int linear;
    place = scale_place(scale_env >= 0 ? scale_env : cfg.scale, out_w, out_h, PIC_W, PIC_H);
    linear = !place.n;
    if (linear != tex_linear) { /* SDL 2.0.7 fixes the filter when the texture is made */
        if (tex) SDL_DestroyTexture(tex);
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, linear ? "1" : "0");
        tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, PIC_W, PIC_H);
        if (!tex) fprintf(stderr, "display: no texture (%s)\n", SDL_GetError());
        tex_linear = linear;
    }
    if (place.n) fprintf(stderr, "display: %dx%d, game %dx%d, integer %dx (%dx%d)\n", out_w, out_h, PIC_W, PIC_H, place.n,
        place.w, place.h);
    else fprintf(stderr, "display: %dx%d, game %dx%d, fit %.2fx%.2f (%dx%d)%s\n", out_w, out_h, PIC_W, PIC_H,
        (double)place.w / PIC_W, (double)place.h / PIC_H, place.w, place.h,
        place.h < PIC_H || place.w < PIC_W ? ", smaller than the game's own picture" : "");
}

static int display_open(void) {
    SDL_RendererInfo ri;
    Uint32 flags = SDL_WINDOW_FULLSCREEN_DESKTOP;
    int w = 640, h = 480;
#ifdef GEOLITH_TEST
    const char *sz = getenv("GEOLITH_TEST_SIZE");
    if (sz && sscanf(sz, "%dx%d", &w, &h) == 2) flags = 0;
#endif
    win = SDL_CreateWindow("Geolith", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, w, h, flags);
    if (!win) { fprintf(stderr, "display: no window (%s)\n", SDL_GetError()); return 0; }
    ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!ren) ren = SDL_CreateRenderer(win, -1, 0);
    if (!ren) { fprintf(stderr, "display: no renderer (%s)\n", SDL_GetError()); return 0; }
    if (!SDL_GetRendererInfo(ren, &ri)) fprintf(stderr, "Renderer: %s (%s%s)\n", ri.name,
        ri.flags & SDL_RENDERER_ACCELERATED ? "accelerated" : "software", ri.flags & SDL_RENDERER_PRESENTVSYNC ? ", vsync" : "");
    if (SDL_GetRendererOutputSize(ren, &out_w, &out_h)) { out_w = w; out_h = h; }
    SDL_ShowCursor(SDL_DISABLE);
    display_place();
    return tex != NULL;
}

#ifdef GEOLITH_TEST
static void test_shot(const uint32_t *pix, int pitch);
#endif

static void display_show(const uint32_t *pix, int pitch) {
    SDL_Rect d = { place.x, place.y, place.w, place.h };
    double a = now_ms(), b;
    SDL_UpdateTexture(tex, NULL, pix, pitch);
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
    SDL_RenderClear(ren);
    SDL_RenderCopy(ren, tex, NULL, &d);
    b = now_ms();
#ifdef GEOLITH_TEST
    test_shot(pix, pitch);
#endif
    SDL_RenderPresent(ren);
    t_upload += b - a;
    t_present += now_ms() - b;
}

static void text(int x, int y, uint32_t col, const char *s) {
    for (; *s && x < PIC_W - 5; ++s, x += 6) {
        const unsigned char *g = font5x7[(unsigned char)*s >= 32 && (unsigned char)*s < 127 ? *s - 32 : '?' - 32];
        for (int c = 0; c < 5; ++c)
            for (int r = 0; r < 7; ++r)
                if (g[c] >> r & 1) screen[(y + r) * PIC_W + x + c] = col;
    }
}
static void textf(int x, int y, uint32_t col, const char *f, ...) {
    char b[128];
    va_list a;
    va_start(a, f); vsnprintf(b, sizeof b, f, a); va_end(a);
    text(x, y, col, b);
}
enum { WHITE = 0xffffff, YELLOW = 0xffe040, GREY = 0xa0a0b0, RED = 0xff7060 };
static void screen_begin(int over_game) {
    for (int y = 0; y < PIC_H; ++y)
        for (int x = 0; x < PIC_W; ++x)
            screen[y * PIC_W + x] = over_game ? (frame[(y + PIC_Y) * LSPC_WIDTH + x + PIC_X] >> 2) & 0x3f3f3f : 0x101828;
}
static void screen_show(void) { display_show(screen, PIC_W * 4); }

/* ---- sound ------------------------------------------------------------------------------------------------------ */
static ring_t ring = { .refill = FILL * 3 / 4 };
static SDL_AudioDeviceID adev;
static int16_t mixbuf[4096];
static volatile int quiet = 1; /* no game running: an empty ring is no underrun */

static void audio_cb(void *u, Uint8 *s, int len) { (void)u; ring_pull(&ring, (int16_t*)s, len / 4, quiet); }
static void mixer_cb(size_t n) { ring_push(&ring, mixbuf, n / 2); }

#ifdef GEOLITH_TEST
static void *test_card(void *a) { /* a sound card with an exact clock; SDL's dummy driver is more than 1% off */
    struct timespec t;
    int16_t b[1024];
    clock_gettime(CLOCK_MONOTONIC, &t);
    for (;;) {
        ring_pull(&ring, b, 512, quiet);
        t.tv_nsec += 10666667;
        if (t.tv_nsec >= 1000000000) { t.tv_nsec -= 1000000000; ++t.tv_sec; }
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &t, NULL);
    }
    return a;
}
#endif

static void audio_open(void) {
    SDL_AudioSpec want, have;
#ifdef GEOLITH_TEST
    pthread_t t;
    if (getenv("GEOLITH_TEST_CARD")) { adev = !pthread_create(&t, NULL, test_card, NULL); return; }
#endif
    for (int i = 0; i < 8; ++i) {
        if (i == 5) {
            if (!getenv("AUDIODEV")) break;
            fprintf(stderr, "audio: trying without AUDIODEV\n");
            unsetenv("AUDIODEV");
        }
        SDL_zero(want);
        want.freq = RATE; want.format = AUDIO_S16SYS; want.channels = 2; want.samples = 512; want.callback = audio_cb;
        /* Nothing may differ but the buffer: SDL converts */
        adev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
        if (adev) {
            fprintf(stderr, "audio: opened, %d Hz, %d channels, S16, %d frames a buffer (%s, AUDIODEV=%s)\n", have.freq,
                have.channels, have.samples, SDL_GetCurrentAudioDriver(), getenv("AUDIODEV") ? getenv("AUDIODEV") : "unset");
            SDL_PauseAudioDevice(adev, 0);
            return;
        }
        fprintf(stderr, "audio: %s\n", SDL_GetError());
        SDL_Delay(200);
    }
    fprintf(stderr, "audio: no sound\n");
}

/* ---- what the machine reads ------------------------------------------------------------------------------------- */
static unsigned held[2];            /* main thread writes, emulation reads */
static input_t input;
static inframe_t in_now;
static unsigned poll_joy(unsigned p) { return 0xff & ~in_now.joy[p & 1]; }
static unsigned poll_a(void) {
    unsigned v = 0x07;
    if (cfg.system != SYSTEM_AES) {
        v |= 0x18 & ~in_now.coin;
        v &= ~(in_now.coin & 3);
        if (held[0] & IN_SERVICE) v &= ~4;
    }
    return v;
}
static unsigned poll_b(void) {
    unsigned v = 0x0f;
    if (in_now.start & 1) v &= ~1;
    if (in_now.start & 2) v &= ~4;
    if (cfg.system != SYSTEM_MVS) { /* the console has Select where the arcade has coins */
        if (in_now.select & 1) v &= ~2;
        if (in_now.select & 2) v &= ~8;
    }
    return v;
}
/* The Irritating Maze: a trackball (any USB trackball or mouse), its buttons, or the joystick rolling the ball */
static int ball_game;
static int ball_in[2];              /* hundredths of a step, from the main thread */
static int ball_wait[2];            /* the emulation's part of it */
static unsigned ball_pos[2], ball_buttons;
static void ball_frame(void) {
    static const unsigned minus[2] = { IN_LEFT, IN_UP }, plus[2] = { IN_RIGHT, IN_DOWN };
    for (int i = 0; i < 2; ++i) {
        ball_wait[i] += __atomic_exchange_n(&ball_in[i], 0, __ATOMIC_RELAXED);
        ball_wait[i] += ((in_now.joy[0] & plus[i]) ? 400 : 0) - ((in_now.joy[0] & minus[i]) ? 400 : 0);
        ball_pos[i] -= ball_step(&ball_wait[i]);
    }
}
static unsigned poll_ball(unsigned port) {
    if (!port) return ball_pos[geo_m68k_reg_poutput() & 1] & 0xff;
    return 0xff & ~((in_now.joy[0] | __atomic_load_n(&ball_buttons, __ATOMIC_RELAXED)) & 0xf0);
}
/* The arcade machine's test switch, for its own settings (blood, difficulty, ...). It is not looked at during the logos after
   power-on, so the menu holds it down until a button is used, 15 seconds at most. */
#define TEST_HOLD 900
static int test_hold;               /* frames left; set while the emulation is paused */
static void test_frame(void) {
    if (test_hold && (--test_hold < TEST_HOLD - 60) && (in_now.joy[0] | in_now.joy[1])) test_hold = 0;
}
static unsigned poll_sys(void) { return test_hold || (held[0] & IN_TEST) ? 0x40 : 0xc0; }
static unsigned poll_dip(void) { return 0xff; }
static unsigned poll_ff(void) { return 0xff; }

/* ---- the emulation ---------------------------------------------------------------------------------------------- */
static pthread_t th_emu, th_snd;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static int want_pause, is_paused, want_stop, threads_on;
static int action;                  /* ACT_*, from the emulation to the main thread */
static unsigned frames_done;
static double emu_busy, fps = FRAMERATE_MVS, avgfill = FILL;
static char game_path[1024], game_name[256], game_title[40];

/* Battery memory: written when it has changed, by a thread of its own (a card can take its time) */
static struct { uint8_t *copy; const uint8_t *mem; size_t sz; const char *ext; } sav[3];
static pthread_t th_sav;
static int sav_running;
static pthread_mutex_t sav_mu = PTHREAD_MUTEX_INITIALIZER;
static unsigned sav_dirty;

static void save_path(char *b, size_t n, const char *ext) { snprintf(b, n, "saves/%s.%s", game_name, ext); }
static int write_file(const char *path, const void *d, size_t n) {
    char tmp[600];
    snprintf(tmp, sizeof tmp, "%s.new", path);
    FILE *f = fopen(tmp, "wb");
    int ok = f && fwrite(d, 1, n, f) == n;
    if (f && fflush(f)) ok = 0;
    if (f) { fsync(fileno(f)); if (fclose(f)) ok = 0; }
    if (!ok || rename(tmp, path)) {
        fprintf(stderr, "saves: cannot write %s (%s)\n", path, strerror(errno));
        remove(tmp);
        return 0;
    }
    return 1;
}
/* The 68000's clock is kept for each game: 24 MHz takes away slowdown the real machine has (Metal Slug 2) */
static int cpu24;
static void cpu_set(void) {
    geo_set_div68k(!cpu24);
    fprintf(stderr, "68000: %s\n", cpu24 ? "24 MHz (overclocked)" : "12 MHz (original)");
}
static void cpu_load(void) {
    char p[512];
    int v;
    save_path(p, sizeof p, "cfg");
    FILE *f = fopen(p, "r");
    cpu24 = f && fscanf(f, "cpu=%d", &v) == 1 && v == 24;
    if (f) fclose(f);
    cpu_set();
}
static void cpu_save(void) {
    char p[512];
    save_path(p, sizeof p, "cfg");
    if (cpu24) write_file(p, "cpu=24\n", 7);
    else remove(p);
}
static void *sav_main(void *a) {
    char p[512];
    (void)a;
    pthread_mutex_lock(&sav_mu);
    for (int i = 0; i < 3; ++i)
        if (sav_dirty & (1u << i)) {
            save_path(p, sizeof p, sav[i].ext);
            write_file(p, sav[i].copy, sav[i].sz);
        }
    sav_dirty = 0;
    pthread_mutex_unlock(&sav_mu);
    return NULL;
}
static void sav_open(void) {
    static const unsigned mt[3] = { GEO_MEMTYPE_NVRAM, GEO_MEMTYPE_CARTRAM, GEO_MEMTYPE_MEMCARD };
    static const unsigned dt[3] = { GEO_SAVEDATA_NVRAM, GEO_SAVEDATA_CARTRAM, GEO_SAVEDATA_MEMCARD };
    static const char *ext[3] = { "nv", "srm", "mcr" };
    char p[512];
    for (int i = 0; i < 3; ++i) {
        save_path(p, sizeof p, ext[i]);
        int r = geo_savedata_load(dt[i], p);
        if (r == 2) continue; /* this machine or board has none */
        sav[i].ext = ext[i];
        sav[i].mem = geo_mem_ptr(mt[i], &sav[i].sz);
        sav[i].copy = malloc(sav[i].sz);
        if (sav[i].copy) memcpy(sav[i].copy, sav[i].mem, sav[i].sz);
        fprintf(stderr, "saves: %s %s\n", p, r == 1 ? "loaded" : "not there yet");
    }
}
static void sav_check(int wait) { /* on the emulation's thread, or while it stands */
    unsigned d = 0;
    if (wait && sav_running) { pthread_join(th_sav, NULL); sav_running = 0; }
    if (pthread_mutex_trylock(&sav_mu)) return;
    for (int i = 0; i < 3; ++i)
        if (sav[i].copy && memcmp(sav[i].copy, sav[i].mem, sav[i].sz)) {
            memcpy(sav[i].copy, sav[i].mem, sav[i].sz);
            d |= 1u << i;
        }
    sav_dirty |= d;
    d = sav_dirty;
    pthread_mutex_unlock(&sav_mu);
    if (!d) return;
    if (wait) { sav_main(NULL); return; }
    if (sav_running) pthread_join(th_sav, NULL); /* over: it had let go of the lock */
    sav_running = !pthread_create(&th_sav, NULL, sav_main, NULL);
}

static void sleep_until(double ms) {
    struct timespec t = { (time_t)(ms / 1e3), 0 };
    t.tv_nsec = (long)((ms - t.tv_sec * 1e3) * 1e6);
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &t, NULL) == EINTR) { }
}

static void *emu_main(void *arg) {
    double next = now_ms(), t;
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&mu);
        if (want_pause || want_stop) {
            is_paused = 1;
            pthread_cond_broadcast(&cv);
            while (want_pause && !want_stop) pthread_cond_wait(&cv, &mu);
            is_paused = 0;
            next = now_ms();
        }
        int stop = want_stop;
        pthread_mutex_unlock(&mu);
        if (stop) return NULL;

        unsigned h[2] = { __atomic_load_n(&held[0], __ATOMIC_RELAXED), __atomic_load_n(&held[1], __ATOMIC_RELAXED) };
        in_now = input_step(&input, h);
        test_frame();
        if (ball_game) ball_frame();
        if (in_now.action) __atomic_store_n(&action, in_now.action, __ATOMIC_RELEASE);
        t = now_ms();
        geo_exec();
        emu_busy += now_ms() - t;
        ++frames_done;
        if (frames_done % 600 == 0) sav_check(0);

        /* The clock decides when the next frame starts, corrected so that the sound neither runs dry nor piles up */
        double period = 1e3 / fps;
        if (adev) {
            avgfill += (ring_fill(&ring) - avgfill) * 0.05;
            period = pace_period(period, avgfill, FILL);
        }
        next += period;
        t = now_ms();
        if (t > next + 3 * period) next = t;
        else if (t < next) sleep_until(next);
    }
}
static void *sound_main(void *a) { (void)a; geo_sound_thread(); return NULL; }

static void emu_pause(void) { /* afterwards nothing runs and nothing is waiting to be drawn or played */
    if (!threads_on) return;
    pthread_mutex_lock(&mu); want_pause = 1; pthread_mutex_unlock(&mu);
    for (;;) {
        pthread_mutex_lock(&mu);
        int p = is_paused;
        pthread_mutex_unlock(&mu);
        while (geo_render_backlog()) geo_render_frame(frame);
        if (p) break;
        SDL_Delay(1);
    }
    geo_sound_drain_wait();
    quiet = 1;
    geo_render_set_direct(1); geo_sound_set_direct(1);
    geo_render_set_buffer(NULL);
}
static void emu_resume(void) {
    if (!threads_on) return;
    geo_render_set_direct(0); geo_sound_set_direct(0);
    unsigned h[2] = { held[0], held[1] };
    input_resume(&input, h);
    action = ACT_NONE;
    uint32_t f = ring_fill(&ring);
    if (f < FILL) ring_push(&ring, NULL, FILL - f);
    avgfill = FILL;
    quiet = 0;
    pthread_mutex_lock(&mu); want_pause = 0; pthread_cond_broadcast(&cv); pthread_mutex_unlock(&mu);
}
static void emu_stop(void) {
    if (!threads_on) return;
    emu_pause();
    sav_check(1);
    pthread_mutex_lock(&mu); want_stop = 1; pthread_cond_broadcast(&cv); pthread_mutex_unlock(&mu);
    pthread_join(th_emu, NULL);
    geo_sound_set_direct(0);
    geo_sound_stop();
    pthread_join(th_snd, NULL);
    threads_on = 0;
}

static void log_cb(int level, const char *f, ...) {
    va_list a;
    if (level < GEO_LOG_WRN) return;
    va_start(a, f); vfprintf(stderr, f, a); va_end(a);
}

static char error[96];
static int fail(const char *f, ...) {
    va_list a;
    va_start(a, f); vsnprintf(error, sizeof error, f, a); va_end(a);
    fprintf(stderr, "load: %s\n", error);
    return 0;
}

static const char *bios_path(const char *name) {
    static char p[1100];
    static const char *dirs[] = { "../../roms_pandory/bios", "bios", "." };
    for (unsigned i = 0; i < 3; ++i) {
        snprintf(p, sizeof p, "%s/%s", dirs[i], name);
        if (!access(p, R_OK)) return p;
    }
    return NULL;
}

/* Read the whole file once, so that it is in memory before the game asks for it, then map it: only the pages the
   loader changes (the program) are copied, the rest can be dropped and read again when memory is short. */
static int game_load(const char *path) {
    struct stat st;
    char head[4096], *e;
    const char *b = strrchr(path, '/');
    static char chunk[1 << 20];
    int fd, last = -1;
    size_t done = 0;
    ssize_t n;

    snprintf(game_path, sizeof game_path, "%s", path);
    snprintf(game_name, sizeof game_name, "%s", b ? b + 1 : path);
    if ((e = strrchr(game_name, '.'))) *e = 0;
    if ((fd = open(path, O_RDONLY)) < 0) return fail("cannot open %s", game_name);
    if (fstat(fd, &st) || st.st_size <= 4096 || read(fd, head, sizeof head) != (ssize_t)sizeof head || memcmp(head, "NEO", 3)) {
        close(fd);
        return fail("%s is not a .neo game", game_name);
    }
    snprintf(game_title, sizeof game_title, "%.33s", head + 44);
    lseek(fd, 0, SEEK_SET);
    while ((n = read(fd, chunk, sizeof chunk)) > 0) {
        done += n;
        int pc = (int)((double)done / st.st_size * 20);
        if (pc != last) {
            last = pc;
            screen_begin(0);
            textf(12, 100, WHITE, "%s", game_title);
            for (int x = 0; x < pc * 14; ++x) for (int y = 116; y < 122; ++y) screen[y * PIC_W + 12 + x] = YELLOW;
            screen_show();
            SDL_PumpEvents();
        }
    }
    uint8_t *rom = mmap(NULL, st.st_size, PROT_READ | PROT_WRITE, MAP_PRIVATE, fd, 0);
    close(fd);
    if (n < 0 || rom == MAP_FAILED) return fail("cannot read %s", game_name);

    uint32_t s[6];
    uint64_t sum = 4096;
    memcpy(s, head + 4, sizeof s);
    for (int i = 0; i < 6; ++i) sum += s[i];
    if (sum > (uint64_t)st.st_size) return fail("%s is cut short", game_name);

    geo_log_set_callback(log_cb);
    geo_set_region(cfg.region);
    geo_set_system(cfg.system);
    geo_set_adpcm_wrap(1);
    geo_mixer_set_rate(RATE);
    geo_mixer_set_ymrate(cfg.system == SYSTEM_AES ? 55943 : 55555); /* 811 samples a frame at 48000 Hz */
    geo_mixer_init();
    fps = cfg.system == SYSTEM_AES ? FRAMERATE_AES : FRAMERATE_MVS;
    geo_lspc_set_palette(0);
    geo_init();
    const char *bios = bios_path(cfg.system == SYSTEM_AES ? "aes.zip" : "neogeo.zip");
    if (!bios) return fail("%s is missing: roms_pandory/bios", cfg.system == SYSTEM_AES ? "aes.zip" : "neogeo.zip");
    fprintf(stderr, "bios: %s, %s, %s\n", bios, system_names[cfg.system], region_names[cfg.region]);
    if (!geo_bios_load_file(bios)) return fail("%s lacks this machine's files", strrchr(bios, '/') + 1);
    if (!geo_neo_load(rom, st.st_size)) return fail("%s cannot be loaded", game_name);
    if (geo_neo_flags() & (GEO_DB_MAHJONG | GEO_DB_VLINER))
        fprintf(stderr, "load: this game wants a panel of its own, which the cabinet does not have\n");
    if ((geo_neo_flags() & GEO_DB_IRRMAZE) && cfg.system == SYSTEM_MVS) { /* this board has a BIOS of its own */
        if (!(bios = bios_path("irrmaze.zip"))) return fail("irrmaze.zip is missing: roms_pandory/bios");
        if (!geo_bios_load_file_aux(bios)) return fail("irrmaze.zip lacks 236-bios.sp1");
        ball_game = 1;
        SDL_SetRelativeMouseMode(SDL_TRUE);
        fprintf(stderr, "trackball: on, speed %d%%, with %s\n", cfg.ball, bios);
    }
    fprintf(stderr, "rom: %s, \"%s\", %.1f MB\n", path, game_title, st.st_size / 1048576.0);

    geo_input_set_callback(0, poll_joy); geo_input_set_callback(1, poll_joy);
    if (ball_game) { geo_input_set_callback(0, poll_ball); geo_input_set_callback(1, poll_ball); }
    geo_input_sys_set_callback(0, poll_a); geo_input_sys_set_callback(1, poll_b);
    geo_input_sys_set_callback(2, poll_sys); geo_input_sys_set_callback(3, poll_dip);
    geo_input_sys_set_callback(4, poll_ff);
    geo_mixer_set_buffer(mixbuf);
    geo_mixer_set_callback(mixer_cb);
    geo_render_set_lines(PIC_Y, PIC_Y + PIC_H);
    sav_open();
    cpu_load();
    geo_reset(1);

    geo_render_set_threaded(1);
    geo_sound_set_threaded(1);
    want_pause = 1;
    if (pthread_create(&th_snd, NULL, sound_main, NULL) || pthread_create(&th_emu, NULL, emu_main, NULL))
        return fail("no threads");
    threads_on = 1;
    emu_resume();
    return 1;
}

/* ---- events ----------------------------------------------------------------------------------------------------- */
enum { M_GAME, M_MENU, M_LIST };
static int mode = M_LIST, running = 1, sel;
static unsigned ticks;
static char status[64];
static unsigned status_until;
static void say(const char *s) { snprintf(status, sizeof status, "%s", s); status_until = ticks + 180; }

/* What the menus get from a key: directions, choose (button 1), close (Start, Select) */
enum { K_NONE, K_UP, K_DOWN, K_LEFT, K_RIGHT, K_CHOOSE, K_CLOSE, K_QUIT };

static int events(int *key) { /* 0: nothing more */
    static int logged;
    SDL_Event e;
    int p;
    *key = K_NONE;
    if (!SDL_PollEvent(&e)) return 0;
    if (e.type == SDL_QUIT) running = 0;
    if (ball_game && mode == M_GAME && e.type == SDL_MOUSEMOTION) {
        static int seen;
        if (!seen++) fprintf(stderr, "trackball: moves\n");
        __atomic_fetch_add(&ball_in[0], e.motion.xrel * cfg.ball, __ATOMIC_RELAXED);
        __atomic_fetch_add(&ball_in[1], e.motion.yrel * cfg.ball, __ATOMIC_RELAXED);
    }
    if (ball_game && (e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_MOUSEBUTTONUP)) {
        unsigned m = e.button.button == SDL_BUTTON_LEFT ? IN_A : e.button.button == SDL_BUTTON_RIGHT ? IN_B :
            e.button.button == SDL_BUTTON_MIDDLE ? IN_C : 0;
        ball_buttons = e.type == SDL_MOUSEBUTTONDOWN ? ball_buttons | m : ball_buttons & ~m;
    }
    if (e.type != SDL_KEYDOWN && e.type != SDL_KEYUP) return 1;
    unsigned b = in_map(e.key.keysym.scancode, &p);
    if (e.type == SDL_KEYUP) {
        if (b) __atomic_store_n(&held[p], held[p] & ~b, __ATOMIC_RELAXED);
        return 1;
    }
    if (!e.key.repeat && logged < 24) {
        ++logged;
        fprintf(stderr, "key: scancode %d (%s)%s\n", e.key.keysym.scancode, SDL_GetScancodeName(e.key.keysym.scancode),
            b ? ", the game's" : "");
    }
    if (!b) return 1;
    unsigned old = held[0] | held[1];
    __atomic_store_n(&held[p], held[p] | b, __ATOMIC_RELAXED);
    if (b == IN_UP) *key = K_UP;
    else if (b == IN_DOWN) *key = K_DOWN;
    else if (b == IN_LEFT) *key = K_LEFT;
    else if (b == IN_RIGHT) *key = K_RIGHT;
    else if (e.key.repeat) *key = K_NONE;
    else if (b == IN_D && (old & IN_START)) *key = K_QUIT; /* Start + button 4 */
    else if (b == IN_A && !(old & IN_START)) *key = K_CHOOSE;
    else if (b & (IN_START | IN_SELECT)) *key = K_CLOSE;
    return 1;
}

/* ---- list of games ---------------------------------------------------------------------------------------------- */
static struct { char file[256], title[40]; } *games;
static int ngames;
static const char *games_dir;
static int by_title(const void *a, const void *b) {
    return strcasecmp((const char*)a + sizeof games->file, (const char*)b + sizeof games->file);
}
static void games_scan(void) {
    static const char *dirs[] = { "../../roms_pandory/geolith", "roms" };
    struct dirent *d;
    for (unsigned i = 0; i < 2 && !ngames; ++i) {
        DIR *o = opendir(dirs[i]);
        if (!o) continue;
        games_dir = dirs[i];
        while ((d = readdir(o))) {
            const char *x = strrchr(d->d_name, '.');
            char p[512], head[80];
            if (d->d_name[0] == '.' || !x || strcasecmp(x, ".neo") || strlen(d->d_name) > 255) continue;
            void *g = realloc(games, (ngames + 1) * sizeof *games);
            if (!g) break;
            games = g;
            strcpy(games[ngames].file, d->d_name);
            snprintf(games[ngames].title, sizeof games->title, "%.*s", (int)(x - d->d_name), d->d_name);
            snprintf(p, sizeof p, "%s/%s", dirs[i], d->d_name);
            FILE *f = fopen(p, "rb");
            if (f && fread(head, 1, 80, f) == 80 && !memcmp(head, "NEO", 3) && head[44] > 32)
                snprintf(games[ngames].title, sizeof games->title, "%.33s", head + 44);
            if (f) fclose(f);
            ++ngames;
        }
        closedir(o);
    }
    if (ngames) qsort(games, ngames, sizeof *games, by_title);
    fprintf(stderr, "games: %d in %s\n", ngames, games_dir ? games_dir : "roms_pandory/geolith (not there)");
}

/* A new process for each game: every one starts from a machine that was just switched on */
static char *self_args[4];
static int restart_wanted;
static void restart(const char *game) {
    static char g[1024];
    self_args[1] = NULL;
    if (game) { snprintf(g, sizeof g, "%s", game); self_args[1] = g; }
    restart_wanted = 1;
    running = 0;
}

static void list_draw(void) {
    enum { ROWS = 17 };
    int n = ngames + 1, top = sel / ROWS * ROWS;
    screen_begin(0);
    text(12, 8, WHITE, "Geolith - Neo Geo");
    if (!ngames) {
        text(12, 60, WHITE, "No games found.");
        text(12, 74, WHITE, "Put .neo files in roms_pandory/geolith");
        text(12, 88, WHITE, "and neogeo.zip in roms_pandory/bios");
    }
    for (int i = top; i < n && i < top + ROWS; ++i)
        textf(12, 26 + (i - top) * 10, i == sel ? YELLOW : WHITE, "%c %s", i == sel ? '>' : ' ',
            i == ngames ? "Quit" : games[i].title);
    if (error[0]) text(12, 200, RED, error);
    text(12, 212, GREY, "Button 1: choose   Start + button 4: quit");
    screen_show();
}
static void list_key(int k) {
    int n = ngames + 1;
    if (k == K_UP) sel = (sel + n - 1) % n;
    if (k == K_DOWN) sel = (sel + 1) % n;
    if (k == K_LEFT) sel = sel > 17 ? sel - 17 : 0;
    if (k == K_RIGHT) sel = sel + 17 < n ? sel + 17 : n - 1;
    if (k == K_CHOOSE) {
        if (sel == ngames) running = 0;
        else {
            char p[512];
            snprintf(p, sizeof p, "%s/%s", games_dir, games[sel].file);
            restart(p);
        }
    }
}

/* ---- menu ------------------------------------------------------------------------------------------------------- */
enum { I_RESUME, I_SAVE, I_LOAD, I_SLOT, I_SCALE, I_SKIP, I_CPU, I_TEST, I_SYSTEM, I_REGION, I_BALL, I_RESET, I_LIST, I_QUIT, I_N };
static int old_system, old_region, old_cpu24;

static void state_do(int save) {
    char p[512], m[64];
    snprintf(m, sizeof m, "s%d", cfg.slot);
    save_path(p, sizeof p, m);
    int ok;
    if (save) {
        const void *s = geo_state_save_raw();
        ok = write_file(p, s, geo_state_size());
        snprintf(m, sizeof m, ok ? "State %d saved" : "State %d: cannot write", cfg.slot);
    }
    else {
        ok = !access(p, R_OK) && geo_state_load(p);
        snprintf(m, sizeof m, ok ? "State %d loaded" : "State %d: nothing to load", cfg.slot);
    }
    fprintf(stderr, "state: %s (%s)\n", m, p);
    say(m);
}
static void menu_open(void) {
    emu_pause();
    sav_check(0);
    old_system = cfg.system; old_region = cfg.region; old_cpu24 = cpu24;
    mode = M_MENU; sel = 0; status[0] = 0;
}
static void menu_keep(void) { /* what was changed in the menu */
    cfg_save();
    if (cpu24 != old_cpu24) { cpu_save(); cpu_set(); old_cpu24 = cpu24; }
}
static void menu_close(void) {
    menu_keep();
    if (old_system != cfg.system || old_region != cfg.region) { restart(game_path); return; }
    mode = M_GAME;
    emu_resume();
}
static void menu_draw(void) {
    char l[I_N][64];
    static const char *names[I_N] = { "Resume", "Save state", "Load state", "", "", "", "", "", "", "", "", "Reset", "Games", "Quit" };
    for (int i = 0; i < I_N; ++i) snprintf(l[i], sizeof l[i], "%s", names[i]);
    snprintf(l[I_SLOT], 64, "State slot: %d", cfg.slot);
    snprintf(l[I_SCALE], 64, "Picture: %s", scale_env >= 0 ? "set by GEOLITH_SCALE" : scale_names[cfg.scale]);
    snprintf(l[I_SKIP], 64, "Frame skip: %s", skip_env >= 0 ? "set by GEOLITH_FRAMESKIP" : cfg.frameskip ? "on" : "off");
    snprintf(l[I_CPU], 64, "Game CPU: %s", cpu24 ? "24 MHz (less slowdown)" : "12 MHz (original)");
    snprintf(l[I_TEST], 64, "Game settings (blood ...)%s", old_system == SYSTEM_AES ? ": arcade only" : "");
    snprintf(l[I_SYSTEM], 64, "Machine: %s%s", system_names[cfg.system], cfg.system != old_system ? " (restarts)" : "");
    snprintf(l[I_REGION], 64, "Region: %s%s", region_names[cfg.region], cfg.region != old_region ? " (restarts)" : "");
    snprintf(l[I_BALL], 64, "Trackball speed: %d%%%s", cfg.ball, ball_game ? "" : " (Irritating Maze)");
    screen_begin(1);
    text(12, 10, GREY, game_title);
    for (int i = 0; i < I_N; ++i) textf(12, 28 + i * 11, i == sel ? YELLOW : WHITE, "%c %s", i == sel ? '>' : ' ', l[i]);
    if (ticks < status_until) text(12, 186, YELLOW, status);
    text(12, 200, GREY, "Button 1: choose   Left Right: change");
    text(12, 211, GREY, "Start or Select: back to the game");
    screen_show();
}
static void menu_key(int k) {
    int d = k == K_LEFT ? -1 : k == K_RIGHT || k == K_CHOOSE ? 1 : 0;
    if (k == K_UP) sel = (sel + I_N - 1) % I_N;
    if (k == K_DOWN) sel = (sel + 1) % I_N;
    if (k == K_CLOSE) { menu_close(); return; }
    if (k == K_QUIT) { menu_keep(); running = 0; return; }
    if (d) switch (sel) {
        case I_SLOT: cfg.slot = (cfg.slot + 10 + d) % 10; return;
        case I_SCALE: if (scale_env < 0) { cfg.scale = (cfg.scale + SCALE_MODES + d) % SCALE_MODES; display_place(); } return;
        case I_SKIP: cfg.frameskip = !cfg.frameskip; return;
        case I_CPU: cpu24 = !cpu24; return;
        case I_SYSTEM: cfg.system = (cfg.system + 3 + d) % 3; return;
        case I_BALL: cfg.ball += d * 5; cfg.ball = cfg.ball < 5 ? 200 : cfg.ball > 200 ? 5 : cfg.ball; return;
        case I_REGION: cfg.region = (cfg.region + 4 + d) % 4; return;
    }
    if (k == K_CHOOSE) switch (sel) {
        case I_RESUME: menu_close(); break;
        case I_SAVE: state_do(1); break;
        case I_LOAD: state_do(0); if (strstr(status, "loaded")) menu_close(); break;
        case I_TEST: if (old_system != SYSTEM_AES) { test_hold = TEST_HOLD; menu_close(); } break;
        case I_RESET: geo_reset(1); menu_close(); break;
        case I_LIST: cfg.system = old_system; cfg.region = old_region; menu_keep(); restart(NULL); break;
        case I_QUIT: menu_keep(); running = 0; break;
    }
}

#include "pandory_test.h"

/* ---- one picture ------------------------------------------------------------------------------------------------ */
static void game_tick(void) {
    static unsigned pics, skipped, last_skipped;
    static double t0, e0, s0, m0, u0, p0;
    static uint32_t w0;
    static clockid_t snd_clock;
    unsigned backlog = geo_render_backlog();
    /* More than a frame behind: leave this one undrawn, but never two in a row */
    int skip = (skip_env >= 0 ? skip_env : cfg.frameskip) && backlog >= 2 && !last_skipped;
    double t = now_ms();

    if (!geo_render_frame(skip ? NULL : frame)) return;
    last_skipped = skip;
    skipped += skip;
    if (!skip) {
        if (ticks < status_until) { /* shortcut messages, on the picture */
            for (int y = 0; y < PIC_H; ++y) memcpy(screen + y * PIC_W, frame + (y + PIC_Y) * LSPC_WIDTH + PIC_X, PIC_W * 4);
            for (int y = 208; y < 221; ++y) memset(screen + y * PIC_W + 6, 0, (strlen(status) * 6 + 10) * 4);
            text(12, 211, YELLOW, status);
            screen_show();
        }
        else display_show(frame + PIC_Y * LSPC_WIDTH + PIC_X, LSPC_WIDTH * 4);
    }

    if (profile) {
        if (!snd_clock) pthread_getcpuclockid(th_snd, &snd_clock);
        if (!t0 || now_ms() - t > 100) pics = 120; /* the first one, or a pause: start again */
        if (++pics >= 120) {
            double n = pics, t1 = now_ms(), e1 = emu_busy, s1 = cpu_ms(snd_clock), m1 = cpu_ms(CLOCK_THREAD_CPUTIME_ID);
            if (pics == 120 && t0) {
                long rss = 0;
                FILE *f = fopen("/proc/self/statm", "r");
                if (f) { if (fscanf(f, "%*d %ld", &rss) != 1) rss = 0; fclose(f); }
                fprintf(stderr, "profile: %.1f fps | game (68000) %.1f | sound %.1f | picture %.1f (upload %.1f present %.1f) ms a "
                    "frame, side by side | %u of 120 pictures skipped | sound made %.0f a second, waiting %u, underruns %u | %ld MB\n",
                    n * 1e3 / (t1 - t0), (e1 - e0) / n, (s1 - s0) / n, (m1 - m0) / n, (t_upload - u0) / n,
                    (t_present - p0) / n, skipped, (ring.w - w0) * 1e3 / (t1 - t0), ring_fill(&ring), ring.underruns, rss * 4 / 1024);
            }
            t0 = t1; e0 = e1; s0 = s1; m0 = m1; u0 = t_upload; p0 = t_present; w0 = ring.w;
            pics = 0; skipped = 0;
        }
    }
}

int main(int argc, char **argv) {
    const char *e;
    int k;
    setvbuf(stderr, NULL, _IOLBF, 0);
    self_args[0] = argv[0];
    cfg_load();
    mkdir("saves", 0755);
    if ((e = getenv("GEOLITH_SCALE"))) scale_env = !strcmp(e, "integer") ? SCALE_INTEGER : !strcmp(e, "fit") ? SCALE_FIT :
        !strcmp(e, "stretch") ? SCALE_STRETCH : -1;
    if ((e = getenv("GEOLITH_FRAMESKIP"))) skip_env = atoi(e) != 0;
    if ((e = getenv("GEOLITH_PROFILE"))) profile = atoi(e) != 0;
    fprintf(stderr, "geolith: Pandory DX build\nframe skip: %s\nprofile: %s\n",
        (skip_env >= 0 ? skip_env : cfg.frameskip) ? "on (1 in a row at most)" : "off",
        profile ? "on" : "off (set GEOLITH_PROFILE=1 in the launcher)");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO)) {
        fprintf(stderr, "SDL: %s\n", SDL_GetError());
        if (SDL_Init(SDL_INIT_VIDEO)) return 1;
    }
    if (!display_open()) return 1;
    if (argc > 1) {
        audio_open();
        if (game_load(argv[1])) mode = M_GAME;
    }
    if (mode == M_LIST) games_scan();

    while (running) {
        ++ticks;
#ifdef GEOLITH_TEST
        test_tick();
#endif
        while (running && events(&k)) {
            if (k == K_NONE) continue;
            if (mode == M_MENU) menu_key(k);
            else if (mode == M_LIST) { if (k == K_QUIT) running = 0; else list_key(k); }
        }
        if (!running) break;
        if (mode == M_GAME) {
            game_tick();
            int a = __atomic_exchange_n(&action, ACT_NONE, __ATOMIC_ACQUIRE);
            if (a == ACT_MENU) menu_open();
            if (a == ACT_QUIT) running = 0;
            if (a == ACT_SAVE || a == ACT_LOAD) {
                emu_pause();
                state_do(a == ACT_SAVE);
                emu_resume();
            }
        }
        else {
            if (mode == M_MENU) menu_draw();
            else list_draw();
            SDL_Delay(8);
        }
    }

    emu_stop();
    cfg_save();
#ifdef GEOLITH_TEST
    if (getenv("GEOLITH_TEST_CARD")) adev = 0;
#endif
    if (adev) SDL_CloseAudioDevice(adev);
    SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    if (restart_wanted) {
        execv("/proc/self/exe", self_args);
        fprintf(stderr, "restart: %s\n", strerror(errno));
        return 1;
    }
    fprintf(stderr, "bye\n");
    return 0;
}
