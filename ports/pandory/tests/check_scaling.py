#!/usr/bin/env python3
"""The picture at each screen size:  check_scaling.py <host test program> <card folder> <game>
In whole-pixel mode every source pixel must be an exact n x n block, centred, on black."""
import os, struct, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
prog, card, game = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2]), sys.argv[3]
W, H, bad = 304, 224, []
def one(a):
    w, h, mode, n = a
    d = tempfile.mkdtemp(prefix="glsc"); os.makedirs(d + "/pandory/geolith"); os.symlink(card + "/roms_pandory", d + "/roms_pandory")
    e = dict(os.environ, SDL_VIDEODRIVER="offscreen", SDL_RENDER_DRIVER="software", SDL_AUDIODRIVER="dummy", GEOLITH_SCALE=mode,
             GEOLITH_TEST_SIZE="%dx%d" % (w, h), GEOLITH_TEST_SHOT="1200:%s/shot" % d, GEOLITH_TEST_KEYS="1205:30:d;1240:7:d")
    r = subprocess.run([prog, "../../roms_pandory/geolith/%s.neo" % game], cwd=d + "/pandory/geolith", env=e, capture_output=True, text=True, timeout=55)
    line = [l for l in r.stderr.split("\n") if l.startswith("display:")][0]
    px = lambda p: [v & 0xffffff for v in struct.unpack("<%dI" % (os.path.getsize(p) // 4), open(p, "rb").read())]
    s, t = px(d + "/shot"), px(d + "/shot.src")
    good = len(s) == w * h and len(t) == W * H and len(set(t)) > 8
    if n:
        x0, y0 = (w - W * n) // 2, (h - H * n) // 2
        for y in range(h):
            sy = (y - y0) // n
            want = [0] * w
            if 0 <= y - y0 < H * n:
                row = t[sy * W:(sy + 1) * W]
                want[x0:x0 + W * n] = [v for v in row for _ in range(n)]
            if s[y * w:(y + 1) * w] != want: good = False; break
    else: good = good and any(s[5 * w + w // 2 - 100: 5 * w + w // 2 + 100] + s[h // 2 * w + w // 2 - 50: h // 2 * w + w // 2 + 50])
    return a, good, line, len(set(t))
with ThreadPoolExecutor(4) as ex:
    for a, good, line, c in ex.map(one, [(640, 480, "auto", 2), (1280, 720, "auto", 3), (1024, 600, "auto", 2), (384, 224, "auto", 1), (336, 240, "auto", 1), (640, 480, "fit", 0), (1280, 720, "fit", 0), (640, 480, "stretch", 0)]):
        print("%s  %dx%d %s: %s, %d colours" % ("ok  " if good else "FAIL", a[0], a[1], a[2], line, c)); bad += [] if good else [a]
sys.exit(bool(bad))
