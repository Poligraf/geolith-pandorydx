/* Where the picture goes on the screen; pure (tests/scale_test.c). The GPU does the scaling. */
#ifndef PANDORY_SCALE_H
#define PANDORY_SCALE_H
enum { SCALE_AUTO, SCALE_INTEGER, SCALE_FIT, SCALE_STRETCH, SCALE_MODES };
typedef struct { int x, y, w, h, n; } place_t; /* n: whole factor, 0: not a whole one */

static inline place_t scale_place(int mode, int sw, int sh, int w, int h) {
    place_t p;
    int n = sw / w < sh / h ? sw / w : sh / h;
    if (mode == SCALE_AUTO)
        mode = n >= 1 && n * h * 10 >= sh * 6 ? SCALE_INTEGER : SCALE_FIT;
    if (mode == SCALE_INTEGER && n < 1)
        mode = SCALE_FIT;
    if (mode == SCALE_INTEGER) {
        p.w = w * n; p.h = h * n; p.n = n;
    }
    else {
        p.w = sw; p.h = sh; p.n = 0;
        if (mode == SCALE_FIT) { /* 320 of these pixels to 224 lines were a 4:3 picture */
            int pw = sh * 4 * w / (3 * 320);
            if (pw <= sw) p.w = pw;
            else p.h = sw * 3 * 320 / (4 * w);
        }
    }
    p.x = (sw - p.w) / 2;
    p.y = (sh - p.h) / 2;
    return p;
}
#endif
