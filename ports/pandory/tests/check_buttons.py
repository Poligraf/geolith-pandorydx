#!/usr/bin/env python3
"""Presses the cabinet's buttons (real SDL key events) in a running game and checks what the machine, the menu and the
files did.   check_buttons.py <host test program> <card folder> <first game> <second game>
The card folder holds pandory/geolith, roms_pandory/bios/neogeo.zip and roms_pandory/geolith/*.neo (your own files)."""
import os, re, shutil, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
prog, card, g1, g2 = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2]), sys.argv[3], sys.argv[4]
UP, DOWN, LEFT, RIGHT, A, B, C, D, E, F, S1, SEL1 = 82, 81, 80, 79, 4, 5, 6, 7, 8, 9, 30, 34
PU, PD, HO, EN, K, L, M, N, O, P, S2, SEL2 = 75, 78, 74, 77, 14, 15, 16, 17, 18, 19, 31, 35
fails = []
def run(name, keys, args, cfg="", env=None, tmo=55):
    """keys: (tick, scancode, how long)"""
    tmp = tempfile.mkdtemp(prefix="glbtn")
    os.makedirs(tmp + "/pandory/geolith/saves"); os.symlink(card + "/roms_pandory", tmp + "/roms_pandory")
    if cfg: open(tmp + "/pandory/geolith/geolith.cfg", "w").write(cfg)
    ev = sorted([(t, s, "d") for t, s, n in keys] + [(t + n, s, "u") for t, s, n in keys])
    e = dict(os.environ, SDL_VIDEODRIVER="offscreen", SDL_RENDER_DRIVER="software", SDL_AUDIODRIVER="dummy",
             GEOLITH_TEST_SIZE="640x480", GEOLITH_TEST_KEYS=";".join("%d:%d:%s" % x for x in ev))
    e.update(env or {})
    try:
        r = subprocess.run([prog] + args, cwd=tmp + "/pandory/geolith", env=e, capture_output=True, text=True, timeout=tmo)
        rc, out, err = r.returncode, r.stdout, r.stderr
    except subprocess.TimeoutExpired as x:
        rc, out, err = "timeout", (x.stdout or b"").decode(), (x.stderr or b"").decode()
    lines = [l for l in out.replace("\n  p1", " p1").split("\n") if re.match(r"t\d+ mode", l)]
    res = []
    for l in lines:
        d = dict(re.findall(r"(\w+)=(\S+)", l)); d["t"] = int(l[1:l.index(" ")]); res.append(d)
    files = {f: os.path.getsize(tmp + "/pandory/geolith/saves/" + f) for f in os.listdir(tmp + "/pandory/geolith/saves")}
    nv = {f: open(tmp + "/pandory/geolith/saves/" + f, "rb").read() for f in files if f.endswith(".nv")}
    c = open(tmp + "/pandory/geolith/geolith.cfg").read() if os.path.exists(tmp + "/pandory/geolith/geolith.cfg") else ""
    shutil.rmtree(tmp)
    return dict(rc=rc, st=res, err=err, files=files, nv=nv, cfg=c, name=name)
def ok(r, cond, what):
    print(("ok    " if cond else "FAIL  ") + r["name"] + ": " + what)
    if not cond: fails.append(what)
def span(r, a, b): return [d for d in r["st"] if a <= d["t"] <= b]
def seen(r, a, b, key): return {d.get(key) for d in span(r, a, b)}
def orbits(r, a, b, key):
    v = 0
    for d in span(r, a, b): v |= int(d.get(key, "0"), 16)
    return v
rom = lambda g: ["../../roms_pandory/geolith/%s.neo" % g]
QUIT = [(0, S1, 60), (40, D, 6)]  # Start held, then button 4
def at(t, ks): return [(t + a, s, n) for a, s, n in ks]

def test_buttons():
    seq = [(UP, "p1", 1), (DOWN, "p1", 2), (LEFT, "p1", 4), (RIGHT, "p1", 8), (A, "p1", 16), (B, "p1", 32), (C, "p1", 64), (D, "p1", 128),
           (E, "p1", 0), (F, "p1", 0), (PU, "p2", 1), (PD, "p2", 2), (HO, "p2", 4), (EN, "p2", 8), (K, "p2", 16), (L, "p2", 32), (M, "p2", 64),
           (N, "p2", 128), (O, "p2", 0), (P, "p2", 0)]
    keys = [(420, S1, 6), (520, S2, 6)] + [(640 + 20 * i, s, 8) for i, (s, _, _) in enumerate(seq)] + at(1060, QUIT)
    r = run("buttons", keys, rom(g1))
    x, y = span(r, 100, 400)[0], span(r, 100, 400)[-1]
    made = (int(y["made"]) - int(x["made"])) / (int(y["frames"]) - int(x["frames"]))
    ok(r, abs(made - 48000 / 59.185606) < 3.5, "sound for the game's speed: %.1f samples a frame, 811 wanted" % made)
    ok(r, orbits(r, 420, 470, "coin") == 1, "Start 1 puts in player 1's coin")
    ok(r, seen(r, 480, 518, "play") == {"1,0"}, "Start 1 starts player 1 (the system ROM says so)")
    ok(r, "1,1" in seen(r, 560, 1000, "play"), "Start 2 lets player 2 join")
    for i, (s, who, bit) in enumerate(seq):
        t = 640 + 20 * i
        a, b = orbits(r, t, t + 17, "p1"), orbits(r, t, t + 17, "p2")
        ok(r, (a, b) == ((bit, 0) if who == "p1" else (0, bit)), "key %d gives the machine %s=%02x (got %02x,%02x)" % (s, who, bit, a, b))
    ok(r, r["rc"] == 0 and "bye" in r["err"], "Start 1 + button 4 quits, code %s" % r["rc"])
def test_menu():
    t, keys, marks = 300, [], {}
    for name, a, b in (("1+2", S1, S2), ("Start 1 + Select 1", S1, SEL1), ("Start 2 + Select 2", S2, SEL2)):
        for close in (S1, SEL1, S2, SEL2):
            if name != "1+2" and close in (SEL1, S2): continue
            marks[(name, close)] = t
            keys += [(t, a, 10), (t + 3, b, 10), (t + 40, close, 5)]; t += 80
    b0 = t; keys += [(t, S1, 10), (t + 2, S2, 10), (t + 30, B, 5), (t + 45, C, 5), (t + 60, D, 5), (t + 75, DOWN, 3), (t + 90, UP, 3), (t + 105, A, 5)]; t += 150
    q0 = t; keys += [(t, S1, 10), (t + 2, S2, 10), (t + 30, PU, 3), (t + 45, K, 5)]
    r = run("menu", keys, rom(g1))
    for (name, close), m in marks.items():
        ok(r, seen(r, m + 20, m + 39, "mode") == {"1"} and seen(r, m + 50, m + 78, "mode") == {"0"}, "%s opens the menu, key %d closes it" % (name, close))
        ok(r, orbits(r, m + 50, m + 78, "start") == 0 and orbits(r, m + 50, m + 78, "coin") == 0, "... and the game sees neither coin nor Start")
    ok(r, seen(r, b0 + 25, b0 + 100, "mode") == {"1"} and seen(r, b0 + 25, b0 + 74, "sel") == {"0"}, "buttons 2, 3, 4 do nothing in the menu")
    ok(r, seen(r, b0 + 80, b0 + 88, "sel") == {"1"} and seen(r, b0 + 115, b0 + 140, "mode") == {"0"}, "Down, Up, button 1 on Resume")
    ok(r, r["rc"] == 0 and r["st"][-1]["t"] < q0 + 60, "Up to Quit, player 2's button 1 quits, code %s" % r["rc"])
def test_states():
    keys = at(300, [(0, S1, 60), (30, A, 6)]) + at(420, [(0, S2, 60), (30, L, 6)]) + at(560, [(0, S1, 10), (2, S2, 10)])
    keys += [(590, DOWN, 3), (600, DOWN, 3), (610, DOWN, 3), (620, RIGHT, 3), (630, UP, 3), (640, UP, 3), (650, A, 4), (670, DOWN, 3), (680, A, 4)]
    keys += at(760, [(0, S2, 60), (40, N, 6)])
    r = run("states", keys, rom(g1))
    ok(r, "%s.s0" % g1 in r["files"] and r["files"]["%s.s0" % g1] > 200000, "Start 1 + button 1 writes a state: %s" % r["files"])
    ok(r, "State 0 loaded" in r["err"], "Start 2 + button 2 loads it")
    ok(r, "%s.s1" % g1 in r["files"] and "State 1 loaded" in r["err"] and "slot=1" in r["cfg"], "menu: slot 1, save, load")
    ok(r, seen(r, 700, 750, "mode") == {"0"}, "loading goes back to the game")
    ok(r, r["rc"] == 0, "Start 2 + player 2's button 4 quits, code %s" % r["rc"])
def test_list():
    r = run("list", [(20, DOWN, 3), (30, UP, 3), (40, B, 3), (60, A, 4)], [], env={"GEOLITH_TEST_NEXT": ""}, tmo=12)
    ok(r, {"0", "1"} <= seen(r, 1, 59, "sel"), "Up and Down move in the list")
    ok(r, "mode=0" in "".join("mode=" + d["mode"] for d in r["st"]) and r["err"].count("Pandory DX build") == 2, "button 1 starts the game")
    r = run("list", [(20, UP, 3), (40, A, 4)], [])
    ok(r, r["rc"] == 0 and r["st"][-1]["t"] < 60, "Up from the first game is Quit; button 1 quits, code %s" % r["rc"])
def test_ball():
    m = [(150, 40, "x"), (160, 1200, "x"), (180, -20, "y"), (200, 1, "p"), (206, 1, "r"), (210, 3, "p"), (216, 3, "r")]
    e = ";".join("%d:%d:%s" % x for x in m)
    r = run("trackball", [], rom(g1), env={"GEOLITH_TEST_BALL": "1", "GEOLITH_TEST_KEYS": e + ";230:79:d;240:79:u;260:30:d;300:7:d;306:7:u;320:30:u"})
    b = lambda t: tuple(int(x, 0 if i < 2 else 16) for i, x in enumerate(span(r, t, t)[0]["ball"].split(",")))
    ok(r, b(158)[:2] == (256 - 10, 0), "40 to the right at 25%%: 10 steps back (%s)" % (b(158),))
    x = [b(t)[0] for t in range(158, 178)]
    ok(r, b(178)[0] == (256 - 10 - 200) and max((p - q) % 256 for p, q in zip(x, x[1:])) <= 200, "a fast spin comes in parts, with no long run-on (%d)" % b(178)[0])
    ok(r, b(190)[1] == 5, "20 up: 5 steps (%d)" % b(190)[1])
    ok(r, b(204)[2] == 0xef and b(214)[2] == 0xdf and b(222)[2] == 0xff, "the ball's buttons are A and B")
    d = (b(228)[0] - b(250)[0]) % 256
    ok(r, 30 <= d <= 50, "the joystick rolls the ball too: %d steps in 10 frames" % d)
    ok(r, r["rc"] == 0, "quits, code %s" % r["rc"])
def test_sound():
    r = run("sound", at(2400, QUIT), rom(g2), env={"GEOLITH_TEST_CARD": "1", "GEOLITH_PROFILE": "1"})
    p = re.findall(r"waiting (\d+), underruns (\d+)", r["err"])
    ok(r, len(p) > 15 and p[-1][1] == p[1][1], "a card with an exact 48000 Hz clock never runs dry in 40 s (%s)" % p[-1:])
    f = [int(d["fill"]) for d in span(r, 900, 2300)]
    ok(r, 600 < min(f) and max(f) < 4500, "between %d and %d samples wait" % (min(f), max(f)))
def test_config():
    keys = at(200, [(0, S1, 10), (2, S2, 10)]) + [(230 + 10 * i, DOWN, 3) for i in range(4)] + [(275, RIGHT, 3), (290, DOWN, 3), (300, A, 3), (310, DOWN, 3), (320, RIGHT, 3)]
    keys += [(330, SEL2, 4)] + at(420, QUIT)
    r = run("settings", keys, rom(g2))
    ok(r, "scale=1" in r["cfg"] and "frameskip=0" in r["cfg"], "picture and frame skip change and are kept: " + r["cfg"].replace("\n", " "))
    ok(r, seen(r, 200, 318, "cpu") == {"12"} and seen(r, 325, 470, "cpu") == {"24"} and "%s.cfg" % g2 in r["files"], "Game CPU: 24 MHz, kept for this game")
    ok(r, r["rc"] == 0, "quits, code %s" % r["rc"])
def test_cpu():
    r = run("overclock", at(200, [(0, S1, 10), (2, S2, 10)]) + [(230 + 10 * i, DOWN, 3) for i in range(6)] + [(295, A, 3), (310, S1, 4)]
            + at(400, [(0, S1, 60), (30, A, 6)]) + at(520, [(0, S1, 10), (2, S2, 10)]) + [(550 + 10 * i, DOWN, 3) for i in range(6)] + [(615, LEFT, 3), (630, S1, 4)]
            + at(700, [(0, S1, 60), (30, B, 6)]) + at(1100, QUIT), rom(g1))
    fr = lambda a, b: int(span(r, b, b)[0]["frames"]) - int(span(r, a, a)[0]["frames"])
    ok(r, seen(r, 330, 500, "cpu") == {"24"} and seen(r, 650, 1100, "cpu") == {"12"}, "24 MHz and back while playing")
    ok(r, "%s.cfg" % g1 not in r["files"], "nothing kept for a game at its original speed")
    ok(r, "State 0 loaded" in r["err"] and fr(800, 1000) > 150, "a state saved at 24 MHz goes on at 12 MHz")
    ok(r, r["rc"] == 0, "quits, code %s" % r["rc"])
def nv_dip(r, g): return r["nv"].get("%s.nv" % g, bytes(65536))[0x220:0x230]
seq = lambda t, ks, gap=8, n=3: [(t + gap * i, k, n) for i, k in enumerate(ks)]
TO_SETTINGS = at(620, [(0, S1, 10), (2, S2, 10)]) + seq(650, [DOWN] * 7) + [(712, A, 3)]
def test_settings():
    """The first Metal Slug's own settings, with the joystick: HERO 3 -> 4 -> 3, DIFFICULTY 4 -> 3 -> 4 -> 5, BLOOD on"""
    r = run("game settings", TO_SETTINGS + seq(730, [RIGHT, LEFT, DOWN, DOWN, LEFT, RIGHT, RIGHT] + [DOWN] * 4 + [RIGHT, B, C, D])
            + [(870, S1, 4)] + at(1000, QUIT), rom(g1))
    b = nv_dip(r, g1)
    ok(r, seen(r, 720, 868, "mode") == {"3"} and seen(r, 880, 1000, "mode") == {"0"}, "the page opens; Start goes back to the game")
    ok(r, b.hex() == "ffffffff03ff01040001010100000000", "difficulty 5 and blood on, nothing else changed (%s)" % b.hex())
    ok(r, r["rc"] == 0, "quits, code %s" % r["rc"])
    r = run("game settings", TO_SETTINGS + seq(730, [DOWN] * 6 + [A, S1]) + at(900, [(0, S1, 10), (2, S2, 10)]) + seq(930, [DOWN] * 7)
            + [(992, A, 3)] + seq(1005, [PD] * 6 + [HO, PU, UP]) + seq(1080, [UP] * 6 + [A]) + [(1160, S1, 4)] + at(1250, QUIT), rom(g1))
    ok(r, nv_dip(r, g1)[11] == 0 and seen(r, 1000, 1125, "mode") == {"3"}, "opened again right after: player 2's joystick turns blood off")
    ok(r, seen(r, 1150, 1158, "mode") == {"1"} and r["rc"] == 0, "Back to the menu, code %s" % r["rc"])
    r = run("service menu", TO_SETTINGS + seq(730, [UP, A]) + seq(1000, [DOWN, DOWN, A], 12, 4) + seq(1060, [DOWN, A], 12, 4)
            + seq(1110, [DOWN] * 6 + [A], 12, 4) + seq(1210, [C, C], 12, 4) + seq(1240, [DOWN] * 4 + [A], 12, 4) + at(1500, QUIT), rom(g1))
    ok(r, nv_dip(r, g1).hex() == "ffffffff03ff01030001010100000000", "the machine's own menu does the same (%s)" % nv_dip(r, g1).hex())
    ok(r, r["rc"] == 0, "quits, code %s" % r["rc"])
def test_machine():
    """A machine whose BIOS is not on the card (needs a card folder without aes.zip)"""
    r = run("no BIOS file", at(300, QUIT), rom(g1), cfg="system=0\n")
    ok(r, "using MVS" in r["err"] and "system=1" in r["cfg"] and len(r["st"]) > 250 and r["rc"] == 0, "the arcade machine starts instead")
    r = run("no BIOS file", at(200, [(0, S1, 10), (2, S2, 10)]) + seq(230, [DOWN] * 8 + [RIGHT, RIGHT, S1]) + at(420, QUIT), rom(g1))
    ok(r, seen(r, 330, 470, "mode") == {"0"} and "system=1" in r["cfg"] and r["err"].count("Pandory DX build") == 1, "it cannot be chosen in the menu")
with ThreadPoolExecutor(6) as ex:
    for f in [ex.submit(t) for t in (test_buttons, test_menu, test_states, test_list, test_config, test_ball, test_sound, test_cpu, test_settings, test_machine)]: f.result()
print("FAILED: %d" % len(fails) if fails else "all buttons ok"); sys.exit(bool(fails))
