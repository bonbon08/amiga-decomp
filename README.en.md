# amiga-decomp

[Deutsch](README.md) | **English**

Takes Amiga disk images (ADF) apart: extracts files, converts graphics to PNG,
disassembles 68000 code and translates it to pseudo-C via Ghidra. It can also
translate whole games into a native Linux program.

## Installation

```sh
python3 -m venv .venv
.venv/bin/pip install -e '.[dev]'
```

## Usage

```sh
amidecomp info disk.adf             # overview: file system, boot block
amidecomp ls disk.adf               # list files
amidecomp extract disk.adf -o out   # extract boot block and files

amidecomp gfx disk.adf -o images    # all recognised images as PNG
amidecomp view file -o view.html    # browse raw bitplanes in the browser
amidecomp copper file               # search for copper lists (palettes)
amidecomp planes file -W 320 -H 256 -d 5 --offset 0x1234 -o image.png

amidecomp disasm disk.adf -o asm    # all programs and the boot block
amidecomp disasm --raw code.bin --base 0x40000 --entry 0x40010

amidecomp decompile disk.adf -o c --only name   # pseudo-C via Ghidra
```

`gfx` recognises IFF ILBM (including HAM, EHB and 24-bit), PBM, Workbench icons, the
LZHUF-packed PIK format of Space 1889, and ILBMs embedded in other data.
Raw bitplanes have no header. Use `view` to find their position, width and colour
depth; the viewer then shows the matching `planes` command.

### Music and sounds

```sh
amidecomp sound disk.adf -o sounds  # modules, samples, effects
```

Recognises ProTracker modules (saved as `.mod` plus single samples), IFF 8SVX and TFMX (notes, samples), also inside
other data. For Turrican II the game's own player plays every song and effect of the five worlds and is recorded as WAV
(needs `unicorn`, SDL2 and gcc). For any other translated game, `--dump-sounds DIR` saves each sound while you play, and
`--wav FILE` (with `--frames`) records the full audio.

### Unpackers

```sh
amidecomp unpack disk.adf -o out    # PowerPacker (PP20) and Imploder (IMP!)
```

`gfx`, `disasm` and `decompile` unpack such files automatically. Self-extracting
programs (with the unpacker built into the program) are not supported.

Game-specific packers can be handled with `amidecomp.emu`, which runs the original
unpacking routine in a 68000 emulator (`pip install -e '.[emu]'`). Turrican II support
is built on this: `extract` reads the file table on that disk and unpacks levels and
music. `MAIN` is the main code:

```sh
amidecomp extract turrican2.adf -o t2
amidecomp disasm --raw t2/files/MAIN --base 0xc0 -o t2/asm
```

### Disassembler

It follows the control flow from the program start, the symbols, the library tables
(RomTag) and relocated pointers. Everything it does not reach stays as data. Hardware
registers and OS calls are added as comments:

- `exec/OpenLibrary(...)`: the library is known from the data flow
- `... ?`: the library is guessed from a structure field
- `LVO -306 (Library unbekannt)`: the library could not be determined

Self-extracting programs are detected but not unpacked. Overlays are not analysed.
The output is meant for reading and has not been checked for reassembly.
`lvo.json` is generated from the FD files of
[amitools](https://github.com/cnvogelg/amitools).

### Pseudo-C via Ghidra

Requires [Ghidra](https://github.com/NationalSecurityAgency/ghidra/releases)
(tested with 12.2) and JDK 25 or newer. Ghidra is looked up in `--ghidra`,
`GHIDRA_INSTALL_DIR`, `.tools/ghidra_*` and `/opt/ghidra`.

Segments, functions, names, hardware registers and OS calls come from the project's own
analysis, so the result contains `exec_AllocMem(size, 0)` and `COLOR00 = 0xf00`. The code
is meant for reading: it does not compile as is, and names and types are only partly known.
BCPL programs (many AmigaDOS 1.x commands) and handwritten assembly produce C that is hard to read.

### Translating games to C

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

Tested with Turrican II (all five worlds) and three trackloader demos, all without changes to the code.

Limits: disks that need AmigaDOS or Workbench do not run. OCS/PAL, 1 MB chip RAM, CPU timing accurate to raster lines,
no collision registers. Disk writes are only acknowledged, not stored.

### Remaster options

The translated programs also accept these options. They can be combined freely; only `--wide` reaches into the game, via the profile (see below).

| Option | Effect |
|---|---|
| `--wide --profile amidecomp/profiles/turrican2.txt` | 16:9 showing more of the level instead of stretching |
| `--smooth-sky` | copper colour steps become a smooth gradient |
| `--hd N` | N times the resolution |
| `--aa N`, `--smooth` | edge smoothing 2x, 4x, 8x or 16x (`--smooth` = 4x). Finer than the resolution means soft instead of hard edges |
| `--pack pack.bin` | your own HD graphics |
| `--dump-gfx FILE` | record the graphics in use for a pack |

Creating a graphics pack:

```sh
out/port/game game.adf --dump-gfx g.bin          # play, then close the window
amidecomp pack mypack --dump g.bin --auto        # orig/*.png and an automatic 4x version in hd/
# edit hd/*.png (same name, uniform multiple of the size), then:
amidecomp pack mypack
out/port/game game.adf --pack mypack/pack.bin
```

The runtime tracks through every blit which source graphic a pixel came from. Packs therefore work without knowledge
of the game, as long as it draws with the blitter; masks, overlap and colour fades are preserved. Hardware sprites
(the player character in Turrican II) and anything drawn by the CPU are not replaced.

Widescreen needs a profile file with the addresses of the tile map (`hint` in it shows an on-screen control hint).
The original game only draws enemies inside the old picture area and only spawns them at its edge. The profile
compensates for that:

| Line | Meaning |
|---|---|
| `objects`, `shots`, `fine`, `frame` | object list, shots, fine scroll, frame change: enemies and shots are redrawn in the side strips |
| `bullets`, `shake`, `ring` | enemy bullets; screen shake; ring buffer (for animated tiles) |
| `drawn ADDRESS LEFT` | flag showing whether the game is currently drawing characters (it does not on death and during fades), and the smallest x its drawing routine can handle; further left, the runtime draws |
| `patch ADDRESS OLD NEW`, `code ADDRESS NEW` | change at a fixed address, only if all old bytes match |
| `level FROM TO`, `find OLD NEW` | find and replace an instruction sequence in loaded level code once a level is running |

As a result, enemies in Turrican II become active slightly earlier in widescreen than in the original. When widescreen
is switched off, the runtime restores the original code. The graphics format of the redrawn characters is that of Turrican II.

### Everything in one file

```sh
amidecomp bundle game.adf --learned out/port -o game \
    --profile amidecomp/profiles/turrican2.txt --options='--wide --smooth-sky --hd 4 --smooth'
./game                     # needs no disk, no profile and no installed SDL
```

`--learned` is the output folder of `amidecomp port`. `--pack pack.bin` adds a graphics pack. SDL is downloaded the first time
(fixed checksum) and built statically, which requires `cmake`. Options given at start add to or override the built-in ones. The
file runs on Linux systems whose glibc is at least as new as that of the build machine. It contains the game itself and must
therefore not be passed on.

Packs contain original graphics and do not belong in the repository.

## Status

- [x] 1. Read ADF (OFS/FFS, links, checksums, boot block, `.adz`)
- [x] 2. Graphics: IFF/ILBM and raw bitplanes to PNG
- [x] 3. Hunk loader and disassembler
- [x] 4. Pseudo-C via Ghidra
- [x] 5. Unpackers: PowerPacker, Imploder, Turrican II
- [x] 6. 68000 → C translator with a generic Amiga runtime
- [x] 7. Remaster options: widescreen, HD, gradients, graphics packs

### AGA games

```sh
amidecomp aga disk1.adf disk2.adf disk3.adf -o game      # one program file, disks in DF0 to DF3
```

This recreates an Amiga 1200 with 68020, 2 MB chip and 8 MB fast RAM, 8 bitplanes and 24-bit colours. It runs in the
interpreter, without translation to C and without the remaster options. Tested with Turrican 2 AGA 1.20 (all five worlds).

The runtime reads Extended ADF (`UAE--ADF`) including raw tracks; the tool extracts files from it for Turrican II only.
Not supported: long filename disks (DOS\6, DOS\7) and the newer `UAE-1ADF` form.

## Tests

```sh
.venv/bin/python -m pytest
```

The tests create their own small disks. Real disk images are protected by copyright and do not belong in the repository.

## Sources

The structure of PowerPacker and Imploder files is documented in the source code of
[ancient](https://github.com/temisu/ancient) (Teemu Suutari, BSD-2-Clause); the unpackers here
were written in Python based on it.
