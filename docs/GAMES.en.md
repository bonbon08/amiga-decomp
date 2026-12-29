# Translating games to C

[Deutsch](GAMES.md) | **English** · [Back to the README](../README.en.md)

```sh
amidecomp port game.adf -o out/port --play        # play it yourself, learn from that, then translate
amidecomp port game.adf --input run.txt --frames 5000   # without a window, using an input script
```

The result is a Linux program (SDL2) together with a readable `code.c`. No Kickstart is needed.

- **Translator** (`m68k2c.py`, `recomp.py`): each 68000 instruction is described once. Both the
  translated code and an interpreter are generated from that description.
- **Generic runtime** (`runtime/`): copper, bitplanes, sprites, blitter, Paula, CIA, disk drive (MFM) and a
  small replacement for the exec calls used by boot blocks. It contains no code for individual games.
- **No special case for loaded or self-modifying code:** translated blocks are only valid while memory holds
  exactly the bytes they were made from. Otherwise the interpreter takes over.
- **Learning:** a recording run logs which instructions were executed. Further runs with the same output
  folder add to what was learned.

Options of the finished program: `--frames N` (no window), `--shots DIR --every N`, `--wav FILE`,
`--dump-sounds DIR`, `--no-picture`, `--save-state FILE`, `--load-state FILE`, `--autofire N` (shots per second),
`--input FILE`, `--interpret`, `--verify N` (check every Nth block against the interpreter), `--real-disk`.

**Controls:** arrow keys, Ctrl or Enter = fire, left Shift (controller: RB) = autofire, F5/F9 = save/load state
(nine slots, chosen in the menu, stored in `~/.local/share/amidecomp`), F11 = full screen, **F12 = settings** (Start on a controller). The
settings cover keyboard and controller mapping (two keys per action, one mapping per controller model), input device,
aspect ratio, full screen, remaster options, volume and audio output. Controllers can be plugged in and removed while
running. Settings are stored in `~/.config/amidecomp/einstellungen.txt`; the picture options there take precedence over
the command line.

**Keyboard only:** Scroll Lock or the menu row "Eingabe" switches between keyboard + controller, keyboard only (as a joystick; connected controllers are
ignored) and Amiga keyboard (all keys go to the game unchanged, as if no joystick were present). "Richtungen steuern: Mauszeiger" moves the Amiga mouse with
the arrow keys or a controller.

**Several players:** up to eight controllers. From two controllers on, games for two give each player their own port; otherwise all of them control the same
character (taking turns). "Spieler gleichzeitig" fixes the number at 1 to 4, "Geräte verteilen" assigns each device to a player, including a second keyboard
layout (W A S D, Tab = fire). Players 3 and 4 use the four-player adapter on the printer port; the game has to support it, and none of the tested games has
used it so far. The controls are remembered per game.

Limits: if a disk boots through AmigaDOS, a small recreation takes over (files, startup script, window and graphics calls as far as the tested games need them). Workbench programs do not run. OCS/PAL, 1 MB chip RAM, CPU timing accurate to raster lines,
no collision registers.

## Saving to disk

Whatever a game writes to disk (saved games, high scores) goes to `~/.local/share/amidecomp/<id>/` and is there again at the next start. The image itself is
never changed; delete the folder to get the original disk back. If a game insists on a separate save disk, its profile provides an empty one and inserts it
at the right moment.

## Game profiles

`amidecomp/profiles/` holds a text file for every tested game. `port`, `bundle` and `aga` pick it by the first disk (line `disk`). Addresses and bytes are
hexadecimal. Rules with addresses only apply while the processor is working in that range and exactly those bytes are there.

| Line | Meaning |
|---|---|
| `name TEXT`, `info TEXT` | window title; control hint after the start |
| `disk ID` | disk this profile belongs to (may be repeated); also the name of the folder with the saved games |
| `input joystick\|mouse\|keys`, `port 1\|2`, `players N` | default controls |
| `hint FROM TO BYTES TEXT` | show a hint |
| `press FROM TO BYTES maus\|maus2\|feuer\|leer\|return\|escape FRAMES` | press mouse button 1/2, fire, space, return or escape after that many frames |
| `insert FROM TO BYTES DISK [FRAMES]` | insert a disk automatically |
| `blankdisk`, `borrow FROM TO BYTES DISK` | add an empty disk; insert a disk only while the game is in that range |
| `savedisk NAME` | save disk for games that save through AmigaDOS |
| `type TEXT` | answer a question in the AmigaDOS console (one per line) |
| `nodisks` | nobody has to swap disks: removes the menu row |
| `nowide TEXT` | why there is no widescreen |

The lines for widescreen are described under [Remaster options](REMASTER.en.md).

## Several disks and originals

```sh
amidecomp port disk1.adf disk2.adf -o out/port --play     # the first four go into DF0 to DF3
amidecomp flux original.scp -o disks                      # convert a SuperCard Pro dump to ADF
```

If a game wants a disk in DF0, swap it in the F12 menu under "Diskette in DF0" (the menu is in German). In an input script, use
`FRAME disk NUMBER 0`. Up to twelve disks are possible.

`flux` uses the cleanest revolution of each track. Tracks in AmigaDOS format become sectors, all others are kept bit by bit
(`UAE-1ADF`, which other emulators read as well). If the bit density of a track varies on purpose (as with Copylock), its course is stored in an appendix to the file, and the runtime reads that track at real speed.

## Input scripts

One line per event: `FRAME joy1 BITS`, `FRAME key CODE 1|0`, `FRAME mouse DX DY`, `FRAME disk NUMBER 0`. Fifty frames are one second.
Joystick bits: 1 up, 2 down, 4 left, 8 right, 16 fire, 32 second button; `joy0` is the mouse port. Key codes are those of the Amiga.

## Everything in one file

```sh
amidecomp bundle game.adf --learned out/port -o game --options='--wide --smooth-sky --hd 4 --smooth'
./game                     # needs no disk, no profile and no installed SDL
```

`--learned` is the output folder of `amidecomp port`. Use `--profile FILE` for a profile of your own. `--pack pack.bin` adds a graphics pack. SDL is downloaded the first time
(fixed checksum) and built statically, which requires `cmake`. Options given at start add to or override the built-in ones. The
file runs on Linux systems whose glibc is at least as new as that of the build machine. It contains the game itself and must
therefore not be passed on.

## AGA games

```sh
amidecomp aga disk1.adf disk2.adf disk3.adf -o game      # one program file, disks in DF0 to DF3
```

This recreates an Amiga 1200 with 68020, 2 MB chip and 8 MB fast RAM, 8 bitplanes and 24-bit colours. It runs in the
interpreter, without translation to C and without the remaster options. Tested with Turrican 2 AGA 1.20 (all five worlds).
