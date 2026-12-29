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
| Lotus 3 | 2 ADF | menus, car and track selection; race not checked. Insert disk 2 in the F12 menu | yes, verified |
| Pinball Dreams | 2 ADF | runs, table reached | yes, verified |
| Pinball Fantasies | 3 ADF | runs, table reached, loads as slowly as the original | not checked |
| Lemmings | original (2 SCP) | intro and title, then black: copy protection | no |
| Lemmings 2 | original (3 SCP) | loads its program, then crashes | no |
| Dune | 3 ADF | does not start: needs AmigaDOS | no |
| Dune II | 5 ADF | does not start: needs AmigaDOS | no |
| Formula 1 Grand Prix (Tynesoft) | ADF | does not start: needs AmigaDOS | no |
| Bubble Bobble | ADF | does not start: needs AmigaDOS | no |

## What to expect

- **Good chances:** games with their own loader that no longer need Kickstart once they have started.
- **Does not run:** anything that loads files through AmigaDOS or needs Workbench. `amidecomp info` shows whether a disk has a file system,
  which is a hint but no proof.
- **Does not run:** copy protection that measures bit timing or uses the CPU's trace mode (Copylock).
- Saving to disk is only acknowledged. Collision registers are missing.
