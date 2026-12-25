/* The cabinet's buttons, as pure functions (tests/input_test.c). A key is looked up when it goes down and when it goes
   up, always with the same result, so nothing can stick when a menu opens or closes in between. */
#ifndef PANDORY_INPUT_H
#define PANDORY_INPUT_H
#include <stdint.h>

/* The lower 8 bits are laid out like the Neo Geo's controller register */
enum {
    IN_UP = 1, IN_DOWN = 2, IN_LEFT = 4, IN_RIGHT = 8, IN_A = 16, IN_B = 32, IN_C = 64, IN_D = 128,
    IN_START = 256, IN_SELECT = 512, IN_SERVICE = 1024, IN_TEST = 2048
};

/* SDL scancode -> player (0, 1) and bit; returns 0 for a key without a use. E F and O P (buttons 5, 6) have none:
   the Neo Geo has four buttons. */
static inline unsigned in_map(int scancode, int *player) {
    static const struct { uint8_t sc, pl; uint16_t bit; } map[] = {
        { 82, 0, IN_UP }, { 81, 0, IN_DOWN }, { 80, 0, IN_LEFT }, { 79, 0, IN_RIGHT },  /* arrows */
        { 4, 0, IN_A }, { 5, 0, IN_B }, { 6, 0, IN_C }, { 7, 0, IN_D },                 /* A B C D */
        { 30, 0, IN_START }, { 12, 0, IN_SELECT }, { 34, 0, IN_SELECT },                /* 1, I, 5 */
        { 75, 1, IN_UP }, { 78, 1, IN_DOWN }, { 74, 1, IN_LEFT }, { 77, 1, IN_RIGHT },  /* PageUp PageDown Home End */
        { 14, 1, IN_A }, { 15, 1, IN_B }, { 16, 1, IN_C }, { 17, 1, IN_D },             /* K L M N */
        { 31, 1, IN_START }, { 38, 1, IN_SELECT }, { 35, 1, IN_SELECT },                /* 2, 9, 6 */
        { 59, 0, IN_TEST }, { 60, 0, IN_SERVICE },                                      /* F2 F3 (a keyboard) */
    };
    for (unsigned i = 0; i < sizeof map / sizeof map[0]; ++i)
        if (map[i].sc == scancode) {
            *player = map[i].pl;
            return map[i].bit;
        }
    return 0;
}

/* Start is also a coin: a cabinet may have no coin button. A press is held back a moment, so that the first key of
   1+2 does nothing in the game; then comes a coin and, once the machine has counted it, Start. */
#define ST_HOLDBACK 6
#define ST_COIN     4
#define ST_GAP      14  /* the BIOS overlooks a Start less than about 8 frames after the coin */
#define ST_START_AT (ST_HOLDBACK + ST_COIN + ST_GAP)
#define ST_PULSE    5   /* the shortest Start the game sees */
#define HOT_HOLD    15  /* Start must have been held this long for Start + button to be a shortcut */

typedef struct { int age, was, blocked; } start_t;  /* age: frames since the press + 1; 0: idle */

static inline unsigned start_step(start_t *s, int down) { /* bit 0: coin, bit 1: Start */
    int pressed = down && !s->was, a;
    unsigned out = 0;
    s->was = down;
    if (s->blocked) {
        s->blocked = down;
        return 0;
    }
    if (!s->age) {
        if (!pressed)
            return 0;
        s->age = 1;
    }
    a = s->age++ - 1;
    if (a >= ST_HOLDBACK && a < ST_HOLDBACK + ST_COIN)
        out = 1;
    if (a >= ST_START_AT) {
        if (down || a < ST_START_AT + ST_PULSE)
            out = 2;
        else
            s->age = 0;
    }
    return out;
}
static inline void start_cancel(start_t *s) { s->age = 0; s->blocked = 1; }

enum { ACT_NONE, ACT_MENU, ACT_SAVE, ACT_LOAD, ACT_QUIT };

typedef struct {
    start_t st[2];
    unsigned prev[2], ignore[2];
    int held[2];    /* frames Start has been held */
    int latched;    /* a chord was made: Start does nothing until both are up */
} input_t;

typedef struct {
    uint8_t joy[2];     /* pressed: 1, as IN_* */
    uint8_t coin, start, select; /* bit 0: player 1, bit 1: player 2 */
    int action;
} inframe_t;

/* One frame: what is held now -> what the machine gets, and what the port itself has to do */
static inline inframe_t input_step(input_t *in, const unsigned held[2]) {
    inframe_t out = { { 0, 0 }, 0, 0, 0, ACT_NONE };
    unsigned raw[2];
    for (int p = 0; p < 2; ++p) {
        in->ignore[p] &= held[p];
        raw[p] = held[p] & ~in->ignore[p];
        in->held[p] = (held[p] & IN_START) ? in->held[p] + 1 : 0;
    }
    if (in->latched && !((held[0] | held[1]) & IN_START))
        in->latched = 0;
    if (!in->latched && ((held[0] & held[1] & IN_START) || (raw[0] & (IN_START | IN_SELECT)) == (IN_START | IN_SELECT) ||
        (raw[1] & (IN_START | IN_SELECT)) == (IN_START | IN_SELECT))) {
        in->latched = 1;
        out.action = ACT_MENU;
    }
    for (int p = 0; p < 2; ++p) {
        unsigned edge = raw[p] & ~in->prev[p];
        if (!in->latched && in->held[p] > HOT_HOLD && (edge & (IN_A | IN_B | IN_D))) {
            out.action = (edge & IN_D) ? ACT_QUIT : (edge & IN_A) ? ACT_SAVE : ACT_LOAD;
            in->ignore[p] |= edge & (IN_A | IN_B | IN_D);
            start_cancel(&in->st[p]);
        }
        in->prev[p] = raw[p];
        raw[p] &= ~in->ignore[p];
        if (in->latched)
            start_cancel(&in->st[p]);
        unsigned s = start_step(&in->st[p], !!(held[p] & IN_START));
        out.joy[p] = raw[p] & 0xff;
        if ((s & 1) || (raw[p] & IN_SELECT))
            out.coin |= 1 << p;
        if (s & 2)
            out.start |= 1 << p;
        if (raw[p] & IN_SELECT)
            out.select |= 1 << p;
    }
    return out;
}

/* The Irritating Maze's ball: *pending is the motion not yet given to the game, in hundredths of a step. The game sees
   an 8-bit position once a frame, so a step of more than 100 could look like one the other way. */
#define BALL_MOST 100
static inline int ball_step(int *pending) {
    int d = *pending / 100;
    if (d > BALL_MOST) d = BALL_MOST;
    if (d < -BALL_MOST) d = -BALL_MOST;
    *pending -= d * 100;
    if (*pending > BALL_MOST * 100) *pending = BALL_MOST * 100; /* no long run-on after a fast spin */
    if (*pending < -BALL_MOST * 100) *pending = -BALL_MOST * 100;
    return d;
}

/* The game goes on after the menu: what is still held does nothing until it is let go */
static inline void input_resume(input_t *in, const unsigned held[2]) {
    for (int p = 0; p < 2; ++p) {
        in->ignore[p] = held[p];
        in->prev[p] = 0;
        in->held[p] = 0;
        start_cancel(&in->st[p]);
    }
    in->latched = 1;
}
#endif
