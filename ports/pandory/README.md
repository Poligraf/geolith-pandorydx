# Geolith on the Pandory DX

Upstream: <https://gitlab.com/jgemu/geolith> (base: commit bb25aaa, after 0.5.1). The aim is upstream's exact output, fast
enough for the cabinet's four Cortex-A7 cores. `README.txt` is the player's manual; this file is about building and testing.

## Build

    git clone --depth 1 --branch release-2.0.7 https://github.com/libsdl-org/SDL sdl207
    sh ports/pandory/build.sh sdl207/include /opt/pandorydx        # -> build/pandory/geolith.stripped
    sh ports/pandory/package.sh dist                                # -> dist/geolith.zip

The released program is the profile-guided build, trained on your own games (21 different ones for the release, about 5 minutes):

    sh ports/pandory/pgo.sh sdl207/include neogeo.zip <folder with .neo files> /opt/pandorydx   # -> build/pandory-pgo/geolith.stripped
    sh ports/pandory/package.sh dist build/pandory-pgo/geolith.stripped

It counts which way the code goes; nothing of a game gets into it. What it gains on the cabinet has not been measured yet.

Needs cmake, the pandorydx-toolchain checkout (Linaro GCC 6.3.1) and zip. `make_neo.sh` turns MAME sets into `.neo` files.

## How it works (`GEO_FAST`)

Everything in the core is behind `#ifdef GEO_FAST`; without it the core is upstream's.

| Thread | Work |
|---|---|
| main | events, menu, drawing the picture from a log (`src/geo_render.c`, NEON), display |
| 68000 | the program, the video chip's registers and timing. Runs in batches up to the next event instead of one instruction at a time |
| sound | Z80 and YM2610, from a queue of time-stamped commands; the 68000 waits for it only where it reads an answer |
| SDL audio | takes 48000 Hz samples from a ring; the emulation's clock follows the ring's level, at most 0.5% |

The video chip's writes go into a log in the order the machine made them, with a mark at each line, so mid-frame effects
come out as upstream draws them although the drawing happens later. Compile with `-ffp-contract=off`: a fused multiply-add
in the resampler would change the last bit of the sound.

Upstream's mixer takes the YM2610's samples as 56319 Hz, for a front end that stretches the sound to its own clock: 800
samples a frame. This one plays them as they come, so it gives the real rate (`geo_mixer_set_ymrate`, 55555 Hz: 811 a frame).

"Game CPU: 24 MHz" is upstream's own overclock (`geo_set_div68k(0)`), carried over to the batches and equal to upstream's
at 24 MHz (`CORE_RUN_OC=1`). Metal Slug 2 completes a step of its logic every second frame; at 12 MHz busy scenes fall to a
third of the frames, at 24 MHz they stay at half.

Measured on the cabinet before the profile-guided build (Metal Slug 1, 2, 5, KOF 98; budget 16.9 ms a frame): 68000 at most
5 ms, sound 7.7 ms, picture 9 ms.

Frame skip leaves out the drawing of one picture after falling two behind, never two in a row; the game and the sound go on.

## Tests

| | |
|---|---|
| `tests/core_run.c` | checksums of every picture and all sound, and of the whole machine every 60 frames, for one game and seed. Built against upstream and against this tree; the output must be equal. `CORE_RUN_THREADS` runs it with the threads |
| `tests/input_test.c` | buttons, Start filter, shortcuts, trackball, scaling, sound ring and pace |
| `tests/check_buttons.py` | real key events in a running game; what the machine, the menu and the files did |
| `tests/check_scaling.py` | the picture at each screen size: exact n x n blocks, centred |

The last two use a PC build: `sh tests/build_host.sh <output>`. They need your own BIOS and games in a card folder.

## Differences from upstream's front end

No CD, mahjong, V-Liner panel or four players. The Irritating Maze takes any USB trackball or mouse and also the joystick.
Quirk kept from upstream: loading a state in kof96 can draw the next pictures differently from the first time.
