# Tested games

[Deutsch](COMPATIBILITY.md) | **English** · [Back to the README](../README.en.md)

As of 29 December 2026. Games were checked without a window, using input scripts and screenshots; none was played through. "Verified" means that samples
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

## How much is translated

Measured with random players whose inputs were never used for learning, four to ten runs per game, for Turrican in the shipped setting with widescreen. The figures count the instructions still run by the interpreter:

| Game | Interpreted instructions per run |
|---|---|
| Bubble Bobble, Dune, Formula 1, Lemmings, Lotus 1, Lotus 2, Pinball Fantasies | 0 |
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
