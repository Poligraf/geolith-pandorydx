/* Host test builds only (-DGEOLITH_TEST): scripted keys, a state line for every pass of the main loop, a picture.
   GEOLITH_TEST_KEYS="tick:scancode:d;tick:scancode:u;..." pushes real SDL key events, so the whole input path is used.
   GEOLITH_TEST_SHOT=<tick>:<file> writes the window as RGB and, as <file>.src, what was put into the texture. */
#ifdef GEOLITH_TEST
static void test_tick(void) {
    static const char *keys;
    static int first = 1;
    if (threads_on && getenv("GEOLITH_TEST_BALL")) ball_game = 1; /* its counters, in any game */
    if (first) { keys = getenv("GEOLITH_TEST_KEYS"); first = 0; }
    printf("t%u mode=%d sel=%d joy=%02x,%02x coin=%d start=%d frames=%u slot=%d scale=%d sys=%d reg=%d fill=%u made=%u cpu=%d\n", ticks, mode, sel,
        in_now.joy[0], in_now.joy[1], in_now.coin, in_now.start, frames_done, cfg.slot, cfg.scale, cfg.system, cfg.region,
        ring_fill(&ring), ring.w, cpu24 ? 24 : 12);
    if (threads_on) { /* what the system ROM has read: controllers, Start/Select, who plays, credits */
        const uint8_t *r = geo_m68k_ram_ptr();
        printf("  p1=%02x p2=%02x st=%02x user=%d play=%d,%d credits=%02x ball=%u,%u,%02x\n", r[0xfd96], r[0xfd9c], r[0xfdac], r[0xfdaf],
            r[0xfdb6], r[0xfdb7], ngsys.nvram[0x34], ball_pos[0] & 255, ball_pos[1] & 255,
            ball_game ? poll_ball(1) : 0xff);
    }
    fflush(stdout);
    unsigned t; int sc, used; char ud;
    while (keys && *keys && sscanf(keys, "%u:%d:%c%n", &t, &sc, &ud, &used) == 3 && t <= ticks) {
        SDL_Event e;
        SDL_zero(e);
        if (ud == 'x' || ud == 'y') { /* the ball: "tick:motion:x" */
            e.type = SDL_MOUSEMOTION;
            e.motion.xrel = ud == 'x' ? sc : 0;
            e.motion.yrel = ud == 'y' ? sc : 0;
        }
        else if (ud == 'p' || ud == 'r') { /* its buttons, pressed and released */
            e.type = ud == 'p' ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
            e.button.button = sc;
        }
        else {
            e.type = ud == 'd' ? SDL_KEYDOWN : SDL_KEYUP;
            e.key.keysym.scancode = sc;
        }
        SDL_PushEvent(&e);
        keys += used;
        if (*keys == ';') ++keys;
    }
}
static void test_shot(const uint32_t *pix, int pitch) {
    const char *s = getenv("GEOLITH_TEST_SHOT");
    unsigned t;
    char p[512], q[520];
    if (!s || sscanf(s, "%u:%511s", &t, p) != 2 || t != ticks) return;
    uint32_t *b = malloc(out_w * out_h * 4);
    SDL_RenderReadPixels(ren, NULL, SDL_PIXELFORMAT_XRGB8888, b, out_w * 4);
    FILE *f = fopen(p, "wb");
    fwrite(b, 4, out_w * out_h, f);
    fclose(f);
    snprintf(q, sizeof q, "%s.src", p);
    f = fopen(q, "wb");
    for (int y = 0; y < PIC_H; ++y) fwrite((const char*)pix + y * pitch, 4, PIC_W, f);
    fclose(f);
    free(b);
}
#endif
