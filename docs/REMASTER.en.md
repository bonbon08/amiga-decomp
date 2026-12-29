# Remaster options

[Deutsch](REMASTER.md) | **English** · [Back to the README](../README.en.md)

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

Widescreen needs a profile file with the addresses of the tile map; so far only Turrican II has one. For the other tested games the menu gives the
reason. All other profile lines are described under [Game profiles](GAMES.en.md#game-profiles).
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

Packs contain original graphics and must not be passed on.
