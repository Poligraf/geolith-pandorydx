Geolith for the Pandory DX
==========================

Geolith is a very accurate Neo Geo emulator (arcade and home console).
Upstream: https://gitlab.com/jgemu/geolith   This build adds a front end for the cabinet and runs the emulator on
several processor cores; what the games compute, show and play is checked to be bit for bit the same as upstream.

WHAT YOU MUST ADD (your own files)
----------------------------------
 <card>/roms_pandory/geolith/    your games as .neo files. MAME sets (mslug.zip ...) must be converted on a PC first:
                                 make_neo.sh from the port's source does that.
 <card>/roms_pandory/bios/       neogeo.zip   (from a recent MAME set; "Universe BIOS" needs
                                              uni-bios_4_0.rom in it)
                                 aes.zip      only for the home console
                                 irrmaze.zip  only for The Irritating Maze

START
-----
Run "geolith" from the Pandory menu. Up/Down choose a game, Left/Right jump a page, button 1 starts it.
The game is read into memory first (a bar shows how far).

CONTROLS
--------
                        Player 1        Player 2
 Directions             arrow keys      PageUp PageDown Home End (up down left right)
 Neo Geo A B C D        A B C D         K L M N      (buttons 1 2 3 4; buttons 5 and 6 do nothing)
 Coin and Start         1               2            (Start puts in a coin, then presses Start)
 Coin only              I or 5          9 or 6       (Select, if your cabinet has it)

 Hold Start + button 1  save state      Hold Start + button 2  load state
 Hold Start + button 4  quit            (hold Start about half a second first)
 1 and 2 together, or Start and Select: the menu. Start or Select closes it.
 F2 test switch, F3 service button (keyboard).

THE MENU
--------
 Up/Down move, button 1 chooses, Left/Right change a value. Resume, Save state, Load state, State slot (0-9),
 Picture (automatic = whole pixels; 4:3; full screen), Frame skip, Game CPU, Game settings, Machine (arcade, Universe BIOS,
 home console), Region, Trackball speed, Reset, Games, Quit. Machine and Region start the game again when you leave the menu.

RED BLOOD, DIFFICULTY, LANGUAGE ...
----------------------------------
"Game settings" in the menu shows the game's own settings (each game has different ones). Up/Down move, Left/Right change.
Start goes back; if something was changed the game starts again, because it reads its settings when the machine starts.
 Red blood: BLOOD on (Metal Slug), BLOOD COLOR red (Fatal Fury 3, Real Bout), BLOOD DISP. / VIOLENCE (Samurai Shodown).
 It is kept for each game. The settings are also in saved states: loading an older state brings the older ones back.
 "The machine's service menu" is the arcade machine's own: button 1 chooses, button 3 goes back, EXIT leaves. With Region
 Japan the game's list is in Japanese and the service menu opens instead. The home console has neither.

SLOWDOWN (Metal Slug 2 ...)
---------------------------
Some games slow down on a real Neo Geo too, and this emulator is exact about it. "Game CPU: 24 MHz" in the menu runs the
game's processor at twice its speed and takes that slowdown away. It is remembered for each game; the original is 12 MHz.
If a game behaves oddly at 24 MHz, set it back.

TRACKBALL (The Irritating Maze)
-------------------------------
Plug in a USB trackball (or mouse) before you start. Its left and right buttons are A and B; the cabinet's buttons work too.
The joystick also rolls the ball. "Trackball speed" in the menu sets how far the ball goes.

NOT IN THIS VERSION
-------------------
Neo Geo CD, mahjong panels, V-Liner's own buttons, four players.

FILES IT CREATES (delete to reset)
----------------------------------
 geolith.cfg    the menu's settings
 saves/         .cfg (24 MHz), .nv (machine memory and scores), .srm, .mcr (memory card), .s0 to .s9 (states)
 geolith.log    the log; an empty file called  nolog  in this folder stops it

SWITCHES (in geolith.sh)
------------------------
 GEOLITH_PROFILE=1                    log the timing every 120 frames
 GEOLITH_FRAMESKIP=0                  draw every picture (normally one is left out after falling behind)
 GEOLITH_SCALE=integer|fit|stretch    picture size, instead of the menu's

LICENCE
-------
Geolith is BSD-3-Clause; the parts it uses are listed in licenses/LICENSES.txt.
Built with Linaro GCC 6.3.1 against SDL 2.0.7 and the device's own libraries. Source: geolith-pandory.patch on top of
Geolith commit bb25aaa. The volume knob sets the volume.
