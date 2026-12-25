/* gcc -I.. input_test.c && ./a.out : the buttons, Start filter, shortcuts, trackball, scaling and sound ring */
#include <stdio.h>
#include <stdlib.h>
#include "pandory_input.h"
#include "pandory_ring.h"
#include "pandory_scale.h"
static int bad;
#define CHECK(c, ...) do { if (!(c)) { ++bad; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)

static void keys(void) {
    static const struct { int sc, pl; unsigned bit; } want[] = { {82,0,IN_UP},{81,0,IN_DOWN},{80,0,IN_LEFT},{79,0,IN_RIGHT},
        {4,0,IN_A},{5,0,IN_B},{6,0,IN_C},{7,0,IN_D},{30,0,IN_START},{12,0,IN_SELECT},{34,0,IN_SELECT},{75,1,IN_UP},{78,1,IN_DOWN},
        {74,1,IN_LEFT},{77,1,IN_RIGHT},{14,1,IN_A},{15,1,IN_B},{16,1,IN_C},{17,1,IN_D},{31,1,IN_START},{38,1,IN_SELECT},{35,1,IN_SELECT} };
    for (unsigned i = 0; i < sizeof want / sizeof *want; ++i) {
        int p = -1; unsigned b = in_map(want[i].sc, &p);
        CHECK(b == want[i].bit && p == want[i].pl, "scancode %d", want[i].sc);
    }
    int p; static const int none[] = { 8, 9, 18, 19, 40, 41, 42, 44 }; /* E F O P Enter Escape Backspace Space */
    for (int i = 0; i < 8; ++i) CHECK(!in_map(none[i], &p), "scancode %d must do nothing", none[i]);
}
static void start(void) {
    for (int len = 1; len <= 60; ++len) {
        start_t s = { 0, 0, 0 }; int c0 = -1, cn = 0, s0 = -1, sn = 0, both = 0;
        for (int f = 0; f < 120; ++f) {
            unsigned o = start_step(&s, f < len);
            if (o == 3) both = 1;
            if (o & 1) { if (c0 < 0) c0 = f; ++cn; }
            if (o & 2) { if (s0 < 0) s0 = f; ++sn; }
        }
        CHECK(c0 == 6 && cn == 4 && s0 == 24 && sn >= 5 && !both, "press of %d: coin %d+%d start %d+%d", len, c0, cn, s0, sn);
    }
}
static inframe_t st(input_t *in, unsigned a, unsigned b) { unsigned h[2] = { a, b }; return input_step(in, h); }
static void chords(void) {
    for (int gap = 0; gap <= 5; ++gap) { /* 1+2, up to 5 frames apart: the menu once, nothing for the game */
        input_t in = { 0 }; int menus = 0, any = 0;
        for (int f = 0; f < 80; ++f) {
            inframe_t o = st(&in, f < 40 ? IN_START : 0, f >= gap && f < 45 ? IN_START : 0);
            menus += o.action == ACT_MENU; any |= o.coin | o.start;
        }
        CHECK(menus == 1 && !any, "1+2, %d apart: %d menus, coin/start %d", gap, menus, any);
        any = 0; for (int f = 0; f < 40; ++f) any |= st(&in, f < 3 ? IN_START : 0, 0).start;
        CHECK(any == 1, "Start works again after the chord");
    }
    { input_t in = { 0 }; int m = 0; for (int f = 0; f < 20; ++f) m += st(&in, IN_START | (f > 2 ? IN_SELECT : 0), 0).action == ACT_MENU; CHECK(m == 1, "Start+Select: %d menus", m); }
    static const struct { unsigned b; int act; } hot[] = { { IN_A, ACT_SAVE }, { IN_B, ACT_LOAD }, { IN_D, ACT_QUIT }, { IN_C, ACT_NONE } };
    for (int p = 0; p < 2; ++p) for (int i = 0; i < 4; ++i) {
        input_t in = { 0 }; int n = 0, act = 0, seen = 0;
        for (int f = 0; f < 60; ++f) {
            unsigned h = IN_START | (f >= 30 && f < 40 ? hot[i].b : 0);
            inframe_t o = p ? st(&in, 0, h) : st(&in, h, 0);
            if (o.action) { ++n; act = o.action; }
            seen |= o.joy[p];
        }
        if (hot[i].act) CHECK(n == 1 && act == hot[i].act && !seen, "player %d Start+%x: %d times %d, game saw %x", p + 1, hot[i].b, n, act, seen);
        else CHECK(!n && seen == IN_C, "Start+C is the game's");
    }
    { input_t in = { 0 }; int n = 0; for (int f = 0; f < 60; ++f) n += st(&in, IN_START | (f >= 4 && f < 9 ? IN_B : 0), 0).action; CHECK(!n, "a quick Start with B is no shortcut"); }
    { input_t in = { 0 }; int n = 0; for (int f = 0; f < 60; ++f) n += st(&in, IN_B | (f >= 5 ? IN_START : 0), 0).action; CHECK(!n, "B held before Start is no shortcut"); }
    { input_t in = { 0 }; inframe_t o = st(&in, IN_SELECT, IN_SELECT); CHECK(o.coin == 3 && o.select == 3, "Select is a coin"); }
    { /* closing the menu with 1, then 2 follows: neither the menu again nor a coin; a held button stays quiet till let go */
        input_t in = { 0 }; unsigned h[2] = { IN_START | IN_A, 0 }; int any = 0; input_resume(&in, h);
        for (int f = 0; f < 90; ++f) { inframe_t o = st(&in, (f < 20 ? IN_START : 0) | (f < 30 ? IN_A : 0), f > 3 && f < 40 ? IN_START : 0); any |= o.action | o.coin | o.start | o.joy[0]; }
        CHECK(!any, "after the menu: %x", any);
        CHECK(st(&in, IN_A, 0).joy[0] == IN_A, "A works again after it was let go");
    }
}
static void ball(void) {
    int w = 1000, sum = 0; for (int i = 0; i < 5; ++i) sum += ball_step(&w);
    CHECK(sum == 10 && !w, "ball %d", sum);
    w = -250; CHECK(ball_step(&w) == -2 && w == -50, "ball remainder %d", w);
    w = 9999999; CHECK(ball_step(&w) == 100 && ball_step(&w) == 100 && ball_step(&w) == 0, "ball limit");
}
static void scale(void) {
    static const struct { int m, w, h; place_t p; } t[] = {
        { SCALE_AUTO, 640, 480, { 16, 16, 608, 448, 2 } }, { SCALE_AUTO, 1280, 720, { 184, 24, 912, 672, 3 } },
        { SCALE_AUTO, 1024, 600, { 208, 76, 608, 448, 2 } }, { SCALE_AUTO, 384, 224, { 40, 0, 304, 224, 1 } },
        { SCALE_AUTO, 336, 240, { 16, 8, 304, 224, 1 } }, { SCALE_FIT, 640, 480, { 16, 0, 608, 480, 0 } },
        { SCALE_STRETCH, 640, 480, { 0, 0, 640, 480, 0 } }, { SCALE_FIT, 1280, 720, { 184, 0, 912, 720, 0 } } };
    for (unsigned i = 0; i < sizeof t / sizeof *t; ++i) {
        place_t p = scale_place(t[i].m, t[i].w, t[i].h, 304, 224);
        CHECK(!memcmp(&p, &t[i].p, sizeof p), "%dx%d mode %d: %d,%d %dx%d n=%d", t[i].w, t[i].h, t[i].m, p.x, p.y, p.w, p.h, p.n);
    }
}
static void ringt(void) {
    static ring_t q; int16_t in[1622], out[1024]; uint32_t v = 0, r = 0; int wrong = 0;
    for (int i = 0; i < 400; ++i) {
        for (int j = 0; j < 811; ++j) { in[j * 2] = v; in[j * 2 + 1] = ~v; ++v; }
        ring_push(&q, in, 811);
        while (ring_fill(&q) >= 512) { ring_pull(&q, out, 512, 0); for (int j = 0; j < 512; ++j, ++r) wrong += out[j * 2] != (int16_t)r || out[j * 2 + 1] != (int16_t)~r; }
    }
    CHECK(!wrong && !q.underruns && !q.dropped, "ring: %d wrong", wrong);
    ring_pull(&q, out, 512, 0); CHECK(q.underruns == 1, "underrun counted");
    q.refill = 1500; ring_push(&q, in, 700); ring_pull(&q, out, 512, 0);
    CHECK(q.underruns == 1 && ring_fill(&q) >= 700, "waits for more after running dry");
    ring_push(&q, in, 811); r = ring_fill(&q); ring_pull(&q, out, 512, 0);
    CHECK(ring_fill(&q) == r - 512 && !q.dry, "goes on once refilled");
    CHECK(pace_period(10, 2300, 2300) == 10 && pace_period(10, 9999, 2300) < 10.051 && pace_period(10, 4000, 2300) > 10 && pace_period(10, 0, 2300) == 9.95, "pace");
}
/* A sound card up to 300 ppm off the clock, 512 samples at a time, frames that end a little late now and then: it must
   settle near the wanted fill and never run dry */
static void pace(void) {
    for (int ppm = -300; ppm <= 300; ppm += 300) {
        double t = 0, card = 0, fill = 2300, avg = 2300, lo = 1e9, hi = 0, block = 512e3 / (48000 * (1 + ppm / 1e6));
        srand(1);
        for (int f = 0; f < 60 * 600; ++f) {
            double late = rand() % 50 ? 0 : 8;
            while (card + block <= t + late) { card += block; fill -= 512; }
            fill += 811;
            avg += (fill - avg) * 0.05;
            if (f > 600) { if (fill - 811 < lo) lo = fill - 811; if (fill > hi) hi = fill; }
            t += pace_period(1e3 / 59.185606, avg, 2300);
        }
        CHECK(lo > 600 && hi < 4500, "card %+d ppm: fill %.0f to %.0f", ppm, lo, hi);
    }
}
int main(void) { pace(); keys(); start(); chords(); ball(); scale(); ringt(); puts(bad ? "FAILED" : "input, scale, ring: ok"); return bad != 0; }
