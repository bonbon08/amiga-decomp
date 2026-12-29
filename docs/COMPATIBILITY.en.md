# Tested games

[Deutsch](COMPATIBILITY.md) | **English** · [Back to the README](../README.en.md)

As of 29 December 2026. Games were checked without a window, using input scripts and screenshots; none was played through. "Verified" means that samples
of the translated code were compared block by block with the interpreter, without a single deviation. This covers the
results of the calculations; fades and loading times can shift by a few frames compared with the interpreter.

| Game | Source | Result | Translated to C |
|---|---|---|---|
| Turrican II | ADF and original (extended ADF) | runs, all five worlds, with widescreen | yes, verified |
| Turrican 2 AGA 1.20 | 3 ADF | runs, all five worlds | no, interpreter only |
| Lotus Esprit Turbo Challenge | original (SCP) | runs, race reached | yes, verified |
| Lotus Turbo Challenge 2 | ADF | runs, race reached | yes, verified |
| Lotus 3 | 2 ADF | runs, race reached. Insert disk 2 in the F12 menu | yes, verified |
| Pinball Dreams | 2 ADF | runs, table reached | yes, verified |
| Pinball Fantasies | 3 ADF | runs, table reached, loads as slowly as the original | yes, verified |
| Lemmings | original (2 SCP) | runs, level reached; the copy protection (Copylock) is emulated as well | yes, verified |
| Lemmings 2 | original (3 SCP) | runs, level reached | yes, verified |
| Dune | 3 ADF | intro, then the question about a page in the manual; not checked beyond that | yes, verified |
| Dune II | 5 ADF | runs, battlefield reached | yes, verified |
| Formula 1 Grand Prix (Tynesoft) | ADF | runs, race reached | yes, verified |
| Bubble Bobble | ADF | runs, two rounds seen. F1 is pause | yes, verified |

## What to expect

- **Good chances:** games with their own loader that no longer need Kickstart once they have started.
- **It depends:** games that load through AmigaDOS. What the games above need is recreated. Missing calls are reported on the console
  ("nicht nachgebildet").
- **Copy protection on the disk** needs an image of the original (SCP), converted with `amidecomp flux`. Only the one used by Lemmings is checked.
- **Does not run:** Workbench programs and games that need a hard disk.
- Saving to disk is only acknowledged. Collision registers are missing.
