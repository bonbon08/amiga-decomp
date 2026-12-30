# Tested games

[Deutsch](COMPATIBILITY.md) | **English** · [Back to the README](../README.en.md)

As of 30 December 2026. Games were checked without a window, using input scripts and screenshots; none was played through. "Verified" means that samples
of the translated code were compared block by block with the interpreter, without a single deviation. This covers the
results of the calculations; fades and loading times can shift by a few frames compared with the interpreter.

| Game | Source | Result | Translated to C |
|---|---|---|---|
| Turrican II | ADF and original (extended ADF) | runs, all five worlds, with widescreen | yes, verified |
| Turrican 2 AGA 1.20 | 3 ADF | runs, all five worlds | yes, verified |
| Lotus Esprit Turbo Challenge | original (SCP) | runs, race reached | yes, verified |
| Lotus Turbo Challenge 2 | ADF | runs, race reached | yes, verified |
| Lotus 3 | 2 ADF | runs, race reached after the question about a word in the manual; disk 2 is inserted automatically | yes, verified |
| Pinball Dreams | 2 ADF | runs, table reached | yes, verified |
| Pinball Fantasies | 3 ADF | runs, table reached, loads as slowly as the original | yes, verified |
| Lemmings | original (2 SCP) | runs, level reached; the copy protection (Copylock) is emulated as well | yes, verified |
| Lemmings 2 | original (3 SCP) | runs, level reached; saving and loading checked | yes, verified |
| Dune | 3 ADF | intro, then the question about a page in the manual; not checked beyond that, nor is saving | yes, verified |
| Dune II | 5 ADF | runs, battlefield reached; saving and loading checked | yes, verified |
| Formula 1 Grand Prix (Tynesoft) | ADF | runs, race reached | yes, verified |
| Bubble Bobble | ADF | runs, also with two players. The intro continues by itself. F1 is pause | yes, verified |
| Speedball | ADF | runs, match reached; two players can be selected | yes, verified |
| Speedball 2 | ADF | runs, match reached | yes, verified |
| The Chaos Engine 2 | 3 ADF | runs, level reached | yes, verified |
| Flashback | 4 ADF | runs, first level reached; disks change automatically | yes, verified |
| Syndicate | 4 ADF | runs, mission reached | yes, verified |
| Pirates! | 2 ADF | runs through the story to the start of the career; sailing and fighting not checked | yes, verified |
| Eye of the Beholder | 3 ADF | runs, dungeon reached | yes, verified |
| North & South | ADF | runs, map and campaign reached | yes, verified |
| Rainbow Islands | ADF | runs, level reached | yes, verified |
| Crazy Cars III | 2 ADF | runs, race reached | yes, verified |
| Pinball Magic | ADF | runs, table reached | yes, verified |
| Populous | ADF | runs, raising land and settlements checked. On the disk tested, every menu entry starts the same game: passing on the choice is switched off on the disk itself | yes, verified |
| Populous II | 2 ADF | runs, game reached | yes, verified |
| Apidya | 2 ADF | runs, level reached | yes, verified |
| Hanse | ADF | runs, game reached | yes, verified |
| Railroad Tycoon | 2 ADF | runs, game reached; asks about a locomotive from the manual | yes, verified |
| SimCity | ADF | runs, city reached, then the question about the code list in the manual; not checked beyond that | yes, verified |
| Worms | 3 ADF | intro, then the question about the code table; not checked beyond that | yes, verified |
| Another World | 2 ADF | intro, then the question about the code wheel; not checked beyond that | yes, verified |

## How much is translated

Measured with random players whose inputs were never used for learning, three to ten runs per game, for Turrican in the shipped setting with widescreen. The figures count the instructions still run by the interpreter:

| Game | Interpreted instructions per run |
|---|---|
| Bubble Bobble, Dune, Formula 1, Lemmings, Lotus 1, Lotus 2, Pinball Fantasies | 0 |
| Another World, Apidya, Chaos Engine 2, Crazy Cars III, Flashback, Hanse, North & South, Pinball Magic, Pirates!, Populous, Populous II, Rainbow Islands, SimCity, Speedball 2, Syndicate, Worms | 0 |
| Speedball | at most 17 |
| Eye of the Beholder | at most 202 |
| Railroad Tycoon | at most 1,070 |
| Dune II | at most 27 |
| Turrican II (ADF and original) | at most 216 |
| Lotus 3 | at most 11 |
| Pinball Dreams | at most 509 |
| Lemmings 2 | mostly 0, once 4,142 |
| Turrican 2 AGA | up to about 11,000 of around 800 million |

This is no guarantee: going further than the recording runs can reach code that was never in memory before. The interpreter runs it, and you will
not notice while playing. More recording runs translate that code too. Record with the same options and with the picture on (no `--no-picture`): the
widescreen profile changes code of the game. The figures exclude the cracked Turrican II disk after "GAME OVER": a file is missing on it and the game hangs there. The original carries on.

## What to expect

- **Good chances:** games with their own loader that no longer need Kickstart once they have started.
- **It depends:** games that load through AmigaDOS. What the games above need is recreated. Missing calls are reported on the console
  ("nicht nachgebildet").
- **Copy protection on the disk** needs an image of the original (SCP), converted with `amidecomp flux`. Only the one used by Lemmings is checked.
- **Does not run:** Workbench programs and games that need a hard disk.
- Saving to disk is kept (see [Translating games to C](GAMES.en.md)). Collision registers are missing.
- Questions about the manual remain; they are not bypassed.
